// The shake-to-locate cursor theme (src/engine/linux/shakecursor.cpp): XCursor reading and
// writing, theme lookup with Inherits=, the sizes it holds, and what a size change costs
// with it compared with a full theme (what Hyprland reloads on every setcursor).
#include "shakecursor.h"
#include "check.h"

#include <chrono>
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
    CHECK(access((icons + "/smooly-shake/index.theme").c_str(), R_OK) == 0);
    std::printf("shake theme: %zu sizes (%d-%d px), %.0f KB, built in %.1f ms, kept in %.2f ms\n",
                sizes.size(), sizes.front(), sizes.back(), st.st_size / 1024.0, firstMs, againMs);
    CHECK(againMs < firstMs);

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
