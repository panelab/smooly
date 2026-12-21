#include "store.h"
#include "ini.h"
#include <cmath>
#include <cwctype>
#include <map>
#include <cstdio>
#include <cstdlib>
#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#  include <shlobj.h>
#else
#  include <pwd.h>
#  include <sys/stat.h>
#  include <unistd.h>
#endif

std::mutex           g_mutex;
Config               g_cfg;
std::vector<BtnMap>  g_maps;
std::vector<Profile> g_profiles;
int                  g_activeProf = 0;
int                  g_nextProfId = 1;
bool                 g_firstRun = false;
std::atomic<int>     g_exclGen{1};
ProfileRules         g_rules;

// config.ini as last read or written. Sections smooly doesn't model ([suggested],
// [warned], [logitech] "seen" keys) live only here and survive every save.
static Ini g_ini;

// ---- paths ---------------------------------------------------------------------------
static bool fileExists(const std::wstring& p) {
#ifdef _WIN32
    return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
#else
    struct stat st; return ::stat(toUtf8(p).c_str(), &st) == 0;
#endif
}
static void makeDir(const std::wstring& d) {
#ifdef _WIN32
    CreateDirectoryW(d.c_str(), nullptr);
#else
    // mkdir -p
    std::string s = toUtf8(d);
    for (size_t i = 1; i <= s.size(); i++)
        if (i == s.size() || s[i] == '/') { std::string part = s.substr(0, i); ::mkdir(part.c_str(), 0755); }
#endif
}
static bool copyFile(const std::wstring& from, const std::wstring& to) {
#ifdef _WIN32
    return CopyFileW(from.c_str(), to.c_str(), FALSE) != 0;
#else
    FILE* a = std::fopen(toUtf8(from).c_str(), "rb"); if (!a) return false;
    FILE* b = std::fopen(toUtf8(to).c_str(), "wb");   if (!b) { std::fclose(a); return false; }
    char buf[8192]; size_t n; bool ok = true;
    while ((n = std::fread(buf, 1, sizeof buf, a)) > 0) if (std::fwrite(buf, 1, n, b) != n) { ok = false; break; }
    std::fclose(a); ok = std::fclose(b) == 0 && ok;
    return ok;
#endif
}
// A config.ini worth keeping: it parses and holds at least one section. An emptied file
// (a crash mid-write on a filesystem without ordered data) must neither load as "all
// defaults" while a good .bak exists nor be copied over that .bak by the next save.
static bool usableConfig(const std::wstring& p) {
    Ini t;
    return t.load(p) && (t.hasSection(L"scroll") || t.hasSection(L"buttons") || t.hasSection(L"pointer")
                         || t.hasSection(L"cursor") || t.hasSection(L"profiles") || t.hasSection(L"exclude"));
}
static void removeFile(const std::wstring& p) {
#ifdef _WIN32
    DeleteFileW(p.c_str());
#else
    ::unlink(toUtf8(p).c_str());
#endif
}
static std::wstring envW(const char* name) {
#ifdef _WIN32
    std::wstring wn(name, name + strlen(name)), buf(1024, L'\0');
    DWORD n = GetEnvironmentVariableW(wn.c_str(), &buf[0], (DWORD)buf.size());
    if (n >= buf.size()) {   // too small: n is the size needed
        buf.assign(n, L'\0');
        n = GetEnvironmentVariableW(wn.c_str(), &buf[0], (DWORD)buf.size());
        if (n >= buf.size()) n = 0;
    }
    buf.resize(n);
    return buf;
#else
    const char* v = std::getenv(name); return v ? fromUtf8(v) : std::wstring();
#endif
}
// Where per-user files go, never "" (that would put them at the filesystem root).
// Windows: %APPDATA% (local: %LOCALAPPDATA%), else the known folder itself.
// POSIX: $HOME, else the passwd entry, else a per-user folder in /tmp, said on stderr.
static std::wstring userBase(bool local) {
#ifdef _WIN32
    std::wstring v = envW(local ? "LOCALAPPDATA" : "APPDATA");
    if (!v.empty()) return v;
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(local ? FOLDERID_LocalAppData : FOLDERID_RoamingAppData, 0, nullptr, &p)) && p && *p)
        v = p;
    CoTaskMemFree(p);
    if (!v.empty()) return v;
    std::fprintf(stderr, "smooly: no AppData folder, settings go to the temp folder\n");
    wchar_t t[MAX_PATH + 1]; DWORD n = GetTempPathW(MAX_PATH + 1, t);
    v = (n && n <= MAX_PATH) ? std::wstring(t, n) : std::wstring(L"C:\\");
    if (v.back() == L'\\') v.pop_back();
    return v;
#else
    (void)local;
    std::wstring h = envW("HOME");
    if (!h.empty() && h[0] == L'/') return h;
    if (const passwd* pw = getpwuid(getuid())) if (pw->pw_dir && pw->pw_dir[0] == '/') return fromUtf8(pw->pw_dir);
    std::fprintf(stderr, "smooly: no home folder (HOME unset), settings go to /tmp\n");
    return L"/tmp/smooly-" + std::to_wstring((unsigned long)getuid());
#endif
}
// $XDG_*_HOME when set to an absolute path (the spec ignores relative ones), else HOME/fallback.
#ifndef _WIN32
static std::wstring xdgDir(const char* var, const wchar_t* fallback) {
    std::wstring x = envW(var);
    return (!x.empty() && x[0] == L'/') ? x : userBase(false) + fallback;
}
#endif

std::wstring cfgDir() {
    static std::wstring dir;
    if (!dir.empty()) return dir;
    std::wstring home = envW("SMOOLY_HOME");
    if (!home.empty()) dir = home;
    else {
#ifdef _WIN32
        dir = userBase(false) + L"\\smooly";
#else
        dir = xdgDir("XDG_CONFIG_HOME", L"/.config") + L"/smooly";
#endif
    }
    makeDir(dir);
    return dir;
}
std::wstring cursorCacheDir() {
    static std::wstring dir;
    if (!dir.empty()) return dir;
    std::wstring home = envW("SMOOLY_HOME");
#ifdef _WIN32
    if (!home.empty()) dir = home + L"\\cursors-cache";
    else {
        std::wstring local = userBase(true);
        makeDir(local + L"\\smooly");
        dir = local + L"\\smooly\\cursors";
    }
#else
    if (!home.empty()) dir = home + L"/cursors-cache";
    else {
        std::wstring base = xdgDir("XDG_CACHE_HOME", L"/.cache") + L"/smooly";
        makeDir(base);
        dir = base + L"/cursors";
    }
#endif
    makeDir(dir);
    return dir;
}
#ifdef _WIN32
static const wchar_t kSep = L'\\';
#else
static const wchar_t kSep = L'/';
#endif
std::wstring cfgPath() { return cfgDir() + kSep + L"config.ini"; }
std::wstring profPath(int id) {
    if (id == 0) return cfgPath();
    return cfgDir() + kSep + L"profile-" + std::to_wstring(id) + L".ini";
}
std::wstring profileName(int id) {
    for (auto& p : g_profiles) if (p.id == id) return p.name;
    return L"Main";
}

void copyGlobals(Config& dst, const Config& src) {
    dst.enabled = src.enabled; dst.startup = src.startup; dst.autoUpdate = src.autoUpdate; dst.lang = src.lang;
    dst.theme = src.theme; dst.size = src.size; dst.cursorScale = src.cursorScale;
    dst.shake = src.shake; dst.shakeSens = src.shakeSens; dst.shakeSize = src.shakeSize; dst.shakeZoom = src.shakeZoom;
    dst.shakeBlur = src.shakeBlur;
    dst.gestures = src.gestures; dst.debounce = src.debounce; dst.trail = src.trail; dst.holdPulse = src.holdPulse;
    dst.lockPointer = src.lockPointer; dst.trackpadSwipe = src.trackpadSwipe;
    dst.onlyListed = src.onlyListed; dst.logi = src.logi; dst.smartShift = src.smartShift;
    dst.exclude = src.exclude; dst.exclMode = src.exclMode; dst.exclProf = src.exclProf;
}

bool wildMatch(const wchar_t* p, const wchar_t* s) {
    const wchar_t* star = nullptr; const wchar_t* ss = s;
    while (*s) {
        if (*p == L'?' || towlower((wint_t)*p) == towlower((wint_t)*s)) { p++; s++; continue; }
        if (*p == L'*') { star = p++; ss = s; continue; }
        if (star) { p = star + 1; s = ++ss; continue; }
        return false;
    }
    while (*p == L'*') p++;
    return !*p;
}
bool isDeviceRule(const std::wstring& e) { return e.size() > 7 && iequals(e.substr(0, 7), L"device:"); }

// INI keys for the action slots. Click / Double / Triple / Hold keep their pre-1.1 names
// so older configs load unchanged; the slots added later use a<slot>_<map>.
static void slotKeys(int t, int i, std::wstring& ka, std::wstring& kk, std::wstring& kt) {
    static const wchar_t* oa[4] = { L"c", L"d", L"tr", L"h" };
    static const wchar_t* ok[4] = { L"kc", L"kd", L"kt", L"kh" };
    static const wchar_t* ot[4] = { L"tc", L"td", L"tt", L"th" };
    std::wstring n = std::to_wstring(i);
    if (t < 4) { ka = oa[t] + n; kk = ok[t] + n; kt = ot[t] + n; }
    else { std::wstring ts = std::to_wstring(t); ka = L"a" + ts + L"_" + n; kk = L"k" + ts + L"_" + n; kt = L"t" + ts + L"_" + n; }
}
static std::wstring K(const wchar_t* p, int i) { return p + std::to_wstring(i); }

// ---- load ----------------------------------------------------------------------------
void DefaultMaps(std::vector<BtnMap>& maps) {
    maps.clear();
    BtnMap b3; b3.button = 3; b3.drag = 7;   // Gesture: the click stays a middle click
    b3.act[T_GU] = 20;
#ifdef __APPLE__
    b3.act[T_GD] = ACT_APPWINDOWS;
#else
    b3.act[T_GD] = 21;
#endif
    b3.act[T_GL] = 23; b3.act[T_GR] = 22;   // the hand pushes the desktop away, as on a trackpad
    maps.push_back(b3);
    BtnMap b4; b4.button = 4; maps.push_back(b4);
    BtnMap b5; b5.button = 5; b5.scroll = 2; b5.drag = 1; maps.push_back(b5);
}

static void loadProfileIni(const Ini& f, Config& c, std::vector<BtnMap>& maps, bool main) {
    auto I = [&](const wchar_t* sec, const std::wstring& k, int def) { return f.getInt(sec, k.c_str(), def); };
    // Up to 0.3.0 "enabled" was the Scrolling page's smooth-scroll switch. It is the master
    // switch now, so an old config carries its value over to scrollOn instead.
    bool hasScrollOn = f.has(L"scroll", L"scrollOn");
    c.scrollOn   = hasScrollOn ? I(L"scroll", L"scrollOn", 1) : I(L"scroll", L"enabled", 1);
    c.smoothness = clampIdx(I(L"scroll", L"smoothness", 3), 6, 3);
    c.speed      = I(L"scroll", L"speed",      1);
    c.accel      = I(L"scroll", L"accel",      2);
    c.reverse    = I(L"scroll", L"reverse",    0);
    c.horizontal = I(L"scroll", L"horizontal", 1);
    c.shiftHoriz = clampIdx(I(L"scroll", L"shiftHoriz", 1), 3, 1);
    c.hspeed     = clampIdx(I(L"scroll", L"hspeed",     1), 4, 1);
    c.reverseH   = I(L"scroll", L"reverseH",   0);
    c.tpDir      = clampIdx(I(L"scroll", L"tpDir", 0), 3, 0);
    c.tpSpeed    = I(L"scroll", L"tpSpeed", 100);
    if (c.tpSpeed < 25) c.tpSpeed = 25; else if (c.tpSpeed > 300) c.tpSpeed = 300;
    c.tpMods     = I(L"scroll", L"tpMods", 1) ? 1 : 0;
    // Speed and acceleration became sliders; the old preset index seeds them once.
    // Every save writes "speed" too, so only a file without "speedPx" is from before the sliders.
    const bool legacy = f.has(L"scroll", L"speed") && !f.has(L"scroll", L"speedPx");
    c.speedPx    = I(L"scroll", L"speedPx", legacy ? (int)kStepBySpeed[clampIdx(c.speed, 5, 1)] : kDefaultSpeedPx);
    c.accelAmt   = I(L"scroll", L"accelAmt", legacy ? (int)(kAccelByLevel[clampIdx(c.accel, 4, 2)] * 10 + 0.5) : kDefaultAccelAmt);
    c.accelRamp  = I(L"scroll", L"accelRamp", 5);
    c.glide      = I(L"scroll", L"glide",   100);
    c.turbo      = I(L"scroll", L"turbo",    30);
    c.zoomSpeed = I(L"scroll", L"zoomSpeed", 100);
    c.precise    = I(L"scroll", L"precise",  30);
    auto lim = [](int& v, int lo, int hi) { if (v < lo) v = lo; if (v > hi) v = hi; };
    lim(c.speedPx, 30, 600); lim(c.accelAmt, 0, 40); lim(c.accelRamp, 2, 12);
    lim(c.zoomSpeed, 10, 200); lim(c.glide, 40, 250);   lim(c.turbo, 15, 80);   lim(c.precise, 10, 80);
    // 0.6.22 moved the wheel to new curves and acceleration. Values tuned for
    // the old curves feel wrong on the new ones, so the wheel feel starts over once
    // ("feelV2" unset; 0.3.x configs migrate above instead). Direction, keys and the rest are kept.
    if (!legacy && f.has(L"scroll", L"smoothness") && !f.has(L"scroll", L"feelV2")) { if (c.smoothness) c.smoothness = 3; c.speedPx = kDefaultSpeedPx; c.glide = 100; c.accelAmt = kDefaultAccelAmt; }
    // "Smooth the tilt wheel" off used to mean native tilt; that is now a tilt mode.
    c.tilt       = clampIdx(I(L"scroll", L"tilt", c.horizontal ? 0 : 1), kNumTiltActions, 0);
    c.ctrlTurbo  = I(L"scroll", L"ctrlTurbo",  0);
    c.modCtrl    = clampIdx(I(L"scroll", L"modCtrl", c.ctrlTurbo ? 1 : 0), kNumModActions, 0);
    c.modAlt     = clampIdx(I(L"scroll", L"modAlt",  0), kNumModActions, 0);
    c.modCmd     = clampIdx(I(L"scroll", L"modCmd",  0), kNumModActions, 0);
    c.slowPrecise = I(L"scroll", L"slowPrecise", 0);
#ifdef __APPLE__
    // macOS default layout: ⇧ scrolls sideways, ⌘ zooms, ⌃ scrolls swiftly,
    // ⌥ precisely. Applied once to every config from before it ("modsV3" unset), including
    // ones an earlier version had already given other keys (0.6.12's migration skipped
    // those, leaving ⌃ on zoom and the rest empty). Changes made afterwards are kept.
    if (!f.has(L"scroll", L"modsV3")) { c.shiftHoriz = 1; c.modCtrl = 1; c.modAlt = 2; c.modCmd = 5; }
#endif
    c.holdDelay  = clampIdx(I(L"buttons2", L"holdDelay", 1), 4, 1);
    c.dblSpeed   = clampIdx(I(L"buttons2", L"dblSpeed",  1), 4, 1);
    c.dragZone   = clampIdx(I(L"buttons2", L"dragZone",  1), 4, 1);
    c.invertDrag = I(L"buttons2", L"invertDrag", 0);
    c.buttonsOn  = I(L"buttons2", L"buttonsOn",  1);
    c.reverseCS  = I(L"buttons2", L"reverseCS",  0);
    c.autoSpeed  = clampIdx(I(L"buttons2", L"autoSpeed", 1), 3, 1);
    c.deskDist   = clampIdx(I(L"buttons2", L"deskDist",  1), 3, 1);
    c.autoClickHz= clampIdx(I(L"buttons2", L"autoClickHz", 1), 4, 1);
    c.altDrag    = clampIdx(I(L"buttons2", L"altDrag", 0), 3, 0);
    c.pointerSpeed = I(L"pointer", L"speed",   0);
    c.noAccel      = I(L"pointer", L"noAccel", 0);
    if (c.pointerSpeed < 0 || c.pointerSpeed > 20) c.pointerSpeed = 0;
    c.stopRev      = I(L"scroll", L"stopRev", 1) ? 1 : 0;
    c.stopMove     = I(L"scroll", L"stopMove", 0) ? 1 : 0;
    c.curve        = I(L"pointer", L"curve", 0) ? 1 : 0;
    c.curveSens    = I(L"pointer", L"curveSens", 10);
    c.curveAccel   = I(L"pointer", L"curveAccel", 8);
    c.curveCap     = I(L"pointer", L"curveCap", 30);
    c.curveOffset  = I(L"pointer", L"curveOffset", 2);
    lim(c.curveSens, 2, 30); lim(c.curveAccel, 0, 50); lim(c.curveCap, 10, 60); lim(c.curveOffset, 0, 10);

    maps.clear();
    int n = I(L"buttons", L"count", -1);
    if (n < 0 && main) {                      // first run: seed sensible defaults so it works out of the box
        DefaultMaps(maps);
        return;
    }
    if (n > kMaxMaps) n = kMaxMaps;
    for (int i = 0; i < n; i++) {
        BtnMap m;
        m.button = I(L"buttons", K(L"b", i), 4);
        m.mods   = I(L"buttons", K(L"m", i), 0) & 15;
        m.with   = I(L"buttons", K(L"w", i), 0);
        m.name   = f.getStr(L"buttons", K(L"n", i).c_str()).substr(0, 63);
        m.scroll = clampIdx(I(L"buttons", K(L"s", i), 0), kNumScrollActions, 0);
        m.drag   = clampIdx(I(L"buttons", K(L"g", i), 0), kNumDragActions, 0);
        m.holdDly= clampIdx(I(L"buttons", K(L"hd", i), 0), 5, 0);
        m.dblSpd = clampIdx(I(L"buttons", K(L"ds", i), 0), 5, 0);
        m.rep    = I(L"buttons", K(L"rp", i), 0) ? 1 : 0;
        for (int t = 0; t < T_NUM; t++) {
            std::wstring ka, kk, kt; slotKeys(t, i, ka, kk, kt);
            m.act[t] = clampIdx(I(L"buttons", ka, 0), kNumButtonActions, 0);
            m.key[t] = I(L"buttons", kk, 0);
            m.txt[t] = f.getStr(L"buttons", kt.c_str()).substr(0, 511);
        }
        // Gesture directions used their own short action list before they moved onto
        // the full one. Translate them the first time this config is read.
        std::wstring ka, kk, kt; slotKeys(T_GU, i, ka, kk, kt);
        if (!f.has(L"buttons", ka.c_str())) {
            static const wchar_t* old[4] = { L"gu", L"gd", L"gl", L"gr" };
            for (int d = 0; d < 4; d++) {
                int g = I(L"buttons", K(old[d], i), 0);
                if (g > 0 && g < (int)(sizeof(kGestureToAction) / sizeof(kGestureToAction[0]))) m.act[T_GU + d] = kGestureToAction[g];
            }
        }
        if (m.button < 1 || m.button > 9) continue;            // 6 / 7 tilt left / right, 8 / 9 Logitech
        if (m.with == m.button || m.with < 0 || m.with > 5) m.with = 0;
        if (m.button == 1 && !m.mods && !m.with) continue;     // a plain left click always stays native
        maps.push_back(m);
    }
}

void LoadProfile(const std::wstring& p, Config& c, std::vector<BtnMap>& maps, bool main) {
    Ini f; f.load(p);
    loadProfileIni(f, c, maps, main);
}

// Everything LoadConfig reads from disk, before any of it goes live.
struct LoadedConfig {
    Ini ini; Config cfg; std::vector<BtnMap> maps; std::vector<Profile> profiles;
    int nextId = 1; bool firstRun = false;
};
// The disk half of LoadConfig: touches no global, so it runs without g_mutex.
static LoadedConfig readConfig() {
    LoadedConfig lc;
    std::wstring p = cfgPath();
    // A crash or power cut mid-save can leave config.ini missing; SaveConfig keeps the
    // previous good copy next to it, so fall back to that before seeding defaults.
    if ((!fileExists(p) || !usableConfig(p)) && usableConfig(p + L".bak")) copyFile(p + L".bak", p);
    lc.firstRun = !fileExists(p);
    lc.ini.load(p);
    const Ini& f = lc.ini;
    auto I = [&](const wchar_t* sec, const wchar_t* k, int def) { return f.getInt(sec, k, def); };

    Config& c = lc.cfg;
    loadProfileIni(f, c, lc.maps, true);
    bool hasScrollOn = f.has(L"scroll", L"scrollOn");
    c.enabled    = hasScrollOn ? I(L"scroll", L"enabled", 1) : 1;
    c.gestures   = I(L"scroll", L"gestures",   0);
    c.shake      = I(L"scroll", L"shake",      1);
    c.shakeSens  = clampIdx(I(L"pointer", L"shakeSens", 1), 3, 1);
    c.shakeSize  = clampIdx(I(L"pointer", L"shakeSize", 1), 3, 1);
    c.shakeZoom  = f.has(L"pointer", L"shakeZoom") ? I(L"pointer", L"shakeZoom", 240) : (int)std::lround(kShakeSizeMul[c.shakeSize] * 100);
    if (c.shakeZoom < kShakeZoomMin) c.shakeZoom = kShakeZoomMin;
    if (c.shakeZoom > kShakeZoomMax) c.shakeZoom = kShakeZoomMax;
    c.shakeBlur  = I(L"pointer", L"shakeBlur", 1) ? 1 : 0;
    c.debounce   = clampIdx(I(L"buttons2", L"debounce", 0), 3, 0);
    c.trail      = I(L"buttons2", L"trail", 1);
    c.holdPulse  = I(L"buttons2", L"holdPulse", 1);
    c.lockPointer = I(L"buttons2", L"lockPointer", 0);
    c.trackpadSwipe = I(L"buttons2", L"trackpadSwipe", 1) ? 1 : 0;
    c.onlyListed = I(L"exclude", L"onlyListed", 0);
    c.logi       = I(L"logitech", L"hidpp", 1) ? 1 : 0;
    c.smartShift = clampIdx(I(L"logitech", L"smartShift", 0), 6, 0);
    c.startup    = I(L"scroll", L"startup", 0);   // the engine replaces this with the OS's own answer
    c.autoUpdate = I(L"scroll", L"autoUpdate", 1);
    c.lang       = I(L"scroll", L"lang", 0);          // range-checked by the app, which owns the list
    c.theme      = f.getStr(L"cursor", L"theme").substr(0, 127);
    c.size       = clampIdx(I(L"cursor", L"size", 1), 4, 1);
    c.cursorScale = f.has(L"cursor", L"scale") ? I(L"cursor", L"scale", 100) : kSizeScale[c.size];
    if (c.cursorScale < kCursorScaleMin) c.cursorScale = kCursorScaleMin;
    if (c.cursorScale > kCursorScaleMax) c.cursorScale = kCursorScaleMax;
    int ex = I(L"exclude", L"count", 0);
    if (ex > kMaxExclusions) ex = kMaxExclusions;
    for (int i = 0; i < ex; i++) {
        std::wstring v = f.getStr(L"exclude", K(L"e", i).c_str());
        int md = clampIdx(I(L"exclude", K(L"m", i).c_str(), 0), kExclSmooth + 1, 0);
        int pr = I(L"exclude", K(L"p", i).c_str(), 0);
        if (!v.empty()) { c.exclude.push_back(v); c.exclMode.push_back(md); c.exclProf.push_back(pr); }
    }
    Profile main; main.id = 0; main.name = L"Main"; main.cfg = c; main.maps = lc.maps;
    lc.profiles.push_back(main);
    lc.nextId = I(L"profiles", L"nextId", 1);
    if (lc.nextId < 1) lc.nextId = 1;   // id 0 is Main: profPath(0) is config.ini itself
    int np = I(L"profiles", L"count", 0);
    if (np > kMaxProfiles - 1) np = kMaxProfiles - 1;
    for (int i = 0; i < np; i++) {
        Profile pr;
        pr.id = I(L"profiles", K(L"id", i).c_str(), 0);
        pr.name = f.getStr(L"profiles", K(L"name", i).c_str()).substr(0, 63);
        if (pr.id <= 0 || pr.name.empty()) continue;
        bool seen = false;                  // two entries on one file: deleting one would delete both
        for (const auto& q : lc.profiles) if (q.id == pr.id) seen = true;
        if (seen) continue;
        LoadProfile(profPath(pr.id), pr.cfg, pr.maps, false);
        copyGlobals(pr.cfg, c);
        if (pr.id >= lc.nextId) lc.nextId = pr.id + 1;
        lc.profiles.push_back(pr);
    }
    return lc;
}
// The in-memory half: makes what readConfig found live. Under g_mutex when an engine runs.
static void applyConfig(LoadedConfig& lc) {
    g_ini = std::move(lc.ini);
    g_cfg = lc.cfg;
    g_maps = std::move(lc.maps);
    g_profiles = std::move(lc.profiles);
    g_nextProfId = lc.nextId;
    g_firstRun = lc.firstRun;
    g_activeProf = 0;
    g_rules = ProfileRules();
    g_exclGen.fetch_add(1);
}
void LoadConfig() { LoadedConfig lc = readConfig(); applyConfig(lc); }

// ---- save ----------------------------------------------------------------------------
static void saveProfileIni(Ini& f, const Config& c, const std::vector<BtnMap>& maps) {
    auto W = [&](const wchar_t* k, int v) { f.setInt(L"scroll", k, v); };
    W(L"scrollOn", c.scrollOn);     W(L"smoothness", c.smoothness);
    W(L"reverseH", c.reverseH);     W(L"tilt", c.tilt);
    W(L"tpDir", c.tpDir);           W(L"tpSpeed", c.tpSpeed);     W(L"tpMods", c.tpMods);
    W(L"speedPx", c.speedPx);       W(L"accelAmt", c.accelAmt);   W(L"accelRamp", c.accelRamp);
    W(L"zoomSpeed", c.zoomSpeed);
    W(L"glide", c.glide);           W(L"turbo", c.turbo);         W(L"precise", c.precise);
    W(L"speed",   c.speed);         W(L"accel",      c.accel);
    W(L"reverse", c.reverse);       W(L"horizontal", c.horizontal);
    W(L"shiftHoriz", c.shiftHoriz); W(L"hspeed", c.hspeed);
    W(L"ctrlTurbo", c.ctrlTurbo);
    W(L"modCtrl", c.modCtrl);       W(L"modAlt", c.modAlt);
    W(L"modCmd", c.modCmd);         W(L"slowPrecise", c.slowPrecise);
    W(L"modsV2", 1);                // keeps 0.6.12 from re-applying its defaults after a downgrade
#ifdef __APPLE__
    // Only macOS runs the migration, so only it marks it done: a backup saved on Windows or
    // Linux still gets the macOS defaults when restored on a Mac.
    W(L"modsV3", 1);
#endif
    W(L"feelV2", 1);                // the 0.6.22 wheel-feel reset ran (every platform)
    W(L"stopRev", c.stopRev);       W(L"stopMove", c.stopMove);
    f.setInt(L"pointer", L"speed",   c.pointerSpeed);
    f.setInt(L"pointer", L"noAccel", c.noAccel);
    f.setInt(L"pointer", L"curve", c.curve);           f.setInt(L"pointer", L"curveSens", c.curveSens);
    f.setInt(L"pointer", L"curveAccel", c.curveAccel); f.setInt(L"pointer", L"curveCap", c.curveCap);
    f.setInt(L"pointer", L"curveOffset", c.curveOffset);
    f.setInt(L"buttons2", L"holdDelay",  c.holdDelay);
    f.setInt(L"buttons2", L"dblSpeed",   c.dblSpeed);
    f.setInt(L"buttons2", L"dragZone",   c.dragZone);
    f.setInt(L"buttons2", L"invertDrag", c.invertDrag);
    f.setInt(L"buttons2", L"buttonsOn",  c.buttonsOn);
    f.setInt(L"buttons2", L"reverseCS",  c.reverseCS);
    f.setInt(L"buttons2", L"autoSpeed",  c.autoSpeed);
    f.setInt(L"buttons2", L"deskDist",   c.deskDist);
    f.setInt(L"buttons2", L"autoClickHz", c.autoClickHz);
    f.setInt(L"buttons2", L"altDrag",    c.altDrag);
    f.removeSection(L"buttons");                                   // clear stale entries
    f.setInt(L"buttons", L"count", (int)maps.size());
    for (size_t i = 0; i < maps.size(); i++) {
        const BtnMap& m = maps[i]; int n = (int)i;
        f.setInt(L"buttons", K(L"b", n).c_str(), m.button);
        if (m.mods) f.setInt(L"buttons", K(L"m", n).c_str(), m.mods);
        if (m.with) f.setInt(L"buttons", K(L"w", n).c_str(), m.with);
        if (!m.name.empty()) f.setStr(L"buttons", K(L"n", n).c_str(), m.name);
        f.setInt(L"buttons", K(L"s", n).c_str(), m.scroll);
        f.setInt(L"buttons", K(L"g", n).c_str(), m.drag);
        if (m.holdDly) f.setInt(L"buttons", K(L"hd", n).c_str(), m.holdDly);
        if (m.dblSpd)  f.setInt(L"buttons", K(L"ds", n).c_str(), m.dblSpd);
        if (m.rep)     f.setInt(L"buttons", K(L"rp", n).c_str(), m.rep);
        for (int t = 0; t < T_NUM; t++) {
            std::wstring ka, kk, kt; slotKeys(t, n, ka, kk, kt);
            if (t < 4 || m.act[t] || t == T_GU) f.setInt(L"buttons", ka.c_str(), m.act[t]);   // T_GU always: marks the new format
            if (m.key[t]) f.setInt(L"buttons", kk.c_str(), m.key[t]);
            if (!m.txt[t].empty()) f.setStr(L"buttons", kt.c_str(), m.txt[t]);
        }
    }
}

void SaveProfile(const std::wstring& p, const Config& c, const std::vector<BtnMap>& maps) {
    Ini f; f.load(p);
    saveProfileIni(f, c, maps);
    f.save(p);
}

// ---- writing ------------------------------------------------------------------------
// Every file write goes through the writer below. g_writeMx serialises writes: Ini::save
// writes <path>.tmp and renames it over the file, so two at once would trample the temp
// file. Snapshots are numbered under g_mutex (g_saveSeq) and g_written remembers, per
// file, the newest snapshot that reached it: a snapshot that loses the race for the
// writer lock to a newer one of the same file is dropped instead of putting old settings
// back. g_floor is the snapshot a reload (import, reset) made current; anything built
// before it is stale for every file.
static std::mutex g_writeMx;
static unsigned long long g_saveSeq = 0;                       // under g_mutex
static std::map<std::wstring, unsigned long long> g_written;   // under g_writeMx
static unsigned long long g_floor = 0;                         // under g_writeMx
static unsigned long long nextSeq() { return ++g_saveSeq; }    // caller holds g_mutex
static bool claimWrite(const std::wstring& path, unsigned long long seq) {   // caller holds g_writeMx
    if (seq < g_floor) return false;
    unsigned long long& last = g_written[path];
    if (seq < last) return false;
    last = seq;
    return true;
}
static void writeLocked(const PendingSave& ps) {   // caller holds g_writeMx
    const std::wstring cfg = cfgPath();
    for (auto& f : ps.files) {
        if (!claimWrite(f.first, ps.seq)) continue;
        if (ps.backup && f.first == cfg && usableConfig(cfg)) copyFile(cfg, cfg + L".bak");   // keep the last good copy
        f.second.save(f.first);
    }
    for (auto& pf : ps.profiles) {
        if (!claimWrite(pf.path, ps.seq)) continue;
        Ini f; f.load(pf.path);                    // small file; keeps keys we don't model
        saveProfileIni(f, pf.cfg, pf.maps);
        f.save(pf.path);
    }
    for (auto& r : ps.remove) if (claimWrite(r, ps.seq)) removeFile(r);
}

PendingSave BuildSave() {
    PendingSave out;
    out.seq = nextSeq();
    // The live settings belong to the active profile; the global part always goes to config.ini.
    if (g_activeProf > 0 && g_activeProf < (int)g_profiles.size()) {
        Profile& pr = g_profiles[g_activeProf];
        pr.cfg = g_cfg; pr.maps = g_maps;
        out.profiles.push_back({ profPath(pr.id), g_cfg, g_maps });   // merged with the file by WriteSave, off the lock
    } else {
        if (!g_profiles.empty()) { g_profiles[0].cfg = g_cfg; g_profiles[0].maps = g_maps; }
        saveProfileIni(g_ini, g_cfg, g_maps);
    }
    for (auto& pr : g_profiles) copyGlobals(pr.cfg, g_cfg);
    // Profiles swapped out since the last save (the app in front changed under an edit):
    // their edits live only in memory until written here.
    for (int i = 0; i < (int)g_profiles.size(); i++) {
        Profile& pr = g_profiles[i];
        if (!pr.unsaved) continue;
        pr.unsaved = false;
        if (i == g_activeProf) continue;                 // written above
        if (pr.id > 0) out.profiles.push_back({ profPath(pr.id), pr.cfg, pr.maps });
        else           saveProfileIni(g_ini, pr.cfg, pr.maps);
    }
    Ini& f = g_ini;
    f.setInt(L"scroll", L"enabled", g_cfg.enabled);
    f.setInt(L"scroll", L"gestures", g_cfg.gestures);
    f.setInt(L"scroll", L"shake",   g_cfg.shake);
    f.setInt(L"scroll", L"startup", g_cfg.startup);
    f.setInt(L"scroll", L"autoUpdate", g_cfg.autoUpdate);
    f.setInt(L"scroll", L"lang", g_cfg.lang);
    if (!f.has(L"scroll", L"scrollOn")) f.setInt(L"scroll", L"scrollOn", g_profiles.empty() ? g_cfg.scrollOn : g_profiles[0].cfg.scrollOn);
    f.setStr(L"cursor", L"theme", g_cfg.theme);
    f.setInt(L"cursor",  L"scale",   g_cfg.cursorScale);
    {   // the nearest old size, so an older smooly reading this file stays close
        int best = 1;
        for (int i = 0; i < 4; i++)
            if (std::abs(kSizeScale[i] - g_cfg.cursorScale) < std::abs(kSizeScale[best] - g_cfg.cursorScale)) best = i;
        f.setInt(L"cursor", L"size", best);
    }
    f.setInt(L"pointer",  L"shakeSens",  g_cfg.shakeSens);
    {   // the nearest old step too, for an older smooly
        int best = 0;
        for (int i = 1; i < 3; i++)
            if (std::fabs(kShakeSizeMul[i] * 100 - g_cfg.shakeZoom) < std::fabs(kShakeSizeMul[best] * 100 - g_cfg.shakeZoom)) best = i;
        f.setInt(L"pointer", L"shakeSize", best);
    }
    f.setInt(L"pointer",  L"shakeZoom",  g_cfg.shakeZoom);
    f.setInt(L"pointer",  L"shakeBlur",  g_cfg.shakeBlur);
    f.setInt(L"buttons2", L"debounce",   g_cfg.debounce);
    f.setInt(L"buttons2", L"trail",      g_cfg.trail);
    f.setInt(L"buttons2", L"holdPulse",  g_cfg.holdPulse);
    f.setInt(L"buttons2", L"lockPointer", g_cfg.lockPointer);
    f.setInt(L"buttons2", L"trackpadSwipe", g_cfg.trackpadSwipe);
    f.setInt(L"logitech", L"hidpp",      g_cfg.logi);
    f.setInt(L"logitech", L"smartShift", g_cfg.smartShift);
    f.removeSection(L"exclude");
    f.setInt(L"exclude", L"count", (int)g_cfg.exclude.size());
    f.setInt(L"exclude", L"onlyListed", g_cfg.onlyListed);
    for (size_t i = 0; i < g_cfg.exclude.size(); i++) {
        int n = (int)i;
        f.setStr(L"exclude", K(L"e", n).c_str(), g_cfg.exclude[i]);
        f.setInt(L"exclude", K(L"m", n).c_str(), i < g_cfg.exclMode.size() ? g_cfg.exclMode[i] : 0);
        f.setInt(L"exclude", K(L"p", n).c_str(), i < g_cfg.exclProf.size() ? g_cfg.exclProf[i] : 0);
    }
    f.removeSection(L"profiles");
    f.setInt(L"profiles", L"count", (int)g_profiles.size() - 1);
    f.setInt(L"profiles", L"nextId", g_nextProfId);
    for (size_t i = 1; i < g_profiles.size(); i++) {
        f.setInt(L"profiles", K(L"id", (int)i - 1).c_str(), g_profiles[i].id);
        f.setStr(L"profiles", K(L"name", (int)i - 1).c_str(), g_profiles[i].name);
    }
    out.files.push_back({ cfgPath(), g_ini });
    g_firstRun = false;
    return out;
}

void WriteSave(const PendingSave& ps) {
    std::lock_guard<std::mutex> lk(g_writeMx);
    writeLocked(ps);
}

// Replace the files on disk and load them back, with the disk I/O outside g_mutex. `io`
// runs under the writer lock, so no save lands between it and the read; the result goes
// live under g_mutex, and every snapshot built before that is dropped if it still arrives.
template <class F> static bool replaceAndReload(F io) {
    std::lock_guard<std::mutex> w(g_writeMx);
    if (!io()) return false;
    LoadedConfig lc = readConfig();
    std::lock_guard<std::mutex> lk(g_mutex);
    applyConfig(lc);
    g_floor = nextSeq();
    return true;
}

void SaveConfig() { WriteSave(BuildSave()); }

// ---- profiles ------------------------------------------------------------------------
bool SwapProfile(int k) {
    if (k < 0 || k >= (int)g_profiles.size()) k = 0;
    if (k == g_activeProf) return false;
    g_profiles[g_activeProf].cfg = g_cfg;
    g_profiles[g_activeProf].maps = g_maps;
    g_profiles[g_activeProf].unsaved = true;   // a save scheduled before the swap still writes it
    Config globals = g_cfg;
    g_cfg = g_profiles[k].cfg; copyGlobals(g_cfg, globals);
    g_maps = g_profiles[k].maps;
    g_activeProf = k;
    return true;
}
int CreateProfile(const std::wstring& name) {
    PendingSave ps; int k;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if ((int)g_profiles.size() >= kMaxProfiles || name.empty()) return -1;
        Profile np; np.id = g_nextProfId++; np.name = name.substr(0, 63);
        np.cfg = g_cfg; np.maps = g_maps;
        g_profiles.push_back(np);
        ps = BuildSave();
        ps.profiles.push_back({ profPath(np.id), np.cfg, np.maps });
        k = (int)g_profiles.size() - 1;
    }
    WriteSave(ps);
    return k;
}
void RenameProfile(int k, const std::wstring& name) {
    PendingSave ps;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (k <= 0 || k >= (int)g_profiles.size() || name.empty()) return;
        g_profiles[k].name = name.substr(0, 63);
        ps = BuildSave();
    }
    WriteSave(ps);
}
bool DeleteProfile(int k) {
    PendingSave ps;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (k <= 0 || k >= (int)g_profiles.size()) return false;
        if (g_activeProf == k) SwapProfile(0);
        int id = g_profiles[k].id;
        for (auto& p : g_cfg.exclProf) if (p == id) p = 0;
        g_profiles.erase(g_profiles.begin() + k);
        if (g_activeProf > k) g_activeProf--;
        if (g_rules.edit == k) g_rules.edit = 0; else if (g_rules.edit > k) g_rules.edit--;
        if (g_rules.pin == k) g_rules.pin = -1; else if (g_rules.pin > k) g_rules.pin--;
        g_rules.fg = g_rules.dev = -1;
        ps = BuildSave();
        ps.remove.push_back(profPath(id));
    }
    WriteSave(ps);
    return true;
}

// ---- flags ---------------------------------------------------------------------------
bool FlagGet(const wchar_t* sec, const std::wstring& key) { return g_ini.getInt(sec, key.c_str(), 0) != 0; }
bool FlagSetOnce(const wchar_t* sec, const std::wstring& key) {
    PendingSave ps;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (FlagGet(sec, key)) return false;
        g_ini.setInt(sec, key.c_str(), 1);
        ps.seq = nextSeq();
        ps.backup = false;
        ps.files.push_back({ cfgPath(), g_ini });
    }
    WriteSave(ps);
    return true;
}

// ---- backup / restore ----------------------------------------------------------------
static std::wstring stripExt(const std::wstring& f) {
    size_t dot = f.find_last_of(L'.'), sl = f.find_last_of(L"\\/");
    return (dot != std::wstring::npos && (sl == std::wstring::npos || dot > sl)) ? f.substr(0, dot) : f;
}
bool ExportSettings(const std::wstring& file) {
    PendingSave ps; std::vector<int> ids;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        ps = BuildSave();
        for (size_t i = 1; i < g_profiles.size(); i++) ids.push_back(g_profiles[i].id);
    }
    std::lock_guard<std::mutex> w(g_writeMx);   // what is live reaches the disk, then nothing writes while it is copied
    writeLocked(ps);
    if (!copyFile(cfgPath(), file)) return false;
    std::wstring base = stripExt(file);
    for (int id : ids) copyFile(profPath(id), base + L"-profile-" + std::to_wstring(id) + L".ini");
    return true;
}
bool ResetSettings(std::wstring* err) {
    int startup; std::vector<int> ids;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        startup = g_cfg.startup;
        for (auto& pr : g_profiles) if (pr.id > 0) ids.push_back(pr.id);
    }
    return replaceAndReload([&] {
        const std::wstring p = cfgPath();
        if (fileExists(p)) copyFile(p, p + L".bak");       // one undo step
        for (int id : ids) removeFile(profPath(id));
        // An almost empty file, not none: a missing config.ini would be restored from .bak,
        // and would count as a first run. Everything missing from it loads as its default.
        Ini fresh;
        fresh.setInt(L"scroll", L"startup", startup);
        if (!fresh.save(p)) { if (err) *err = L"Couldn't write the settings file."; return false; }
        return true;
    });
}

bool ImportSettings(const std::wstring& file, std::wstring* err) {
    Ini in;
    if (!in.load(file)) { if (err) *err = L"Couldn't read the backup file."; return false; }
    if (!in.hasSection(L"scroll") && !in.hasSection(L"buttons")) { if (err) *err = L"That file isn't a smooly settings backup."; return false; }
    return replaceAndReload([&] {
        std::wstring dst = cfgPath();
        copyFile(dst, dst + L".bak");                     // one undo step
        // Written through Ini::save (temp file, then rename): a crash mid-import can't leave a
        // half-written config.ini, which would load as defaults and then overwrite the .bak.
        if (!in.save(dst)) { if (err) *err = L"Couldn't copy the backup file."; return false; }
        std::wstring base = stripExt(file);
        int np = in.getInt(L"profiles", L"count", 0);
        for (int i = 0; i < np; i++) {
            int id = in.getInt(L"profiles", K(L"id", i).c_str(), 0);
            // No sidecar in the backup: drop this machine's file with that id, or another
            // profile's settings would load under the imported name.
            if (id > 0 && !copyFile(base + L"-profile-" + std::to_wstring(id) + L".ini", profPath(id))) removeFile(profPath(id));
        }
        return true;
    });
}
