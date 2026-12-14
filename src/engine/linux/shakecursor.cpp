#include "shakecursor.h"

#include "pixscale.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace smooly { namespace lnx { namespace shakecursor {
namespace {

const uint32_t kImage = 0xfffd0002;

uint32_t rd32(const std::string& b, size_t at) {
    if (at + 4 > b.size()) return 0;
    const auto* p = reinterpret_cast<const unsigned char*>(b.data() + at);
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}
void wr32(std::string& b, uint32_t v) { char c[4] = { (char)v, (char)(v >> 8), (char)(v >> 16), (char)(v >> 24) }; b.append(c, 4); }

bool readFile(const std::string& path, std::string* out, size_t cap) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss; ss << f.rdbuf();
    *out = ss.str();
    return out->size() <= cap;
}
bool isFile(const std::string& p) { struct stat st; return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode); }
bool isDir(const std::string& p)  { struct stat st; return ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode); }

std::string home() { const char* h = std::getenv("HOME"); return h && *h ? h : "/"; }

std::vector<std::string> searchDirs() {
    std::vector<std::string> d;
    auto split = [&](const std::string& s, const std::string& suffix) {
        size_t a = 0;
        while (a <= s.size()) {
            size_t c = s.find(':', a); if (c == std::string::npos) c = s.size();
            std::string p = s.substr(a, c - a);
            if (!p.empty()) {
                if (p[0] == '~') p = home() + p.substr(1);
                d.push_back(p + suffix);
            }
            a = c + 1;
        }
    };
    if (const char* x = std::getenv("XCURSOR_PATH"); x && *x) { split(x, ""); return d; }
    d.push_back(userIconsDir());
    d.push_back(home() + "/.icons");
    const char* dd = std::getenv("XDG_DATA_DIRS");
    split(dd && *dd ? dd : "/usr/local/share:/usr/share", "/icons");
    d.push_back("/usr/share/pixmaps");
    return d;
}

std::string inheritsOf(const std::string& themeDir) {
    std::string t;
    if (!readFile(themeDir + "/index.theme", &t, 1 << 16)) return "";
    std::istringstream in(t); std::string line;
    while (std::getline(in, line)) {
        if (line.compare(0, 8, "Inherits") != 0) continue;
        size_t eq = line.find('='); if (eq == std::string::npos) continue;
        std::string v = line.substr(eq + 1);
        size_t end = v.find_first_of(",;"); if (end != std::string::npos) v = v.substr(0, end);
        v.erase(0, v.find_first_not_of(" \t\""));
        v.erase(v.find_last_not_of(" \t\"\r") + 1);
        return v;
    }
    return "";
}

std::string findIn(const std::string& theme, int depth) {
    if (theme.empty() || depth > 4 || theme.find('/') != std::string::npos) return "";
    static const char* const kNames[] = { "default", "left_ptr", "arrow", "top_left_arrow" };
    const auto dirs = searchDirs();
    for (auto& d : dirs)
        for (auto n : kNames) {
            std::string p = d + "/" + theme + "/cursors/" + n;
            if (isFile(p)) return p;
        }
    for (auto& d : dirs)
        if (isDir(d + "/" + theme)) {
            std::string inh = inheritsOf(d + "/" + theme);
            if (!inh.empty() && inh != theme) return findIn(inh, depth + 1);
            break;
        }
    return "";
}

bool writeAtomic(const std::string& path, const std::string& data) {
    const std::string tmp = path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    if (std::fclose(f) != 0 || !ok) { ::unlink(tmp.c_str()); return false; }
    return ::rename(tmp.c_str(), path.c_str()) == 0;
}

void mkdirs(const std::string& path) {
    for (size_t i = 1; i <= path.size(); i++)
        if (i == path.size() || path[i] == '/') ::mkdir(path.substr(0, i).c_str(), 0755);
}

}  // namespace

std::string userIconsDir() {
    const char* x = std::getenv("XDG_DATA_HOME");
    return (x && *x == '/' ? std::string(x) : home() + "/.local/share") + "/icons";
}

bool readLargest(const std::string& path, Image* out) {
    std::string b;
    if (!readFile(path, &b, 64u << 20) || b.size() < 16 || b.compare(0, 4, "Xcur") != 0) return false;
    const uint32_t hdr = rd32(b, 4), n = rd32(b, 12);
    if (n == 0 || n > 4096 || hdr + 12ull * n > b.size()) return false;
    uint32_t best = 0, pos = 0;
    for (uint32_t i = 0; i < n; i++) {
        const size_t e = hdr + 12ull * i;
        if (rd32(b, e) != kImage) continue;
        const uint32_t sub = rd32(b, e + 4);
        if (sub > best) { best = sub; pos = rd32(b, e + 8); }   // first frame of the largest size
    }
    if (!best) return false;
    const uint32_t w = rd32(b, pos + 16), h = rd32(b, pos + 20);
    if (rd32(b, pos + 4) != kImage || w == 0 || h == 0 || w > 1024 || h > 1024) return false;
    const size_t at = pos + rd32(b, pos), bytes = 4ull * w * h;
    if (at + bytes > b.size()) return false;
    out->w = (int)w; out->h = (int)h; out->nominal = (int)best;
    out->hotX = (int)std::min(rd32(b, pos + 24), w - 1); out->hotY = (int)std::min(rd32(b, pos + 28), h - 1);
    out->px.assign(b.begin() + at, b.begin() + at + bytes);   // little-endian ARGB = B G R A bytes
    return true;
}

std::string encode(const std::vector<Image>& frames) {
    std::string out;
    out.append("Xcur", 4); wr32(out, 16); wr32(out, 0x10000); wr32(out, (uint32_t)frames.size());
    uint32_t pos = 16 + 12 * (uint32_t)frames.size();
    for (auto& f : frames) { wr32(out, kImage); wr32(out, (uint32_t)f.nominal); wr32(out, pos); pos += 36 + 4 * f.w * f.h; }
    for (auto& f : frames) {
        wr32(out, 36); wr32(out, kImage); wr32(out, (uint32_t)f.nominal); wr32(out, 1);
        wr32(out, (uint32_t)f.w); wr32(out, (uint32_t)f.h); wr32(out, (uint32_t)f.hotX); wr32(out, (uint32_t)f.hotY); wr32(out, 0);
        out.append(reinterpret_cast<const char*>(f.px.data()), f.px.size());
    }
    return out;
}

std::string findArrow(const std::string& theme) { return findIn(theme, 0); }

std::vector<int> sizesFor(int base, double factor, const std::vector<int>& scales) {
    std::vector<int> out;
    base = std::clamp(base, 8, 256);
    const int top = std::min(512, (int)std::lround(base * std::max(1.0, factor)));
    const int step = std::max(1, (int)std::lround(base / 12.0));
    for (int s : scales.empty() ? std::vector<int>{ 1 } : scales) {
        s = std::clamp(s, 1, 4);
        for (int px = base; ; px += step) {
            const int v = std::min(px, top) * s;
            if (v <= 1024) out.push_back(v);
            if (px >= top) break;
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

int snap(const std::vector<int>& sizes, int px) {
    int best = px, bd = 1 << 30;
    for (int s : sizes) if (std::abs(s - px) < bd) { bd = std::abs(s - px); best = s; }
    return best;
}

bool build(const std::string& iconsDir, const std::string& name, const std::string& arrowFile,
           const std::vector<int>& sizes) {
    struct stat st{};
    if (arrowFile.empty() || ::stat(arrowFile.c_str(), &st) != 0 || sizes.empty()) return false;
    const std::string dir = iconsDir + "/" + name, cur = dir + "/cursors";
    std::string stamp = "smooly-shake 1\n" + arrowFile + "\n" + std::to_string((long long)st.st_mtime) + " " +
                        std::to_string((long long)st.st_size) + "\n";
    for (int s : sizes) stamp += std::to_string(s) + " ";
    std::string old;
    if (readFile(dir + "/.smooly-stamp", &old, 1 << 16) && old == stamp && isFile(cur + "/default")) return true;

    Image src;
    if (!readLargest(arrowFile, &src)) return false;
    std::vector<Image> frames;
    frames.reserve(sizes.size());
    for (int s : sizes) {
        const double k = (double)s / std::max(1, src.nominal);
        Image f;
        f.w = std::max(1, (int)std::lround(src.w * k)); f.h = std::max(1, (int)std::lround(src.h * k));
        f.hotX = std::clamp((int)std::lround(src.hotX * k), 0, f.w - 1);
        f.hotY = std::clamp((int)std::lround(src.hotY * k), 0, f.h - 1);
        f.nominal = s;
        f.px = (f.w == src.w && f.h == src.h) ? src.px : pix::resample(src.px.data(), src.w, src.h, f.w, f.h, true);
        if (f.px.empty()) return false;
        frames.push_back(std::move(f));
    }
    mkdirs(cur);
    if (!writeAtomic(cur + "/default", encode(frames))) return false;
    for (const char* alias : { "left_ptr", "arrow" }) {
        const std::string p = cur + "/" + alias;
        ::unlink(p.c_str());
        if (::symlink("default", p.c_str()) != 0) { /* the default name alone still works */ }
    }
    writeAtomic(dir + "/index.theme",
                "[Icon Theme]\nName=" + name + "\nComment=smooly: the arrow at every size shake to locate passes through\n");
    return writeAtomic(dir + "/.smooly-stamp", stamp);
}

}}} // namespace smooly::lnx::shakecursor
