// The shake-to-locate cursor theme (src/engine/linux/shakecursor.cpp): XCursor reading and
// writing, theme lookup with Inherits=, the sizes it holds, and what a size change costs
// with it compared with a full theme (what Hyprland reloads on every setcursor).
#include "shakecursor.h"
#include "check.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

using namespace smooly::lnx::shakecursor;

static void put(const std::string& path, const std::string& data) { std::ofstream(path, std::ios::binary) << data; }
static double nowMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// A square arrow-ish image at `n` px, premultiplied BGRA.
static Image arrow(int n) {
    Image im; im.w = im.h = im.nominal = n; im.hotX = n / 8; im.hotY = n / 16;
    im.px.assign((size_t)n * n * 4, 0);
    for (int y = 0; y < n; y++)
        for (int x = 0; x <= y / 2 && x < n; x++) {
            uint8_t* p = &im.px[((size_t)y * n + x) * 4];
            p[0] = p[1] = p[2] = p[3] = 255;
        }
    return im;
}

// libXcursor, loaded at run time when present: the loader wlroots' and Hyprland's own
// readers mirror (open each file, read its table, read the images nearest the size).
struct XcursorImages { int nimage; void** images; char* name; };
using LoadFn = XcursorImages* (*)(const char*, int);
using FreeFn = void (*)(XcursorImages*);

// One setcursor's worth of loading: every file in a theme's cursors/ at `size`.
static double loadTheme(const std::string& cursors, int size, LoadFn load, FreeFn destroy, int* files) {
    const double t0 = nowMs();
    *files = 0;
    if (DIR* d = opendir(cursors.c_str())) {
        while (dirent* e = readdir(d)) {
            if (e->d_name[0] == '.') continue;
            std::string p = cursors + "/" + e->d_name;
            if (load) { if (XcursorImages* im = load(p.c_str(), size)) { destroy(im); ++*files; } }
            else { Image im; if (readLargest(p, &im)) ++*files; }
        }
        closedir(d);
    }
    return nowMs() - t0;
}

int main() {
    char tmpl[] = "/tmp/smooly-shake-test-XXXXXX";
    const std::string root = mkdtemp(tmpl);

    // ---- XCursor round trip: the largest size, its first frame, hotspot kept
    {
        Image a = arrow(32), b = arrow(64), b2 = arrow(64);
        b2.px[0] = 7;                                     // a second frame of the same size
        put(root + "/x", encode({ a, b, b2 }));
        Image r;
        CHECK(readLargest(root + "/x", &r));
        CHECK(r.nominal == 64 && r.w == 64 && r.h == 64 && r.hotX == 8 && r.hotY == 4);
        CHECK(r.px == b.px);
        put(root + "/bad", "Xcur garbage");
        CHECK(!readLargest(root + "/bad", &r));
        CHECK(!readLargest(root + "/missing", &r));
    }

    // ---- sizes: every couple of pixels from the base to base x factor, per monitor scale
    {
        auto s = sizesFor(24, 2.4, { 1 });
        CHECK(s.front() == 24 && s.back() == 58);
        bool dense = true;
        for (size_t i = 1; i < s.size(); i++) if (s[i] - s[i - 1] > 2) dense = false;
        CHECK(dense);
        auto s2 = sizesFor(24, 2.4, { 1, 2 });
        CHECK(s2.back() == 116 && s2.size() > s.size());
        CHECK(snap(s, 41) == 40 || snap(s, 41) == 42);
        CHECK(snap(s, 1000) == 58);
        CHECK(sizesFor(24, 0.5, { 1 }).size() == 1);      // a factor under 1 never shrinks
    }

    // ---- setcursor pacing: what the zoom sends, and when
    {
        // Smooth: at most 60 a second, steps of 2 px or more, the exact size once settled.
        ShakeSteps st; st.reset(ShakeSteps::Smooth, 24, {});
        int sends = 0, px = 0;
        double t = 0;
        for (int i = 0; i < 1000; i++, t += 1.0) {          // a 1 kHz request stream over 1 s
            const int want = 24 + (i * 40) / 1000;           // 24 -> 63 px, 1 px every 25 ms
            if (int p = st.step(want, t, false)) {
                CHECK(sends == 0 || std::abs(p - px) >= 2);
                px = p; sends++;
            }
        }
        std::printf("smooth: %d setcursor calls for a 1 s zoom asked 1000 times\n", sends);
        CHECK(sends <= 61 && sends >= 15);
        CHECK(st.step(64, t, true) == 64);                   // settled: exact, though only 1 px off
        CHECK(st.step(64, t + 100, true) == 0);              // nothing new: nothing sent
        CHECK(st.step(70, t + 5, false) == 0);               // inside the 60 Hz cap
        CHECK(st.periodMs(240) > 16.0 && st.periodMs(240) < 17.0);   // never faster than 60 Hz
        CHECK(st.periodMs(30) > 33.0);                       // nor faster than the display

        // Smooth with XCursor sizes: only sizes the theme holds go out.
        st.reset(ShakeSteps::Smooth, 24, { 24, 30, 36, 42 });
        CHECK(st.step(31, 0, false) == 30);
        CHECK(st.step(32, 20, false) == 0);                  // snaps to 30 again: nothing new
        CHECK(st.step(40, 40, false) == 42);

        // FullTheme: base / 8 steps, one every 45 ms at most, exact when settled.
        st.reset(ShakeSteps::FullTheme, 24, {});
        sends = 0;
        double lastT = -1e9;
        for (int i = 0; i < 1000; i++) {
            const int want = 24 + (i * 40) / 1000;
            if (int p = st.step(want, (double)i, false)) {
                CHECK(p % 3 == 0);                           // 24 / 8 = 3 px quantum
                CHECK(i - lastT >= ShakeSteps::kFullThemeStepMs);
                lastT = i; sends++;
            }
        }
        std::printf("full theme: %d setcursor calls for the same zoom\n", sends);
        CHECK(sends <= 23 && sends >= 5);
        CHECK(st.step(64, 2000, true) == 64);
    }

    // ---- lookup: cursors/default, then Inherits=
    {
        const std::string icons = root + "/icons";
        mkdir(icons.c_str(), 0755);
        mkdir((icons + "/Base").c_str(), 0755);
        mkdir((icons + "/Base/cursors").c_str(), 0755);
        put(icons + "/Base/cursors/left_ptr", encode({ arrow(48) }));
        mkdir((icons + "/Child").c_str(), 0755);
        put(icons + "/Child/index.theme", "[Icon Theme]\nName=Child\nInherits=\"Base\"\n");
        setenv("XCURSOR_PATH", icons.c_str(), 1);
        CHECK(findArrow("Base") == icons + "/Base/cursors/left_ptr");
        CHECK(findArrow("Child") == icons + "/Base/cursors/left_ptr");
        CHECK(findArrow("Nope").empty());
        CHECK(findArrow("../etc").empty());
        unsetenv("XCURSOR_PATH");
    }

    // ---- build: from a real theme when one is installed, else a synthetic arrow
    std::string src = "/usr/share/icons/Adwaita/cursors/default";
    if (access(src.c_str(), R_OK) != 0) { src = root + "/src"; put(src, encode({ arrow(24), arrow(96) })); }
    const auto sizes = sizesFor(24, 2.4, { 1, 2 });
    const std::string icons = root + "/out";
    double t0 = nowMs();
    CHECK(build(icons, "smooly-shake", src, sizes));
    const double firstMs = nowMs() - t0;
    t0 = nowMs();
    CHECK(build(icons, "smooly-shake", src, sizes));    // unchanged: kept
    const double againMs = nowMs() - t0;
    struct stat st{};
    CHECK(stat((icons + "/smooly-shake/cursors/default").c_str(), &st) == 0);
    CHECK(access((icons + "/smooly-shake/cursors/left_ptr").c_str(), R_OK) == 0);
    CHECK(access((icons + "/smooly-shake/cursors/top_left_arrow").c_str(), R_OK) == 0);
    CHECK(access((icons + "/smooly-shake/index.theme").c_str(), R_OK) == 0);
    CHECK(access((icons + "/smooly-shake/manifest.hl").c_str(), R_OK) == 0);
    CHECK(access((icons + "/smooly-shake/hyprcursors/left_ptr.hlc").c_str(), R_OK) == 0);
    std::printf("shake theme: %zu sizes (%d-%d px), %.0f KB, built in %.1f ms, kept in %.2f ms\n",
                sizes.size(), sizes.front(), sizes.back(), st.st_size / 1024.0, firstMs, againMs);
    CHECK(againMs < firstMs);

    // ---- PNG & .hlc encoding: valid PNG header/chunks and valid ZIP container
    {
        Image im = arrow(32);
        std::string png = encodePng(im);
        CHECK(png.size() > 64 && png.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0);
        CHECK(png.find("IHDR") != std::string::npos && png.find("IDAT") != std::string::npos && png.find("IEND") != std::string::npos);
        std::string hlc = encodeHlc(im);
        CHECK(hlc.size() > png.size() && hlc.compare(0, 4, "PK\x03\x04") == 0);
        CHECK(hlc.find("meta.hl") != std::string::npos && hlc.find("arrow.png") != std::string::npos);
        CHECK(hlc.find("resize_algorithm = bilinear") != std::string::npos);
        CHECK(hlc.find("nominal_size = 1.000000") != std::string::npos);
        // Non-1:1 nominal-to-bitmap ratio (e.g. 72x72 bitmap with nominal=96) preserves apparent scale.
        Image scaled = arrow(72); scaled.nominal = 96;
        std::string hlcNom = encodeHlc(scaled);
        CHECK(hlcNom.find("nominal_size = 1.333333") != std::string::npos);
    }

    // ---- hyprcursor theme lookup & buildHypr: uses the native .hlc, never steals Inherits= XCursor
    {
        const std::string hicons = root + "/hicons";
        mkdir(hicons.c_str(), 0755);
        mkdir((hicons + "/Adwaita").c_str(), 0755);
        mkdir((hicons + "/Adwaita/cursors").c_str(), 0755);
        put(hicons + "/Adwaita/cursors/default", encode({ arrow(48) }));
        mkdir((hicons + "/MyHypr").c_str(), 0755);
        mkdir((hicons + "/MyHypr/hc").c_str(), 0755);
        put(hicons + "/MyHypr/manifest.hl", "name = MyHypr\ncursors_directory = hc\n");
        put(hicons + "/MyHypr/index.theme", "[Icon Theme]\nName=MyHypr\nInherits=Adwaita\n");
        const std::string fakeHlc = encodeHlc(arrow(48));
        put(hicons + "/MyHypr/hc/left_ptr.hlc", fakeHlc);
        setenv("XCURSOR_PATH", hicons.c_str(), 1);
        CHECK(findHyprArrow("MyHypr") == hicons + "/MyHypr/hc/left_ptr.hlc");
        CHECK(findArrow("MyHypr").empty());                    // must NOT follow Inherits=Adwaita
        CHECK(buildHypr(icons, "smooly-shake", findHyprArrow("MyHypr")));
        CHECK(access((icons + "/smooly-shake/manifest.hl").c_str(), R_OK) == 0);
        CHECK(access((icons + "/smooly-shake/hyprcursors/left_ptr.hlc").c_str(), R_OK) == 0);
        CHECK(access((icons + "/smooly-shake/cursors/default").c_str(), R_OK) != 0);   // stale XCursor removed
        CHECK(buildHypr(icons, "smooly-shake", findHyprArrow("MyHypr")));              // kept on repeat
        // TOML-only hyprcursor theme (`manifest.toml`) is also recognized and blocks Inherits= fallback.
        mkdir((hicons + "/TomlHypr").c_str(), 0755);
        mkdir((hicons + "/TomlHypr/toml_hc").c_str(), 0755);
        put(hicons + "/TomlHypr/manifest.toml", "[General]\nname = \"TomlHypr\"\ncursors_directory = \"toml_hc\"\n");
        put(hicons + "/TomlHypr/index.theme", "[Icon Theme]\nName=TomlHypr\nInherits=Adwaita\n");
        put(hicons + "/TomlHypr/toml_hc/default.hlc", fakeHlc);
        CHECK(findHyprArrow("TomlHypr") == hicons + "/TomlHypr/toml_hc/default.hlc");
        CHECK(findArrow("TomlHypr").empty());
        // Manifest write failure (e.g. manifest.hl.tmp is an obstructing dir) must fail both builders;
        // removing manifest.hl must invalidate cache hits.
        const std::string obsIcons = root + "/obs";
        mkdir(obsIcons.c_str(), 0755);
        mkdir((obsIcons + "/smooly-shake").c_str(), 0755);
        put(obsIcons + "/smooly-shake/.smooly-stamp", "smooly-shake 1\n");
        mkdir((obsIcons + "/smooly-shake/manifest.hl.tmp").c_str(), 0755);
        CHECK(!build(obsIcons, "smooly-shake", src, sizes));
        CHECK(!buildHypr(obsIcons, "smooly-shake", findHyprArrow("MyHypr")));
        rmdir((obsIcons + "/smooly-shake/manifest.hl.tmp").c_str());
        CHECK(buildHypr(obsIcons, "smooly-shake", findHyprArrow("MyHypr")));
        unlink((obsIcons + "/smooly-shake/manifest.hl").c_str());
        CHECK(buildHypr(obsIcons, "smooly-shake", findHyprArrow("MyHypr")));           // rebuilt missing manifest.hl
        CHECK(access((obsIcons + "/smooly-shake/manifest.hl").c_str(), R_OK) == 0);
        // Ownership guard: never destructively overwrite an existing non-shake theme directory.
        const std::string foreignIcons = root + "/foreign";
        mkdir(foreignIcons.c_str(), 0755);
        mkdir((foreignIcons + "/smooly-shake").c_str(), 0755);
        put(foreignIcons + "/smooly-shake/.smooly-stamp", "smooly-cursors 1\n");
        put(foreignIcons + "/smooly-shake/index.theme", "[Icon Theme]\nName=smooly shake\n");
        CHECK(!build(foreignIcons, "smooly-shake", src, sizes));
        CHECK(!buildHypr(foreignIcons, "smooly-shake", findHyprArrow("MyHypr")));
        CHECK(access((foreignIcons + "/smooly-shake/index.theme").c_str(), R_OK) == 0);
        unsetenv("XCURSOR_PATH");
        // Rebuild XCursor shake theme into `icons` so the load benchmark below still measures it.
        CHECK(build(icons, "smooly-shake", src, sizes));
    }

    // ---- desktop cursor detection: env, GTK settings, KDE kcminputrc, ~/.icons/default, fallback
    {
        const char* oldHome = std::getenv("HOME");
        const char* oldCfg = std::getenv("XDG_CONFIG_HOME");
        const char* oldData = std::getenv("XDG_DATA_HOME");
        const char* oldHT = std::getenv("HYPRCURSOR_THEME");
        const char* oldHS = std::getenv("HYPRCURSOR_SIZE");
        const char* oldXT = std::getenv("XCURSOR_THEME");
        const char* oldXS = std::getenv("XCURSOR_SIZE");
        auto save = [](const char* v) { return v ? std::string(v) : std::string(); };
        std::string sHome = save(oldHome), sCfg = save(oldCfg), sData = save(oldData);
        std::string sHT = save(oldHT), sHS = save(oldHS), sXT = save(oldXT), sXS = save(oldXS);

        const std::string fakeHome = root + "/home";
        mkdir(fakeHome.c_str(), 0755);
        mkdir((fakeHome + "/.config").c_str(), 0755);
        mkdir((fakeHome + "/.config/gtk-3.0").c_str(), 0755);
        mkdir((fakeHome + "/.icons").c_str(), 0755);
        mkdir((fakeHome + "/.icons/default").c_str(), 0755);
        setenv("HOME", fakeHome.c_str(), 1);
        setenv("XDG_CONFIG_HOME", (fakeHome + "/.config").c_str(), 1);
        setenv("XDG_DATA_HOME", (fakeHome + "/.local/share").c_str(), 1);
        unsetenv("HYPRCURSOR_THEME"); unsetenv("HYPRCURSOR_SIZE");
        unsetenv("XCURSOR_THEME"); unsetenv("XCURSOR_SIZE");

        // Nothing configured -> default, explicitTheme == false
        auto ci = detectDesktopCursor();
        CHECK(ci.theme == "default" && ci.size == 24 && !ci.explicitTheme);

        // ~/.icons/default/index.theme
        put(fakeHome + "/.icons/default/index.theme", "[Icon Theme]\nInherits=Bibata-Modern-Classic\n");
        ci = detectDesktopCursor();
        CHECK(ci.theme == "Bibata-Modern-Classic" && ci.explicitTheme);

        // kcminputrc beats ~/.icons/default
        put(fakeHome + "/.config/kcminputrc", "[Mouse]\ncursorTheme=breeze_cursors\ncursorSize=32\n");
        ci = detectDesktopCursor();
        CHECK(ci.theme == "breeze_cursors" && ci.size == 32 && ci.explicitTheme);

        // gtk-3.0/settings.ini beats kcminputrc
        put(fakeHome + "/.config/gtk-3.0/settings.ini", "[Settings]\ngtk-cursor-theme-name=Catppuccin\ngtk-cursor-theme-size=28\n");
        ci = detectDesktopCursor();
        CHECK(ci.theme == "Catppuccin" && ci.size == 28 && ci.explicitTheme);

        // Env vars beat config files; smooly-shake is ignored
        setenv("XCURSOR_THEME", "smooly-shake", 1);
        ci = detectDesktopCursor();
        CHECK(ci.theme == "Catppuccin");
        setenv("XCURSOR_THEME", "EnvXCursor", 1);
        setenv("XCURSOR_SIZE", "36", 1);
        ci = detectDesktopCursor();
        CHECK(ci.theme == "EnvXCursor" && ci.size == 36 && ci.explicitTheme);
        setenv("HYPRCURSOR_THEME", "EnvHypr", 1);
        ci = detectDesktopCursor();
        CHECK(ci.theme == "EnvHypr" && ci.explicitTheme);

        auto restore = [](const char* k, const char* orig, const std::string& val) {
            if (orig) setenv(k, val.c_str(), 1); else unsetenv(k);
        };
        // ~/.icons/smooly-shake: linked once, then left alone on every later build (a
        // relink per shake made a window with the theme missing from ~/.icons).
        {
            const std::string arrowFile = root + "/arrow";
            put(arrowFile, encode({ arrow(48) }));
            const std::string link = fakeHome + "/.icons/smooly-shake";
            CHECK(build(userIconsDir(), "smooly-shake", arrowFile, { 24, 32 }));
            struct stat a{}, b{};
            CHECK(lstat(link.c_str(), &a) == 0 && S_ISLNK(a.st_mode));
            char buf[4096];
            const ssize_t n = readlink(link.c_str(), buf, sizeof buf - 1);
            CHECK(n > 0 && std::string(buf, (size_t)n) == userIconsDir() + "/smooly-shake");
            CHECK(build(userIconsDir(), "smooly-shake", arrowFile, { 24, 40 }));
            CHECK(lstat(link.c_str(), &b) == 0 && b.st_ino == a.st_ino);
            // A stale link is fixed; a real directory of the user's is never touched.
            unlink(link.c_str());
            CHECK(symlink("/nowhere", link.c_str()) == 0);
            CHECK(build(userIconsDir(), "smooly-shake", arrowFile, { 24 }));
            const ssize_t n2 = readlink(link.c_str(), buf, sizeof buf - 1);
            CHECK(n2 > 0 && std::string(buf, (size_t)n2) == userIconsDir() + "/smooly-shake");
            unlink(link.c_str());
            mkdir(link.c_str(), 0755);
            CHECK(build(userIconsDir(), "smooly-shake", arrowFile, { 24 }));
            CHECK(lstat(link.c_str(), &b) == 0 && S_ISDIR(b.st_mode));
        }

        restore("HOME", oldHome, sHome); restore("XDG_CONFIG_HOME", oldCfg, sCfg); restore("XDG_DATA_HOME", oldData, sData);
        restore("HYPRCURSOR_THEME", oldHT, sHT); restore("HYPRCURSOR_SIZE", oldHS, sHS);
        restore("XCURSOR_THEME", oldXT, sXT); restore("XCURSOR_SIZE", oldXS, sXS);
    }

    // ---- what one size change loads: the shake theme vs a full theme
    void* lib = dlopen("libXcursor.so.1", RTLD_NOW);
    LoadFn load = lib ? (LoadFn)dlsym(lib, "XcursorFilenameLoadImages") : nullptr;
    FreeFn destroy = lib ? (FreeFn)dlsym(lib, "XcursorImagesDestroy") : nullptr;
    if (!destroy) load = nullptr;
    const char* full = "/usr/share/icons/Adwaita/cursors";
    if (access(full, R_OK) == 0) {
        double shakeMs = 0, fullMs = 0; int nf = 0, ns = 0;
        const int runs = 20;
        for (int i = 0; i < runs; i++) {
            const int px = sizes[(size_t)i % sizes.size()];
            fullMs += loadTheme(full, px, load, destroy, &nf);
            shakeMs += loadTheme(icons + "/smooly-shake/cursors", px, load, destroy, &ns);
        }
        std::printf("one size change (%s): full theme %d files %.2f ms, shake theme %d files %.3f ms\n",
                    load ? "libXcursor" : "own reader", nf, fullMs / runs, ns, shakeMs / runs);
        CHECK(shakeMs < fullMs);
    } else {
        std::printf("no full theme installed to compare against\n");
    }

    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    return finish("shakecursor");
}
