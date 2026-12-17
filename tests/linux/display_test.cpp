// Refresh rates for frame pacing: hyprctl's JSON, the pick by pointer position, RandR mode
// timing, and (printed, not checked) what each display backend reports on this machine.
#include "display.h"
#include "pacing.h"
#include "check.h"
#include <cmath>
#include <cstdio>

using namespace smooly::lnx;

static bool near(double a, double b, double eps = 1e-6) { return std::fabs(a - b) < eps; }

// Two monitors the way hyprctl -j monitors prints them (trimmed), plus a rotated, scaled
// third and a disabled fourth. Nested objects carry their own "name" and "id".
static const char* kMonitors = R"([{
    "id": 0,
    "name": "DP-1",
    "description": "Some \"Monitor\" 27",
    "width": 1920,
    "height": 1080,
    "refreshRate": 59.94006,
    "x": 1920,
    "y": 0,
    "activeWorkspace": { "id": 2, "name": "2" },
    "specialWorkspace": { "id": 0, "name": "" },
    "reserved": [0, 0, 0, 0],
    "scale": 1,
    "transform": 0,
    "focused": false,
    "solitaryBlockedBy": ["WINDOWED","CANDIDATE"],
    "disabled": false,
    "availableModes": ["1920x1080@60.00Hz","1920x1080@59.94Hz"],
    "hardwareDetails": { "backend": "drm", "hdr": false }
},{
    "id": 1,
    "name": "HDMI-A-1",
    "width": 1920,
    "height": 1080,
    "refreshRate": 74.97300,
    "x": 0,
    "y": 0,
    "activeWorkspace": { "id": 12, "name": "12" },
    "scale": 1,
    "transform": 0,
    "focused": true,
    "disabled": false
},{
    "name": "eDP-1",
    "width": 2880,
    "height": 1800,
    "refreshRate": 143.98100,
    "x": 3840,
    "y": 0,
    "scale": 1.5,
    "transform": 1,
    "focused": false
},{
    "name": "HDMI-A-2",
    "width": 1280,
    "height": 720,
    "refreshRate": 30.0,
    "x": 9000,
    "y": 0,
    "focused": false,
    "disabled": true
}])";

int main() {
    // hyprctl's monitors: exact fractional rates, each monitor's own keys only.
    auto m = hypr::parseMonitors(kMonitors);
    CHECK_EQ(m.size(), 3u);
    if (m.size() == 3) {
        CHECK(m[0].name == "DP-1" && near(m[0].hz, 59.94006) && !m[0].focused);
        CHECK(near(m[0].x, 1920) && near(m[0].w, 1920) && near(m[0].h, 1080));
        CHECK(m[1].name == "HDMI-A-1" && near(m[1].hz, 74.973) && m[1].focused);
        CHECK(m[2].name == "eDP-1" && near(m[2].hz, 143.981));
        CHECK(near(m[2].w, 1200) && near(m[2].h, 1920));        // 1800 / 1.5 wide, 2880 / 1.5 tall: turned 90 degrees
        CHECK(near(m[0].scale, 1) && near(m[2].scale, 1.5));
    }
    CHECK(hypr::parseMonitors("").empty());
    CHECK(hypr::parseMonitors("[]").empty());
    CHECK(hypr::parseMonitors("[{\"name\": \"X\", \"refreshRate\": ").empty());   // cut short: nothing half-read
    double cx = 0, cy = 0;
    CHECK(hypr::parseCursorPos("{\n    \"x\": 3839,\n    \"y\": 588\n}", &cx, &cy) && near(cx, 3839) && near(cy, 588));
    CHECK(!hypr::parseCursorPos("{\"x\": 1}", &cx, &cy));

    // The rate under the pointer, else the focused monitor's, else the fastest.
    CHECK(near(pickHz(m, true, 2500, 500), 59.94006));          // on DP-1
    CHECK(near(pickHz(m, true, 10, 10), 74.973));               // on HDMI-A-1
    CHECK(near(pickHz(m, true, 4000, 1500), 143.981));          // on the rotated panel (1200 x 1920)
    CHECK(near(pickHz(m, true, 4000, 1950), 74.973));           // below it: nowhere, the focused one
    CHECK(near(pickHz(m, false, 0, 0), 74.973));                // unknown pointer: the focused one
    for (auto& x : m) x.focused = false;
    CHECK(near(pickHz(m, false, 0, 0), 143.981));               // nothing focused: the fastest
    CHECK(pickHz({}, true, 0, 0) == 0.0);
    CHECK(ratesDiffer(m));
    std::vector<Monitor> same(2); same[0].hz = 60.0; same[1].hz = 60.0;
    CHECK(!ratesDiffer(same));

    // RandR / DRM mode timing.
    CHECK(near(modeHz(148500000, 2200, 1125, 0), 60.0));
    CHECK(near(modeHz(148351648, 2200, 1125, 0), 59.94, 1e-4));
    CHECK(near(modeHz(74250000, 2200, 1125, 16), 60.0));        // 1080i: a field per pass
    CHECK(near(modeHz(25175000 / 2, 800, 525, 32), 14.98, 0.01));   // double scan halves it
    CHECK(modeHz(0, 2200, 1125, 0) == 0.0 && modeHz(148500000, 0, 1125, 0) == 0.0);

    // The pacing range: exact inside 30..500, 120 when there is no rate.
    CHECK(near(smooly::frameHz(74.973, kDefaultRefreshHz, kMinRefreshHz, kMaxRefreshHz), 74.973));
    CHECK(near(smooly::frameHz(0.0, kDefaultRefreshHz, kMinRefreshHz, kMaxRefreshHz), 120.0));
    CHECK(near(smooly::frameHz(24.0, kDefaultRefreshHz, kMinRefreshHz, kMaxRefreshHz), 30.0));
    CHECK(near(smooly::frameHz(540.0, kDefaultRefreshHz, kMinRefreshHz, kMaxRefreshHz), 500.0));

    // What this machine's displays say (printed only: CI has none).
    for (int k = 0; k < 3; k++) {
        auto d = k == 0 ? Display::createHyprland() : k == 1 ? Display::createWayland() : Display::createX11();
        if (!d) continue;
        std::vector<Monitor> mons;
        const bool ok = d->monitors(&mons);
        double px = 0, py = 0;
        const bool ptr = d->pointer(&px, &py);
        std::printf("%s: %s", d->name(), ok ? "" : "no monitors");
        for (auto& x : mons) std::printf("%s %.5f Hz at %.0f,%.0f %.0fx%.0f%s;", x.name.c_str(), x.hz, x.x, x.y, x.w, x.h, x.focused ? " (focused)" : "");
        if (ptr) std::printf(" pointer %.0f,%.0f", px, py);
        std::printf(" -> %.5f Hz\n", pickHz(mons, ptr, px, py));
        for (auto& x : mons) CHECK(x.hz > 1.0 && x.hz < 1000.0);
    }
    return finish("linux_display");
}
