#include "migrate.h"
#include "config.h"
#include "ini.h"
#include "store.h"
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>
#include <sys/stat.h>

namespace smooly {

namespace {
std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}
// Strip a # comment that is not inside a string.
std::string stripComment(const std::string& s) {
    bool q = false;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '"' && (i == 0 || s[i - 1] != '\\')) q = !q;
        if (s[i] == '#' && !q) return s.substr(0, i);
    }
    return s;
}
std::string unquote(std::string v) {
    v = trim(v);
    if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front()) v = v.substr(1, v.size() - 2);
    return v;
}
std::vector<std::string> array(const std::string& v) {
    std::vector<std::string> out;
    std::string in = trim(v);
    if (in.size() < 2 || in.front() != '[') return out;
    in = in.substr(1, in.rfind(']') == std::string::npos ? std::string::npos : in.rfind(']') - 1);
    std::string cur; bool q = false;
    for (char c : in) {
        if (c == '"') q = !q;
        if (c == ',' && !q) { if (!trim(cur).empty()) out.push_back(unquote(cur)); cur.clear(); continue; }
        cur += c;
    }
    if (!trim(cur).empty()) out.push_back(unquote(cur));
    return out;
}
int pick(const std::string& v, const std::vector<std::string>& names, int def) {
    for (size_t i = 0; i < names.size(); i++) if (v == names[i]) return (int)i;
    return def;
}
} // namespace

bool migrateLegacyToml(const std::string& toml, const std::wstring& iniPath) {
    // section.key -> raw value (arrays joined across lines)
    std::map<std::string, std::string> kv;
    std::istringstream in(toml);
    std::string line, sec, pendKey, pendVal;
    while (std::getline(in, line)) {
        line = trim(stripComment(line));
        if (!pendKey.empty()) {                         // a multi-line array
            pendVal += " " + line;
            if (line.find(']') != std::string::npos) { kv[pendKey] = pendVal; pendKey.clear(); }
            continue;
        }
        if (line.empty()) continue;
        if (line[0] == '[') {
            sec = line.compare(0, 2, "[[") == 0 ? "#array" : trim(line.substr(1, line.find(']') - 1));
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos || sec == "#array") continue;   // [[button]] blocks don't map 1:1
        std::string k = (sec.empty() ? "" : sec + ".") + trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
        if (!v.empty() && v[0] == '[' && v.find(']') == std::string::npos) { pendKey = k; pendVal = v; continue; }
        kv[k] = v;
    }
    if (kv.empty()) return false;

    Ini f;
    auto has = [&](const char* k) { return kv.count(k) != 0; };
    auto str = [&](const char* k) { return unquote(kv[k]); };
    auto boolean = [&](const char* k) { return trim(kv[k]) == "true"; };
    f.setInt(L"scroll", L"scrollOn", 1);
    f.setInt(L"scroll", L"enabled", has("enabled") ? boolean("enabled") : 1);
    if (has("scroll.smoothness")) f.setInt(L"scroll", L"smoothness", pick(str("scroll.smoothness"), { "off", "low", "medium", "high", "very-high", "buttery" }, 3));
    if (has("scroll.speed")) {
        static const int px[3] = { 90, 150, 240 };
        f.setInt(L"scroll", L"speedPx", px[pick(str("scroll.speed"), { "low", "medium", "high" }, 1)]);
    }
    if (has("scroll.accel")) {
        int a = pick(str("scroll.accel"), { "off", "low", "medium", "high" }, 2);
        f.setInt(L"scroll", L"accelAmt", (int)(kAccelByLevel[a] * 10 + 0.5));
    }
    if (has("scroll.natural")) f.setInt(L"scroll", L"reverse", boolean("scroll.natural"));
    if (has("scroll.horizontal")) {
        bool h = boolean("scroll.horizontal");
        f.setInt(L"scroll", L"horizontal", h);
        f.setInt(L"scroll", L"tilt", h ? 0 : 1);        // off meant a native, unsmoothed tilt wheel
    }
    if (has("scroll.shift_horizontal")) f.setInt(L"scroll", L"shiftHoriz", boolean("scroll.shift_horizontal") ? 1 : 0);
    if (has("scroll.horizontal_speed")) f.setInt(L"scroll", L"hspeed", pick(str("scroll.horizontal_speed"), { "slow", "medium", "fast" }, 1));
    const std::vector<std::string> mods = { "native", "turbo", "precise", "sideways" };
    if (has("scroll.ctrl")) f.setInt(L"scroll", L"modCtrl", pick(str("scroll.ctrl"), mods, 0));
    if (has("scroll.alt")) f.setInt(L"scroll", L"modAlt", pick(str("scroll.alt"), mods, 0));
    if (has("shake.enabled")) f.setInt(L"scroll", L"shake", boolean("shake.enabled"));
    std::vector<std::string> cls = has("exclude.classes") ? array(kv["exclude.classes"]) : std::vector<std::string>();
    if ((int)cls.size() > kMaxExclusions) cls.resize(kMaxExclusions);
    f.setInt(L"exclude", L"count", (int)cls.size());
    for (size_t i = 0; i < cls.size(); i++) {
        f.setStr(L"exclude", (L"e" + std::to_wstring(i)).c_str(), fromUtf8(cls[i]));
        f.setInt(L"exclude", (L"m" + std::to_wstring(i)).c_str(), 0);   // Ignore everything, as before
        f.setInt(L"exclude", (L"p" + std::to_wstring(i)).c_str(), 0);
    }
    return f.save(iniPath);
}

void migrateLegacyLinuxConfig() {
    std::wstring ini = cfgPath();
    std::string toml = toUtf8(cfgDir() + L"/config.toml");
    struct stat st;
    if (::stat(toUtf8(ini).c_str(), &st) == 0 || ::stat((toUtf8(ini) + ".bak").c_str(), &st) == 0) return;
    std::ifstream f(toml);
    if (!f) return;
    std::stringstream ss; ss << f.rdbuf();
    migrateLegacyToml(ss.str(), ini);
}

} // namespace smooly
