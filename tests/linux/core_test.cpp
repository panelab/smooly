// The Linux engine's input logic with a fake clock and a recording Host: wheel emission,
// the button state machine, shake detection, app rules and the config migration.
#include "core.h"
#include "rules.h"
#include "migrate.h"
#include "ini.h"
#include "rt.h"
#include "check.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <unistd.h>
#include <vector>

using namespace smooly::lnx;

static double g_t = 0;                      // the test clock, for the event log
struct FakeHost : Host {
    long hi = 0, hiH = 0, lo = 0, loH = 0, writes = 0, relX = 0, relY = 0;
    struct Ev { double t; char kind; int v; };   // 'w' zoom/scroll wheel (hi-res), 'c' our Ctrl
    std::vector<Ev> log;
    std::vector<input_event> keys;        // EV_KEY on the pointer
    std::vector<Cmd> cmds;
    int modState = 0, shakes = 0, captures = 0, lastCapture = 0, modsCalls = 0;
    void pointer(const input_event* ev, int n) override {
        writes++;
        CHECK(n > 0 && ev[n - 1].type == EV_SYN);          // every batch is a whole frame
        for (int i = 0; i < n; i++) {
            const input_event& e = ev[i];
            if (e.type == EV_REL && e.code == REL_WHEEL_HI_RES) hi += e.value;
            if (e.type == EV_REL && e.code == REL_WHEEL) lo += e.value;
            if (e.type == EV_REL && e.code == REL_HWHEEL_HI_RES) hiH += e.value;
            if (e.type == EV_REL && e.code == REL_HWHEEL) loH += e.value;
            if (e.type == EV_KEY) keys.push_back(e);
            if (e.type == EV_REL && e.code == REL_X) relX += e.value;
            if (e.type == EV_REL && e.code == REL_Y) relY += e.value;
            if (e.type == EV_REL && e.code == REL_WHEEL_HI_RES) log.push_back({ g_t, 'w', e.value });
        }
    }
    void keyboard(const input_event* ev, int n) override {
        for (int i = 0; i < n; i++)
            if (ev[i].type == EV_KEY && ev[i].code == KEY_LEFTCTRL) log.push_back({ g_t, 'c', ev[i].value });
    }
    void run(Cmd&& c) override { cmds.push_back(std::move(c)); }
    int  mods() override { modsCalls++; return modState; }
    void shake(double) override { shakes++; }
    void captured(int code) override { captures++; lastCapture = code; }
    void notify(const std::wstring&) override {}
    int acts(int a) const { int n = 0; for (auto& c : cmds) if (c.kind == Cmd::Act && c.a == a) n++; return n; }
};

static Config baseCfg() {
    Config c;
    c.smoothness = 3; c.speedPx = 150; c.accelAmt = 0; c.glide = 100;
    c.shake = 0; c.stopRev = 1;
    return c;
}
static Report wheel(int units) { Report r; r.wheel = units; return r; }
static Report hwheel(int units) { Report r; r.hwheel = units; return r; }
static Report button(int code, int v) { Report r; r.btn[0] = { (uint16_t)code, v }; r.nbtn = 1; return r; }
static Report motion(int dx, int dy) { Report r; r.dx = dx; r.dy = dy; return r; }

// Run frames at 120 Hz from t0 to t1 on a fake clock.
static double frames(Core& core, double t0, double t1) {
    const double f = 1000.0 / 120.0;
    double t = t0;
    for (; t < t1; t += f) core.tick(t, f);
    return t;
}

static void testWheelEmission() {
    // N detents, spaced, accel off: exactly N * speedPx hi-res units and N*speedPx/120 legacy detents.
    for (int smooth = 1; smooth <= 5; smooth++) {
        for (int N : { 1, 3, 7, 20 }) {
            FakeHost h; Core core(h);
            Config c = baseCfg(); c.smoothness = smooth;
            core.setSettings(c, {});
            double t = 0;
            for (int i = 0; i < N; i++) { core.onReport(wheel(-120), t); t = frames(core, t, t + 90); }   // 90 ms apart: mid-glide
            t = frames(core, t, t + 3000);
            CHECK_EQ(h.hi, -150L * N);
            CHECK_EQ(h.lo, -(150L * N) / 120);
            CHECK(!core.busy());
            CHECK(std::isinf(core.tick(t, 8.3)));            // nothing in flight: the frame thread parks
        }
    }
    {   // A hi-res wheel: one detent as 8 events of 15 units is still exactly one step.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), {});
        double t = 0;
        for (int k = 0; k < 8; k++) { core.onReport(wheel(15), t); t = frames(core, t, t + 4); }
        frames(core, t, t + 3000);
        CHECK_EQ(h.hi, 150L);
        CHECK_EQ(h.lo, 1L);
    }
    {   // Smoothing spreads a detent over many frames, it doesn't send it at once.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), {});
        core.onReport(wheel(120), 0);
        CHECK_EQ(h.hi, 0L);                                  // nothing yet: the frame thread pays it out
        CHECK_EQ(core.tick(0, 8.33), 0.0);                   // ...at frame rate while busy
        CHECK(h.hi > 0 && h.hi < 150);
        long writes0 = h.writes;
        frames(core, 8.33, 3000);
        CHECK(h.writes - writes0 > 10);
        CHECK_EQ(h.hi, 150L);
    }
    {   // Reverse flips it; reverseH only the tilt wheel; horizontal speed multiplies.
        FakeHost h; Core core(h);
        Config c = baseCfg(); c.reverse = 1; c.hspeed = 0;   // 1.0x horizontal
        core.setSettings(c, {});
        core.onReport(wheel(120), 0); double t = frames(core, 0, 2000);
        CHECK_EQ(h.hi, -150L);
        core.onReport(hwheel(120), t); frames(core, t, t + 2000);
        CHECK_EQ(h.hiH, 150L);
    }
    {   // Smoothing off: passed straight through (in the same report), reverse still applied.
        FakeHost h; Core core(h);
        Config c = baseCfg(); c.smoothness = 0; c.reverse = 1;
        core.setSettings(c, {});
        bool wake = core.onReport(wheel(120), 0);
        CHECK(!wake);
        CHECK_EQ(h.hi, -120L);
        CHECK_EQ(h.lo, -1L);
    }
    {   // Ctrl + wheel on "Native": unsmoothed, so one detent is one zoom step.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), {});
        h.modState = 1;
        core.onReport(wheel(120), 0);
        CHECK_EQ(h.hi, 120L);
        CHECK_EQ(h.lo, 1L);
        CHECK(!core.busy());
    }
    {   // Ctrl on Turbo: smoothed, turbo/10 times further.
        FakeHost h; Core core(h);
        Config c = baseCfg(); c.modCtrl = 1; c.turbo = 30;
        core.setSettings(c, {});
        h.modState = 1;
        core.onReport(wheel(120), 0); frames(core, 0, 3000);
        CHECK_EQ(h.hi, 450L);
    }
    {   // Acceleration: a fast burst goes further than the same detents spread out.
        FakeHost h; Core core(h);
        Config c = baseCfg(); c.accelAmt = 16;
        core.setSettings(c, {});
        double t = 0;
        for (int i = 0; i < 6; i++) { core.onReport(wheel(120), t); t = frames(core, t, t + 40); }
        frames(core, t, t + 3000);
        CHECK(h.hi > 6 * 150);
    }
    {   // A detent against a running glide stops it (stopRev) instead of reversing.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), {});
        core.onReport(wheel(120), 0); double t = frames(core, 0, 30);
        long before = h.hi;
        core.onReport(wheel(-120), t); frames(core, t, t + 2000);
        CHECK(h.hi >= before && h.hi < 150);
    }
    {   // "Scroll in whole notches" apps get multiples of 120 only, and the total still adds up.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), {});
        core.setExcl(4);
        core.onReport(wheel(120), 0); core.onReport(wheel(120), 1);
        frames(core, 1, 3000);
        CHECK_EQ(h.hi % 120, 0L);
        CHECK_EQ(h.hi, 360L);     // 300 owed: the last half notch rounds up, as on Windows
    }
    {   // "Ignore scrolling" app: raw detents pass through.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), {});
        core.setExcl(1);
        core.onReport(wheel(120), 0);
        CHECK_EQ(h.hi, 120L);
        CHECK(!core.busy());
    }
    {   // Master switch off: everything passes, nothing smoothed.
        FakeHost h; Core core(h);
        Config c = baseCfg(); c.enabled = 0;
        core.setSettings(c, {});
        core.onReport(wheel(240), 0);
        CHECK_EQ(h.hi, 240L);
        CHECK_EQ(h.lo, 2L);
    }
}

static std::vector<BtnMap> backMap(int click, int dbl, int hold) {
    BtnMap m; m.button = 4;
    m.act[T_CLICK] = click; m.act[T_DBL] = dbl; m.act[T_HOLD] = hold;
    return { m };
}

// Moving away mid-glide stops it, so the rest doesn't scroll whatever is under the pointer
// now; a hand resting on the mouse (a few counts of drift) doesn't.
static void testGlideLeave() {
    for (int far : { 0, 1 }) {
        FakeHost h; Core core(h);
        Config c = baseCfg(); c.smoothness = 5;
        core.setSettings(c, {});
        for (int i = 0; i < 6; i++) core.onReport(wheel(-120), i * 20.0);   // a quick spin: a long glide
        double t = frames(core, 100, 160);
        const long before = h.hi;
        for (int i = 0; i < 20; i++) core.onReport(motion(far ? 12 : 1, 0), t + i);   // 240 counts, or 20
        frames(core, t + 20, t + 4000);
        if (far) CHECK(h.hi - before > -150);                  // stopped: well under a notch more
        else     CHECK_EQ(h.hi, -150L * 6);                    // drift: the whole glide lands
        CHECK(!core.busy());
    }
}

static std::vector<BtnMap> dragMap(int drag) { BtnMap m; m.button = 4; m.drag = drag; return { m }; }

// Run frames with the event log's clock following along.
static double framesT(Core& core, double t0, double t1) {
    const double f = 1000.0 / 120.0;
    double t = t0;
    for (; t < t1; t += f) { g_t = t; core.tick(t, f); }
    return t;
}

// "Stop scrolling" ends a running glide at once: no wheel output after the click lands.
static void testStopScroll() {
    BtnMap m; m.button = 4; m.act[T_CLICK] = ACT_STOPSCROLL;
    FakeHost h; Core core(h); core.setSettings(baseCfg(), { m });
    double t = 0;
    for (int i = 0; i < 6; i++) { g_t = t; core.onReport(wheel(120), t); t = framesT(core, t, t + 12); }   // a fast spin
    t = framesT(core, t, t + 30);
    size_t during = h.log.size();
    CHECK(during > 0);                                       // it is gliding
    CHECK(core.busy());
    g_t = t; core.onReport(button(BTN_SIDE, 1), t);
    t = framesT(core, t, t + 20);
    g_t = t; core.onReport(button(BTN_SIDE, 0), t);
    double stopAt = t;
    t = framesT(core, t, t + 600);
    long after = 0;
    for (auto& e : h.log) if (e.kind == 'w' && e.t > stopAt + 1000.0 / 120.0 + 1e-9) after += std::abs(e.v);
    CHECK_EQ(after, 0L);                                     // nothing after the frame it landed in
    CHECK(!core.busy());
}

// "Precision": a slow, lone notch scrolls at the Precise strength; quick notches don't.
static void testSlowPrecise() {
    auto run = [](int slow, double gapMs) {
        Config c = baseCfg(); c.slowPrecise = slow; c.precise = 30; c.accelAmt = 0;
        FakeHost h; Core core(h); core.setSettings(c, {});
        double t = 1000;
        for (int i = 0; i < 3; i++) { g_t = t; core.onReport(wheel(120), t); t = framesT(core, t, t + gapMs); }
        framesT(core, t, t + 1500);
        long total = 0; for (auto& e : h.log) if (e.kind == 'w') total += e.v;
        return total;
    };
    const long slowOff = run(0, 400), slowOn = run(1, 400), fastOn = run(1, 40), fastOff = run(0, 40);
    CHECK(slowOn > 0 && slowOn * 2 < slowOff);                  // slow turns: well under half the distance
    CHECK(fastOn * 10 > fastOff * 6);                           // quick notches: only the first is precise
}

// Wheel timing reads the report's event time: two reports read in one read() call are
// their real interval apart, not 0 ms (which acceleration took as a very fast spin).
// A mouse with its own device profile: the report that switches mice already runs on that
// profile's settings, from the ready copy, once; with an app rule in charge nothing changes.
static void testDevProfile() {
    FakeHost h; Core core(h);
    core.setSettings(baseCfg(), {});
    auto ready = [](bool decides, Core& c) {
        std::vector<Core::DevProfile> v(1);
        v[0].prof = 2; v[0].valid = true; v[0].cfg = baseCfg(); v[0].cfg.speedPx = 400;
        c.swapDevProfiles(v, decides);
    };
    ready(true, core);
    CHECK(core.useDevProfile(2));
    CHECK(core.cfg().speedPx == 400);
    CHECK(!core.useDevProfile(2));            // used up until the next snapshot
    CHECK(!core.useDevProfile(5));            // nothing ready for that one
    FakeHost h2; Core c2(h2);
    c2.setSettings(baseCfg(), {});
    ready(false, c2);
    CHECK(!c2.useDevProfile(2));
    CHECK(c2.cfg().speedPx == 150);
}

static void testWheelEventTime() {
    auto run = [](bool sameRead) {
        Config c = baseCfg(); c.accelAmt = 10;
        FakeHost h; Core core(h); core.setSettings(c, {});
        double t = 1000;
        for (int i = 0; i < 6; i++) {
            Report a = wheel(120), b = wheel(120);
            a.evMs = t; b.evMs = t + 12;
            core.onReport(a, sameRead ? t + 12 : t);
            core.onReport(b, t + 12);
            t = frames(core, t + 12, t + 24);
        }
        frames(core, t, t + 3000);
        return h.hi;
    };
    CHECK_EQ(run(true), run(false));
}

// Zoom is Ctrl + wheel over two virtual devices: Ctrl must be down a moment before the
// first wheel event and stay down until after the last, or the app scrolls instead.
static void testZoomCtrl() {
    for (int lock : { 0, 1 })
    for (int da : { 9, 17 }) {                             // Zoom up/down, Zoom left/right
        Config c = baseCfg(); c.lockPointer = lock;
        FakeHost h; Core core(h); core.setSettings(c, dragMap(da));
        double t = 0;
        g_t = t; core.onReport(button(BTN_SIDE, 1), t);
        for (int i = 0; i < 40; i++) {                     // 200 counts toward "zoom in"
            t += 4; g_t = t;
            core.onReport(da == 9 ? motion(0, -5) : motion(5, 0), t);
            t = framesT(core, t, t + 4);
        }
        g_t = t; core.onReport(button(BTN_SIDE, 0), t);
        t = framesT(core, t, t + 1000);
        double down = -1, up = -1, firstW = -1, lastW = -1; long total = 0; int presses = 0;
        for (auto& e : h.log) {
            if (e.kind == 'c' && e.v == 1) { presses++; if (down < 0) down = e.t; }
            if (e.kind == 'c' && e.v == 0) up = e.t;
            if (e.kind == 'w') { if (firstW < 0) firstW = e.t; lastW = e.t; total += e.v; }
        }
        CHECK(down >= 0 && firstW >= down + 8.0 - 1e-9);    // Ctrl first, a moment ahead
        CHECK(up >= lastW + 120.0 - 1e-9);                  // ...and held past the last step
        CHECK(total > 0 && total % 120 == 0);              // whole zoom-in notches
        CHECK_EQ(presses, 1);                              // one Ctrl for the whole drag
        if (lock) CHECK(std::abs(h.relY + h.relX) <= 10);   // locked: held still (past the drag dead zone)
        else      CHECK(std::abs(h.relY + h.relX) >= 190);  // default: the pointer travels with the hand
        CHECK(!core.busy());
    }
    {   // Button + Scroll = zoom: the same, on the wheel
        BtnMap m; m.button = 4; m.scroll = 2;
        FakeHost h; Core core(h); core.setSettings(baseCfg(), { m });
        g_t = 0; core.onReport(button(BTN_SIDE, 1), 0);
        g_t = 5; core.onReport(wheel(120), 5);
        framesT(core, 5, 400);
        g_t = 400; core.onReport(button(BTN_SIDE, 0), 400);
        framesT(core, 400, 800);
        CHECK(!h.log.empty() && h.log.front().kind == 'c' && h.log.back().kind == 'c' && h.log.back().v == 0);
        long w = 0; for (auto& e : h.log) if (e.kind == 'w') w += e.v;
        CHECK_EQ(w, 120L);
    }
}

// Scroll & Navigate: up / down scrolls (pointer still), a sideways swipe goes back once.
static void testScrollNavigate() {
    {
        FakeHost h; Core core(h); core.setSettings(baseCfg(), dragMap(18));
        double t = 0;
        core.onReport(button(BTN_SIDE, 1), t);
        for (int i = 0; i < 30; i++) { t += 8; core.onReport(motion(1, 6), t); t = frames(core, t, t + 8); }
        core.onReport(button(BTN_SIDE, 0), t);
        frames(core, t, t + 3000);
        CHECK(h.hi != 0);                                  // it scrolled
        CHECK_EQ(h.acts(4) + h.acts(5), 0);                // and didn't navigate
        CHECK_EQ(h.relX + h.relY, 0L);                     // pointer held
    }
    for (int dir : { 1, -1 }) {
        FakeHost h; Core core(h); core.setSettings(baseCfg(), dragMap(18));
        double t = 0;
        core.onReport(button(BTN_SIDE, 1), t);
        for (int i = 0; i < 60; i++) { t += 8; core.onReport(motion(dir * 6, i % 3 == 0 ? 1 : 0), t); t = frames(core, t, t + 8); }
        core.onReport(button(BTN_SIDE, 0), t);
        frames(core, t, t + 2000);
        CHECK_EQ(h.acts(dir > 0 ? 4 : 5), 1);              // right = back, left = forward, once
        CHECK_EQ(h.acts(dir > 0 ? 5 : 4), 0);
        CHECK_EQ(h.hi + h.hiH, 0L);                        // a swipe never scrolls
    }
}

// Linux has no trail overlay: Gesture / Shapes let the pointer keep moving.
static void testGesturePointerMoves() {
    for (int da : { 7, 14 }) {
        FakeHost h; Core core(h); core.setSettings(baseCfg(), dragMap(da));
        core.onReport(button(BTN_SIDE, 1), 0);
        long sent = 0;
        for (int i = 0; i < 20; i++) { Report r = motion(5, 0); core.onReport(r, 1 + i); sent += 5; }
        CHECK_EQ(h.relX, sent);
        core.onReport(button(BTN_SIDE, 0), 30);
    }
}

static void testGestureCombinations() {
    for (int drag : {1, 2, 3, 4, 5, 7, 8, 9, 10, 14, 15, 17, 18}) {
        FakeHost h; Core core(h);
        BtnMap m; m.button = 4; m.drag = drag; m.act[T_CLICK] = 2; m.act[T_HOLD] = 3;
        core.setSettings(baseCfg(), {m});
        for (int t : {0, 500}) {
            core.onReport(button(BTN_SIDE, 1), t);
            for (int i = 1; i <= 40; ++i) core.onReport(motion(i % 2 ? 1 : -1, 0), t + i);
            if (t) core.tick(t + 250, 8);
            core.onReport(button(BTN_SIDE, 0), t + (t ? 260 : 50));
        }
        CHECK_EQ(h.acts(2), 1);
        CHECK_EQ(h.acts(3), 1);
    }
    {
        FakeHost h; Core core(h);
        core.setCapture(true);
        core.onReport(button(BTN_SIDE, 1), 0);
        for (int i = 1; i <= 40; ++i) core.onReport(motion(i % 2 ? 1 : -1, 0), i);
        CHECK_EQ(h.captures, 1);
        core.onReport(motion(14, 0), 45);
        core.onReport(motion(20, 0), 46);
        CHECK_EQ(h.captures, 2);
        CHECK_EQ(h.lastCapture, 4 | kCapDrag);
    }
    {
        FakeHost h; Core core(h);
        BtnMap m; m.button = 4; m.drag = 7; m.scroll = 10;
        m.act[T_CLICK] = 2; m.act[T_GR] = 3; m.act[T_SUP] = 18; m.act[T_SDN] = 19;
        BtnMap other = m; other.button = 5; other.act[T_SUP] = ACT_SHORTCUT; other.key[T_SUP] = 321;
        core.setSettings(baseCfg(), {m, other});
        core.onReport(button(BTN_SIDE, 1), 0);
        for (int i = 1; i <= 8; ++i) core.onReport(wheel(15), i);
        core.onReport(motion(50, 0), 9);
        core.onReport(wheel(-120), 10);
        core.onReport(button(BTN_SIDE, 0), 11);
        core.onReport(button(BTN_EXTRA, 1), 12);
        core.onReport(wheel(120), 13);
        core.onReport(button(BTN_EXTRA, 0), 14);
        frames(core, 15, 150);
        CHECK_EQ(h.cmds.size(), 3u);
        if (h.cmds.size() == 3) {
            CHECK_EQ(h.cmds[0].a, 18); CHECK_EQ(h.cmds[1].a, 19);
            CHECK_EQ(h.cmds[2].a, ACT_SHORTCUT); CHECK_EQ(h.cmds[2].b, 321);
        }
    }
    const int slots[] = {T_GR, T_GDR, T_GD, T_GDL, T_GL, T_GUL, T_GU, T_GUR};
    const int dx[] = {1,1,0,-1,-1,-1,0,1}, dy[] = {0,1,1,1,0,-1,-1,-1};
    for (int d = 0; d < 8; ++d) {
        FakeHost h; Core core(h);
        BtnMap m; m.button = 4; m.drag = 7; m.act[T_CLICK] = 2; m.act[T_HOLD] = 3;
        for (int i = 0; i < 8; ++i) m.act[slots[i]] = 20 + i;
        core.setSettings(baseCfg(), {m});
        core.onReport(button(BTN_SIDE, 1), 0);
        core.onReport(motion(8, 0), 5);
        core.onReport(button(BTN_SIDE, 0), 10);
        CHECK_EQ(h.acts(2), 1);
        core.onReport(button(BTN_SIDE, 1), 100);
        for (int j = 1; j <= 40; ++j) core.onReport(motion(dx[d], dy[d]), 100 + j);
        core.tick(400, 8);
        core.onReport(button(BTN_SIDE, 0), 410);
        CHECK_EQ(h.acts(20 + d), 1);
        CHECK_EQ(h.cmds.size(), 2u);
    }
}

static void testButtons() {
    {   // Click with a double mapped: deferred until the double-click window closes.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), backMap(2, 3, 25));
        core.onReport(button(BTN_SIDE, 1), 0);
        CHECK_EQ(core.pressedButton(), 4);
        CHECK(h.keys.empty());                               // swallowed
        CHECK(std::fabs(core.tick(0, 0) - 220.0) < 1e-6);    // the frame thread sleeps until the hold delay
        core.onReport(button(BTN_SIDE, 0), 50);
        CHECK(h.keys.empty());
        CHECK_EQ(h.acts(2), 0);
        double w = core.tick(50, 0);
        CHECK(std::fabs(w - 260.0) < 1e-6);                  // until the double-click window closes
        core.tick(309, 0);
        CHECK_EQ(h.acts(2), 0);
        core.tick(310, 0);
        CHECK_EQ(h.acts(2), 1);
        CHECK_EQ(h.acts(3), 0);
        CHECK(std::isinf(core.tick(311, 0)));
    }
    {   // Double click: fires at the second release (the top of the cycle), no single click.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), backMap(2, 3, 25));
        core.onReport(button(BTN_SIDE, 1), 0);   core.onReport(button(BTN_SIDE, 0), 50);
        core.tick(60, 0);
        core.onReport(button(BTN_SIDE, 1), 100); core.onReport(button(BTN_SIDE, 0), 150);
        CHECK_EQ(h.acts(3), 1);
        core.tick(1000, 0);
        CHECK_EQ(h.acts(2), 0);
    }
    {   // Hold: fires once the hold delay passes, nothing on release.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), backMap(2, 3, 25));
        core.onReport(button(BTN_SIDE, 1), 0);
        core.tick(219, 0);
        CHECK_EQ(h.acts(25), 0);
        core.tick(220, 0);
        CHECK_EQ(h.acts(25), 1);
        core.onReport(button(BTN_SIDE, 0), 400);
        core.tick(1000, 0);
        CHECK_EQ(h.acts(2), 0); CHECK_EQ(h.acts(3), 0); CHECK_EQ(h.acts(25), 1);
    }
    {   // Hold delay setting and per-button override.
        FakeHost h; Core core(h);
        Config c = baseCfg(); c.holdDelay = 3;               // 500 ms
        core.setSettings(c, backMap(2, 0, 25));
        core.onReport(button(BTN_SIDE, 1), 0);
        core.tick(400, 0); CHECK_EQ(h.acts(25), 0);
        core.tick(500, 0); CHECK_EQ(h.acts(25), 1);
    }
    {   // Click only: acts on the press, no waiting.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), backMap(2, 0, 0));
        core.onReport(button(BTN_SIDE, 1), 0);
        CHECK_EQ(h.acts(2), 1);
        core.onReport(button(BTN_SIDE, 0), 30);
        CHECK_EQ(h.acts(2), 1);
        CHECK(h.keys.empty());
    }
    {   // Default click with a hold mapped: a short press gives the native click back.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), backMap(0, 0, 25));
        core.onReport(button(BTN_SIDE, 1), 0);
        core.onReport(button(BTN_SIDE, 0), 80);
        CHECK_EQ(h.acts(4), 1);                              // Back
    }
    for (int a : { ACT_MUTE, ACT_PLAYPAUSE, ACT_MICMUTE }) {
        // A plain click acts immediately. A repeat report and release add nothing.
        FakeHost clickHost; Core clicks(clickHost);
        clicks.setSettings(baseCfg(), backMap(a, 0, 0));
        clicks.onReport(button(BTN_SIDE, 1), 0);
        CHECK_EQ(clickHost.acts(a), 1);
        clicks.onReport(button(BTN_SIDE, 2), 60);
        clicks.onReport(button(BTN_SIDE, 0), 80);
        CHECK_EQ(clickHost.acts(a), 1);
        clicks.onReport(button(BTN_SIDE, 1), 150);
        clicks.onReport(button(BTN_SIDE, 0), 200);
        CHECK_EQ(clickHost.acts(a), 2);

        FakeHost h; Core core(h);
        auto maps = backMap(0, 0, a); maps[0].rep = 1;
        core.setSettings(baseCfg(), maps);
        core.onReport(button(BTN_SIDE, 1), 0);
        for (int t = 220; t < 1000; t += kHoldRepeatMs) core.tick(t, 0);
        core.onReport(button(BTN_SIDE, 0), 1000);
        CHECK_EQ(h.acts(a), 1);

        BtnMap tilt; tilt.button = 7; tilt.act[T_CLICK] = a;
        BtnMap flick; flick.button = 4; flick.drag = 7; flick.act[T_GR] = a;
        core.setSettings(baseCfg(), { tilt, flick });
        for (int t = 1100; t < 2200; t += 50) core.onReport(hwheel(120), t);
        CHECK_EQ(h.acts(a), 2);
        core.onReport(hwheel(120), 2500);
        CHECK_EQ(h.acts(a), 3);
        for (int t : { 3000, 4000 }) {
            core.onReport(button(BTN_SIDE, 1), t);
            core.onReport(motion(60, 0), t + 10);
            core.onReport(motion(60, 0), t + 210);
            core.onReport(button(BTN_SIDE, 0), t + 250);
        }
        CHECK_EQ(h.acts(a), 5);
    }
    {   // Hold repeat.
        FakeHost h; Core core(h);
        auto maps = backMap(0, 0, 47); maps[0].rep = 1;
        core.setSettings(baseCfg(), maps);
        core.onReport(button(BTN_SIDE, 1), 0);
        core.tick(220, 0);
        CHECK_EQ(h.acts(47), 1);
        core.tick(220 + kHoldRepeatMs * 3, 0);
        CHECK_EQ(h.acts(47), 2);
        core.tick(220 + kHoldRepeatMs * 4, 0);
        CHECK_EQ(h.acts(47), 3);
        core.onReport(button(BTN_SIDE, 0), 1000);
        core.tick(2000, 0);
        CHECK_EQ(h.acts(47), 3);
    }
    {   // A plain left / right click always passes; unmapped buttons too.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), backMap(2, 0, 0));
        core.onReport(button(BTN_LEFT, 1), 0); core.onReport(button(BTN_LEFT, 0), 10);
        core.onReport(button(BTN_RIGHT, 1), 20); core.onReport(button(BTN_RIGHT, 0), 30);
        core.onReport(button(BTN_MIDDLE, 1), 40); core.onReport(button(BTN_MIDDLE, 0), 50);
        CHECK_EQ((int)h.keys.size(), 6);
        CHECK(h.cmds.empty());
    }
    {   // Ctrl + Back variant beats plain Back; a chord with the left button held.
        FakeHost h; Core core(h);
        BtnMap plain; plain.button = 4; plain.act[T_CLICK] = 2;
        BtnMap ctrl;  ctrl.button = 4; ctrl.mods = 1; ctrl.act[T_CLICK] = 3;
        BtnMap chord; chord.button = 4; chord.with = 1; chord.act[T_CLICK] = 33;
        BtnMap ctrlLeft; ctrlLeft.button = 1; ctrlLeft.mods = 1; ctrlLeft.act[T_CLICK] = 36;
        core.setSettings(baseCfg(), { plain, ctrl, chord, ctrlLeft });
        h.modState = 1;
        core.onReport(button(BTN_SIDE, 1), 0); core.onReport(button(BTN_SIDE, 0), 10);
        CHECK_EQ(h.acts(3), 1); CHECK_EQ(h.acts(2), 0);
        core.onReport(button(BTN_LEFT, 1), 20);              // Ctrl + left: managed variant
        CHECK_EQ(h.acts(36), 1);
        core.onReport(button(BTN_LEFT, 0), 30);
        CHECK(h.keys.empty());
        h.modState = 0;
        core.onReport(button(BTN_LEFT, 1), 100);             // plain left: native, and held...
        CHECK_EQ((int)h.keys.size(), 1);
        core.onReport(button(BTN_SIDE, 1), 110);             // ...so Back is the chord variant
        CHECK_EQ(h.acts(33), 1);
        core.onReport(button(BTN_SIDE, 0), 120); core.onReport(button(BTN_LEFT, 0), 130);
        CHECK_EQ((int)h.keys.size(), 2);
    }
    {   // Capture mode: reported and swallowed.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), {});
        core.setCapture(true);
        h.modState = 2;
        core.onReport(button(BTN_EXTRA, 1), 0);
        CHECK_EQ(h.captures, 1);
        CHECK_EQ(h.lastCapture, 5 | (2 << 4));
        core.onReport(button(BTN_EXTRA, 0), 10);             // the release follows, flagged
        CHECK_EQ(h.captures, 2);
        CHECK_EQ(h.lastCapture, 5 | (2 << 4) | kCapUp);
        CHECK(h.keys.empty());
        core.onReport(button(BTN_MIDDLE, 1), 12);            // drag and wheel during a captured press
        core.onReport(wheel(120), 13); core.onReport(wheel(120), 14);
        CHECK_EQ(h.lastCapture, 3 | (2 << 4) | kCapScroll);
        int c0 = h.captures;
        core.onReport(motion(20, 0), 15);
        CHECK_EQ(h.lastCapture, 3 | (2 << 4) | kCapDrag);
        CHECK_EQ(h.captures, c0 + 1);                        // once per press
        core.onReport(motion(20, 0), 16);
        CHECK_EQ(h.captures, c0 + 1);
        core.onReport(button(BTN_MIDDLE, 0), 17);
        CHECK_EQ(h.lastCapture, 3 | (2 << 4) | kCapUp);
        core.onReport(hwheel(-120), 20);
        CHECK_EQ(h.lastCapture, 6);
    }
    {   // Capture mode, left and right: a plain click stays the app's (the field explains it),
        // a modifier or a chord makes it a combination to add, as on Windows and macOS.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), {});
        core.setCapture(true);
        h.modState = 0;
        core.onReport(button(BTN_LEFT, 1), 0); core.onReport(button(BTN_LEFT, 0), 5);
        CHECK_EQ(h.captures, 0);
        CHECK_EQ((int)h.keys.size(), 2);                     // passed through
        h.modState = 1;                                      // Ctrl
        core.onReport(button(BTN_LEFT, 1), 10);
        CHECK_EQ(h.captures, 1);
        CHECK_EQ(h.lastCapture, 1 | (1 << 4));
        core.onReport(button(BTN_LEFT, 0), 20);
        CHECK_EQ(h.lastCapture, 1 | (1 << 4) | kCapUp);
        CHECK_EQ((int)h.keys.size(), 2);                     // neither half reached the app
        h.modState = 0;
        core.onReport(button(BTN_LEFT, 1), 30);              // plain left held: native...
        core.onReport(button(BTN_RIGHT, 1), 40);             // ...so Right is the chord Left + Right
        CHECK_EQ(h.lastCapture, 2 | (1 << 8));
        core.onReport(button(BTN_RIGHT, 0), 50);
        CHECK_EQ(h.lastCapture, 2 | (1 << 8) | kCapUp);
        core.onReport(button(BTN_LEFT, 0), 60);
        CHECK_EQ((int)h.keys.size(), 4);                     // only the plain left press and release
    }
    {   // Debounce: a bounce within the window is dropped with its release.
        FakeHost h; Core core(h);
        Config c = baseCfg(); c.debounce = 1;                // 35 ms
        core.setSettings(c, {});
        core.onReport(button(BTN_MIDDLE, 1), 0); core.onReport(button(BTN_MIDDLE, 0), 50);
        core.onReport(button(BTN_MIDDLE, 1), 60); core.onReport(button(BTN_MIDDLE, 0), 70);   // chatter
        core.onReport(button(BTN_MIDDLE, 1), 200); core.onReport(button(BTN_MIDDLE, 0), 260);
        frames(core, 260, 400);
        CHECK_EQ((int)h.keys.size(), 4);
        CHECK(!core.busy());
    }
    {   // Debounce, bouncing as it is pressed (down, up, down, held): the app sees one press
        // held until the real release, never a click and a lost drag.
        FakeHost h; Core core(h);
        Config c = baseCfg(); c.debounce = 1;                // 35 ms
        core.setSettings(c, {});
        core.onReport(button(BTN_LEFT, 1), 0);
        CHECK_EQ((int)h.keys.size(), 1);                     // the press goes out at once
        core.onReport(button(BTN_LEFT, 0), 3);
        const double wait = core.tick(3, 8.3);
        CHECK(wait > 0.0 && wait <= 35.0);                   // the frame thread wakes for the held-back release
        core.onReport(button(BTN_LEFT, 1), 6);               // bounce
        frames(core, 6, 300);
        CHECK_EQ((int)h.keys.size(), 1);                     // still held for the app
        core.onReport(button(BTN_LEFT, 0), 300);
        core.tick(320, 8.3);
        CHECK_EQ((int)h.keys.size(), 1);                     // the release waits out the window...
        core.tick(336, 8.3);
        CHECK_EQ((int)h.keys.size(), 2);                     // ...then goes out
        CHECK(h.keys.back().code == BTN_LEFT && h.keys.back().value == 0);
        CHECK(std::isinf(core.tick(340, 8.3)));
        core.onReport(button(BTN_LEFT, 1), 400);             // a held-back release a report flushes first
        core.onReport(button(BTN_LEFT, 0), 450);
        core.onReport(button(BTN_LEFT, 1), 500);
        CHECK_EQ((int)h.keys.size(), 5);                     // down, up (at 500, due 485), down
        core.reset();                                        // nothing stays held back
        core.onReport(button(BTN_LEFT, 0), 510);
        core.reset();
        CHECK_EQ((int)h.keys.size(), 6);
    }
    {   // Click + Scroll = horizontal: swallows the click and scrolls sideways.
        FakeHost h; Core core(h);
        BtnMap m; m.button = 5; m.scroll = 1;
        Config c = baseCfg(); c.hspeed = 0;
        core.setSettings(c, { m });
        core.onReport(button(BTN_EXTRA, 1), 0);
        core.onReport(wheel(120), 10);
        core.onReport(button(BTN_EXTRA, 0), 20);
        frames(core, 20, 3000);
        CHECK_EQ(h.hiH, -150L);                              // wheel up = left
        CHECK_EQ(h.hi, 0L);
        CHECK(h.keys.empty() && h.cmds.empty());             // no click on release
    }
    {   // Click + Drag = Scroll (pan): the pointer freezes and the content moves; a fast
        // release coasts.
        FakeHost h; Core core(h);
        BtnMap m; m.button = 5; m.drag = 1;
        core.setSettings(baseCfg(), { m });
        core.onReport(button(BTN_EXTRA, 1), 0);
        double t = 0;
        long moved = 0;
        for (int i = 0; i < 20; i++) { t += 8; Report r = motion(0, 10); core.onReport(r, t); core.tick(t, 8); }
        moved = h.hi;
        CHECK(moved > 0);
        core.onReport(button(BTN_EXTRA, 0), t + 1);
        frames(core, t + 1, t + 3000);
        CHECK(h.hi > moved);                                 // inertia
        CHECK(h.keys.empty());
    }
    {   // Click + Drag = Gesture: a flick right fires T_GR mid-drag, no click after.
        FakeHost h; Core core(h);
        BtnMap m; m.button = 4; m.drag = 7; m.act[T_GR] = 23; m.act[T_CLICK] = 4;
        core.setSettings(baseCfg(), { m });
        core.onReport(button(BTN_SIDE, 1), 0);
        for (int i = 1; i <= 5; i++) core.onReport(motion(10, 1), i * 5.0);
        CHECK_EQ(h.acts(23), 1);
        core.onReport(button(BTN_SIDE, 0), 50);
        CHECK_EQ(h.acts(4), 0);
    }
    {   // Precision drag scales the motion, keeping the fraction.
        FakeHost h; Core core(h);
        BtnMap m; m.button = 4; m.drag = 6;
        core.setSettings(baseCfg(), { m });
        core.onReport(button(BTN_SIDE, 1), 0);
        for (int i = 0; i < 100; i++) core.onReport(motion(1, 0), i + 1.0);
        CHECK(h.relX >= 34 && h.relX <= 35);                 // 100 px of hand at 0.35
        core.onReport(button(BTN_SIDE, 0), 200);
        CHECK(h.keys.empty());
    }
}

// A hand moving the mouse: `strokes` strokes of `amp` counts back and forth, each taking
// `strokeMs`, reported at `hz`. Returns how many reports fired a shake.
static int wiggle(smooly::ShakeDetector& d, double amp, double strokeMs, int strokes, int sens,
                  double hz = 1000.0, bool vertical = false, double t0 = 0.0) {
    int fired = 0;
    const int per = std::max(1, (int)(strokeMs * hz / 1000.0));
    double t = t0, owed = 0.0;
    for (int s = 0; s < strokes; s++) {
        const double dir = s % 2 ? -1.0 : 1.0;
        for (int i = 0; i < per; i++) {
            owed += dir * amp / per;
            const int m = (int)owed; owed -= m;
            t += 1000.0 / hz;
            if (d.feed(vertical ? 0 : m, vertical ? m : 0, t, sens)) fired++;
        }
    }
    return fired;
}

static void testShake() {
    // A brisk shake at 1000 Hz: 2-3 px a report, which the old per-report threshold missed.
    { smooly::ShakeDetector d; CHECK(wiggle(d, 150, 80, 6, 1) >= 1); }
    { smooly::ShakeDetector d; CHECK(wiggle(d, 150, 80, 6, 1, 125.0) >= 1); }      // a 125 Hz mouse too
    { smooly::ShakeDetector d; CHECK(wiggle(d, 120, 80, 6, 1, 1000.0, true) >= 1); }   // up and down
    { smooly::ShakeDetector d; CHECK(wiggle(d, 50, 90, 4, 0) >= 1); }             // Gentle: a light one
    { smooly::ShakeDetector d; CHECK_EQ(wiggle(d, 50, 90, 4, 2), 0); }            // Hard wants more
    // Not shakes: a slow back-and-forth, a single flick, small jitter, one long sweep.
    { smooly::ShakeDetector d; CHECK_EQ(wiggle(d, 300, 600, 8, 1), 0); }
    { smooly::ShakeDetector d; CHECK_EQ(wiggle(d, 200, 80, 2, 1), 0); }
    { smooly::ShakeDetector d; CHECK_EQ(wiggle(d, 6, 10, 40, 0), 0); }
    { smooly::ShakeDetector d; CHECK_EQ(wiggle(d, 2000, 400, 1, 0), 0); }
    // A shake straight out of a slow move counts from its first stroke: sweep right for
    // half a second, then 3 reversals at Normal (the sweep's tail is the first stroke).
    { smooly::ShakeDetector d; wiggle(d, 300, 500, 1, 1); CHECK(wiggle(d, 150, 80, 4, 1, 1000.0, false, 500.0) >= 1); }
    // Brisk strokes too far apart are not one shake.
    { smooly::ShakeDetector d; int n = 0; for (int i = 0; i < 4; i++) n += wiggle(d, 150, 80, 2, 1, 1000.0, false, i * 900.0); CHECK_EQ(n, 0); }

    FakeHost h; Core core(h);
    Config c = baseCfg(); c.shake = 1; c.shakeSens = 1;
    core.setSettings(c, {});
    double t = 0;
    for (int s = 0; s < 6; s++)
        for (int i = 0; i < 40; i++) { t += 2.0; core.onReport(motion(s % 2 ? -4 : 4, 0), t); }   // 500 Hz, 160 counts a stroke
    CHECK(h.shakes >= 1);
    FakeHost h2; Core off(h2);
    off.setSettings(baseCfg(), {});
    t = 0;
    for (int s = 0; s < 6; s++)
        for (int i = 0; i < 40; i++) { t += 2.0; off.onReport(motion(s % 2 ? -4 : 4, 0), t); }
    CHECK_EQ(h2.shakes, 0);
}

static void testRules() {
    Config c;
    c.exclude = { L"steam_app_*", L"class:firefox", L"title:*Figma*", L"device:Logitech*", L"gimp" };
    c.exclMode = { 0, 1, 2, kExclUseProfile, kExclWholeNotch };
    c.exclProf = { 0, 0, 0, 7, 0 };
    CHECK_EQ(ruleIndexFor(c, L"steam_app_123", L""), 0);
    CHECK_EQ(exclFlagsFor(c, 0, true), 3);
    CHECK_EQ(ruleIndexFor(c, L"Firefox", L"x"), 1);
    CHECK_EQ(exclFlagsFor(c, 1, true), 1);
    CHECK_EQ(ruleIndexFor(c, L"chromium", L"Figma - Design"), 2);
    CHECK_EQ(exclFlagsFor(c, 2, true), 2);
    CHECK_EQ(ruleIndexFor(c, L"Logitech MX", L""), -1);     // device rules never match a window
    CHECK_EQ(exclFlagsFor(c, ruleIndexFor(c, L"gimp", L""), true), 4);
    CHECK_EQ(exclFlagsFor(c, -1, true), 0);
    c.onlyListed = 1;
    CHECK_EQ(exclFlagsFor(c, -1, true), 3);
    CHECK_EQ(exclFlagsFor(c, -1, false), 0);                 // unknown front app: nothing applies
}

static void testMigration() {
    char dir[] = "/tmp/smooly-migrate-XXXXXX";
    if (!mkdtemp(dir)) { CHECK(false); return; }
    std::wstring ini = fromUtf8(std::string(dir) + "/config.ini");
    const char* toml =
        "enabled = true\n[scroll]\nsmoothness = \"very-high\"  # comment\nspeed = \"high\"\naccel = \"off\"\n"
        "natural = true\nhorizontal = false\nshift_horizontal = false\nhorizontal_speed = \"fast\"\n"
        "ctrl = \"turbo\"\nalt = \"precise\"\n[shake]\nenabled = false\n[exclude]\nclasses = [\n  \"gamescope\",\n  \"steam_app_*\",\n]\n"
        "[[button]]\non = \"back\"\nclick = \"copy\"\n";
    CHECK(smooly::migrateLegacyToml(toml, ini));
    Ini f; CHECK(f.load(ini));
    CHECK_EQ(f.getInt(L"scroll", L"smoothness", -1), 4);
    CHECK_EQ(f.getInt(L"scroll", L"speedPx", -1), 240);
    CHECK_EQ(f.getInt(L"scroll", L"accelAmt", -1), 0);
    CHECK_EQ(f.getInt(L"scroll", L"reverse", -1), 1);
    CHECK_EQ(f.getInt(L"scroll", L"tilt", -1), 1);
    CHECK_EQ(f.getInt(L"scroll", L"shiftHoriz", -1), 0);
    CHECK_EQ(f.getInt(L"scroll", L"hspeed", -1), 2);
    CHECK_EQ(f.getInt(L"scroll", L"modCtrl", -1), 1);
    CHECK_EQ(f.getInt(L"scroll", L"modAlt", -1), 2);
    CHECK_EQ(f.getInt(L"scroll", L"shake", -1), 0);
    CHECK_EQ(f.getInt(L"scroll", L"enabled", -1), 1);
    CHECK_EQ(f.getInt(L"exclude", L"count", -1), 2);
    CHECK(f.getStr(L"exclude", L"e1") == L"steam_app_*");
    std::remove((std::string(dir) + "/config.ini").c_str());
    rmdir(dir);
}

// Hot-path cost of one report through the core (motion only, and a wheel notch).
static void benchHotPath() {
    FakeHost h; Core core(h); core.setSettings(baseCfg(), backMap(2, 3, 25));
    const int N = 2000000;
    auto t0 = std::chrono::steady_clock::now();
    Report r = motion(3, -2);
    for (int i = 0; i < N; i++) core.onReport(r, i * 1.0);
    auto t1 = std::chrono::steady_clock::now();
    double ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / N;
    std::printf("hot path: %.1f ns per motion report (core only, no syscalls)\n", ns);
    t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < N; i++) { core.onReport(wheel(i % 2 ? 120 : -120), i * 300.0); core.tick(i * 300.0 + 8, 8); }
    t1 = std::chrono::steady_clock::now();
    std::printf("hot path: %.1f ns per wheel report + one frame\n", std::chrono::duration<double, std::nano>(t1 - t0).count() / N);
}

// #27: Drag scrolling must preserve release momentum across 1..8 kHz and stay stopped after a 40 ms pause.
static void testDragInertiaPollingRates() {
    for (int da : { 1, 2, 18 }) {                             // Scroll, Grab, Scroll & Navigate
        double remFast[4] = {}, remMed[4] = {};
        const int rates[4] = { 1, 2, 4, 8 };
        for (int ri = 0; ri < 4; ri++) {
            const int n = rates[ri];
            const double dt = 1.0 / n;
            {
                FakeHost h; Core core(h); core.setSettings(baseCfg(), dragMap(da));
                core.onReport(button(BTN_SIDE, 1), 0);
                double nextTick = 8.0;
                for (int i = 1; i <= 40 * n; i++) {
                    double t = i * dt;
                    core.onReport(motion(0, 8 / n), t);
                    if (t >= nextTick - 1e-9) { core.tick(t, 8); nextTick += 8.0; }
                }
                core.onReport(button(BTN_SIDE, 0), 40.1);
                remFast[ri] = core.axV.rem;
            }
            {
                FakeHost h; Core core(h);
                Config c = baseCfg(); c.speedPx = 45;         // lower pu so 8 counts/ms stays below 4,000 cap
                core.setSettings(c, dragMap(da));
                core.onReport(button(BTN_SIDE, 1), 0);
                double nextTick = 8.0;
                for (int i = 1; i <= 40 * n; i++) {
                    double t = i * dt;
                    core.onReport(motion(0, 8 / n), t);
                    if (t >= nextTick - 1e-9) { core.tick(t, 8); nextTick += 8.0; }
                }
                core.onReport(button(BTN_SIDE, 0), 40.1);
                remMed[ri] = core.axV.rem;
            }
        }
        for (int ri = 0; ri < 4; ri++) CHECK(remFast[ri] > 3500.0);
        for (int ri = 1; ri < 4; ri++) CHECK(std::fabs(remMed[ri] - remMed[0]) < 150.0);
        CHECK(remMed[0] > 1000.0 && remMed[0] < 3500.0);

        // Stopping the hand for >= 40 ms before release must not plan inertia.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), dragMap(da));
        core.onReport(button(BTN_SIDE, 1), 0);
        for (int i = 1; i <= 40; i++) { core.onReport(motion(0, 8), (double)i); if (i % 8 == 0) core.tick((double)i, 8); }
        frames(core, 41.0, 90.0);
        double beforeRel = core.axV.rem;
        core.onReport(button(BTN_SIDE, 0), 90.0);
        CHECK_EQ(core.axV.rem, beforeRel);
    }

    // Delayed evdev timestamps must not prematurely trigger Hold or expire pending clicks
    // when tick() runs on processing time, while drag release coast still checks evMs.
    {
        FakeHost h; Core core(h); core.setSettings(baseCfg(), backMap(2, 3, 25));
        Report down = button(BTN_SIDE, 1); down.evMs = 1000.0;
        Report up   = button(BTN_SIDE, 0); up.evMs   = 1010.0;
        core.onReport(down, 1250.0);
        core.tick(1250.0, 8.0);                               // must NOT fire Hold (25)
        CHECK_EQ((int)h.cmds.size(), 0);
        core.onReport(up, 1250.0);
        core.tick(1250.0, 8.0);                               // pending Click must NOT expire immediately
        CHECK_EQ((int)h.cmds.size(), 0);
        Report down2 = button(BTN_SIDE, 1); down2.evMs = 1050.0;
        Report up2   = button(BTN_SIDE, 0); up2.evMs   = 1060.0;
        core.onReport(down2, 1260.0);
        core.onReport(up2, 1260.0);
        CHECK_EQ(h.acts(2), 0);
        CHECK_EQ(h.acts(25), 0);
        CHECK_EQ(h.acts(3), 1);                               // Double Click only, not Click + Double Click
    }
}

// #28: Custom pointer acceleration must be rate-independent across 1..8 kHz, bursts, idle gaps, and low speeds.
static void testCurvePollingRates() {
    auto curveCfg = [] {
        Config c = baseCfg();
        c.curve = 1; c.curveSens = 10; c.curveAccel = 8; c.curveCap = 30; c.curveOffset = 2;
        return c;
    };
    long totals[4] = {}, steady[4] = {};
    const int rates[4] = { 1, 2, 4, 8 };
    for (int ri = 0; ri < 4; ri++) {
        const int n = rates[ri];
        FakeHost h; Core core(h); core.setSettings(curveCfg(), {});
        const int dx = 8 / n;
        const double dt = 1.0 / n;
        for (int i = 0; i < 100 * n; i++) {
            const double t = i * dt;
            long before = h.relX;
            core.onReport(motion(dx, 0), t);
            if (t >= 20.0) steady[ri] += h.relX - before;
        }
        totals[ri] = h.relX;
    }
    for (int ri = 1; ri < 4; ri++) {
        CHECK(std::abs(totals[ri] - totals[0]) <= 15);
        CHECK(std::abs(steady[ri] - steady[0]) <= 5);
    }
    CHECK(totals[3] > 1100);                                  // 8 kHz accelerates just like 1 kHz

    {   // Burst delivery (4 reports at identical timestamp every 1 ms) matches steady 1 kHz speed.
        FakeHost h; Core core(h); core.setSettings(curveCfg(), {});
        for (int ms = 0; ms < 100; ms++)
            for (int b = 0; b < 4; b++) core.onReport(motion(2, 0), (double)ms);
        CHECK(std::abs(h.relX - totals[0]) <= 25);
    }
    {   // First sample after > 80 ms idle gap must not inherit stale high velocity.
        FakeHost h; Core core(h); core.setSettings(curveCfg(), {});
        for (int i = 0; i < 30; i++) core.onReport(motion(16, 0), (double)i);
        h.relX = 0;
        core.onReport(motion(4, 0), 200.0);                   // > 80 ms idle gap: base sens = 1.0
        CHECK_EQ(h.relX, 4L);
    }
    {   // Fractional movement preserved at low speeds (both < 80 ms and > 80 ms intervals).
        for (double gap : { 10.0, 100.0 }) {
            FakeHost h; Core core(h);
            Config c = curveCfg(); c.curveSens = 5;           // 0.5x sensitivity
            core.setSettings(c, {});
            for (int i = 0; i < 20; i++) core.onReport(motion(1, 0), i * gap);
            CHECK_EQ(h.relX, 10L);
        }
    }
}

// #29: Smooth zoom must not leak synthetic Ctrl into later plain pans or autoscroll.
static void testSmoothZoomScope() {
    for (int percent : { 50, 100, 200 }) {
        FakeHost h; Core core(h);
        Config c = baseCfg(); c.modAlt = 5; c.zoomSpeed = percent;
        core.setSettings(c, {});
        h.modState = 4;
        g_t = 0; core.onReport(wheel(120), 0);
        framesT(core, 0, 1500);
        CHECK_EQ(h.hi, 150L * percent / 100);
    }
    auto runAfterZoom = [](bool cancelZoom, int followDrag) {
        FakeHost h; Core core(h);
        Config c = baseCfg(); c.modAlt = 5;                   // Alt + wheel = Smooth zoom
        core.setSettings(c, dragMap(followDrag));
        h.modState = 4;
        g_t = 0; core.onReport(wheel(120), 0);
        if (cancelZoom) {
            framesT(core, 0, 25);
            core.stopGlide();
            framesT(core, 25, 1000);
        } else {
            framesT(core, 0, 1000);
            double down = -1, up = -1, firstW = -1, lastW = -1;
            for (const auto& e : h.log) {
                if (e.kind == 'c' && e.v == 1 && down < 0) down = e.t;
                if (e.kind == 'c' && e.v == 0) up = e.t;
                if (e.kind == 'w') { if (firstW < 0) firstW = e.t; lastW = e.t; }
            }
            CHECK(down >= 0 && firstW >= down + 8.0 - 1e-9);
            CHECK(up >= lastW + 120.0 - 1e-9);
        }
        h.modState = 0;
        h.log.clear();
        g_t = 1100; core.onReport(button(BTN_SIDE, 1), 1100);
        g_t = 1110; core.onReport(motion(0, 20), 1110);
        framesT(core, 1110, 1500);
        g_t = 1510; core.onReport(button(BTN_SIDE, 0), 1510);
        framesT(core, 1510, 1800);
        int ctrls = 0; long w = 0;
        for (const auto& e : h.log) { if (e.kind == 'c') ctrls++; if (e.kind == 'w') w += std::abs(e.v); }
        CHECK(w > 0);
        CHECK_EQ(ctrls, 0);
    };
    for (bool cancel : { false, true })
        for (int da : { 1, 8 })                               // plain pan, autoscroll
            runAfterZoom(cancel, da);

    // Releasing Alt while a smooth zoom tail is waiting for Ctrl lead must cancel the tail.
    {
        FakeHost h; Core core(h);
        Config c = baseCfg(); c.modAlt = 5; c.smoothness = 1; c.glide = 50;
        core.setSettings(c, {});
        h.modState = 4;                                       // Alt held
        core.onReport(wheel(120), 0);
        // Step past the whole glide in one big tick so axV.rem reaches 0 while Ctrl lead defers accV_.
        core.tick(0, 500.0);
        CHECK_EQ(h.hi, 0);
        h.modState = 0;                                       // release Alt before Ctrl lead completes
        frames(core, 8.0, 200.0);
        CHECK_EQ(h.hi, 0);                                    // deferred tail discarded, not emitted unzoomed
    }
}

// #30: Released drag inertia must stop on app change and scrolling exclusions, on both axes.
static void testDragInertiaExclusion() {
    auto fling = [](int action, bool horiz) {
        FakeHost h; Core core(h);
        core.setSettings(baseCfg(), dragMap(1));
        core.onReport(button(BTN_SIDE, 1), 0);
        for (int i = 1; i <= 40; i++) {
            core.onReport(horiz ? motion(8, 0) : motion(0, 8), (double)i);
            if (i % 8 == 0) core.tick((double)i, 8);
        }
        core.onReport(button(BTN_SIDE, 0), 40.1);
        long before = horiz ? h.hiH : h.hi;
        if (action == 1) core.setExcl(3);                     // Ignore everything
        else if (action == 2) core.setExcl(1);                // Ignore scrolling
        else if (action == 3) core.stopGlide();               // App change
        frames(core, 41.0, 3000.0);
        return std::abs((horiz ? h.hiH : h.hi) - before);
    };
    for (bool horiz : { false, true }) {
        CHECK(fling(0, horiz) > 2000L);                       // control: coasts in original app
        CHECK_EQ(fling(1, horiz), 0L);                        // Ignore everything
        CHECK_EQ(fling(2, horiz), 0L);                        // Ignore scrolling
        CHECK_EQ(fling(3, horiz), 0L);                        // App change
    }
}

// #31: Removing a mouse releases buttons held only by it and preserves buttons held by another mouse.
static void testDeviceRemoval() {
    auto keyCount = [](const FakeHost& h, uint16_t code, int val) {
        int n = 0; for (const auto& e : h.keys) if (e.code == code && e.value == val) n++; return n;
    };
    BtnMap chord; chord.button = 4; chord.with = 1; chord.act[T_CLICK] = 14;
    {   // Only holder unplugged -> one matching up, chord state cleared.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), { chord });
        core.onReport(button(BTN_LEFT, 1), 0, 1);
        CHECK_EQ(keyCount(h, BTN_LEFT, 1), 1);
        core.onDeviceRemoved(1);
        CHECK_EQ(keyCount(h, BTN_LEFT, 0), 1);
        core.onReport(button(BTN_SIDE, 1), 10, 2);
        core.onReport(button(BTN_SIDE, 0), 20, 2);
        CHECK_EQ(h.acts(14), 0);                              // no phantom Left + Back chord
    }
    {   // Two mice both holding BTN_LEFT: removing one keeps BTN_LEFT down and preserves chord.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), { chord });
        core.onReport(button(BTN_LEFT, 1), 0, 1);
        core.onReport(button(BTN_LEFT, 1), 2, 2);
        core.onDeviceRemoved(1);
        CHECK_EQ(keyCount(h, BTN_LEFT, 0), 0);                // mouse 2 still holds it
        core.onReport(button(BTN_SIDE, 1), 10, 2);
        core.onReport(button(BTN_SIDE, 0), 20, 2);
        CHECK_EQ(h.acts(14), 1);                              // real chord still works
        core.onReport(button(BTN_LEFT, 0), 30, 2);
        CHECK_EQ(keyCount(h, BTN_LEFT, 0), 1);                // released once mouse 2 lets go
    }
    {   // Pausing the engine (reset) is separate from device removal: native BTN_LEFT stays held until released.
        FakeHost h; Core core(h); core.setSettings(baseCfg(), { chord });
        core.onReport(button(BTN_LEFT, 1), 0, 1);
        Config off = baseCfg(); off.enabled = 0;
        core.setSettings(off, { chord });
        CHECK_EQ(keyCount(h, BTN_LEFT, 0), 0);                // still physically held
        core.onReport(button(BTN_LEFT, 0), 10, 1);
        CHECK_EQ(keyCount(h, BTN_LEFT, 0), 1);                // physical release passes through
        core.setSettings(baseCfg(), { chord });
        core.onReport(button(BTN_SIDE, 1), 20, 1);
        core.onReport(button(BTN_SIDE, 0), 30, 1);
        CHECK_EQ(h.acts(14), 0);
    }
}

// #32: Flick gestures must not request a frame wake on every motion report; timed/scroll drags still wake.
static void testFlickWakeBounded() {
    {
        FakeHost h; Core core(h);
        BtnMap m; m.button = 4; m.drag = 7; m.act[T_GR] = 23;
        core.setSettings(baseCfg(), { m });
        core.parked = std::isinf(core.tick(0, 8));
        core.onReport(button(BTN_SIDE, 1), 0);
        int wakes = 0;
        for (int i = 1; i <= 1000; i++) {
            core.parked = std::isinf(core.tick(i, 8));
            if (core.onReport(motion(1, 0), i)) wakes++;
        }
        CHECK(wakes <= 2);                                    // independent of the 1,000 report count
        CHECK_EQ(h.acts(23), 1);
    }
    // Scroll, volume, zoom and timed hold/double-click actions still wake promptly from idle.
    for (int da : { 1, 9, 10 }) {
        FakeHost h; Core core(h); core.setSettings(baseCfg(), dragMap(da));
        core.onReport(button(BTN_SIDE, 1), 0);
        core.parked = true;
        bool woke = false;
        for (int i = 1; i <= 10 && !woke; i++) woke = core.onReport(motion(0, -10), i * 2.0);
        CHECK(woke);
    }
    {
        FakeHost h; Core core(h); core.setSettings(baseCfg(), backMap(2, 3, 25));
        core.parked = true;
        CHECK(core.onReport(button(BTN_SIDE, 1), 0));         // hold timer wakes
        core.parked = true;
        CHECK(core.onReport(button(BTN_SIDE, 0), 10));        // pending click timer wakes
    }
}

// #33: Autoscroll must park while inside the dead zone and resume when moving outside.
static void testAutoscrollDeadZone() {
    FakeHost h; Core core(h);
    core.setSettings(baseCfg(), dragMap(8));
    core.onReport(button(BTN_SIDE, 1), 0);
    core.onReport(motion(0, 8), 1);                           // past drag zone (6), inside dead zone (10)
    CHECK(std::isinf(core.tick(2, 8)));                       // parks
    core.parked = true;
    CHECK_EQ(h.writes, 0L);
    // Moving outside the dead zone wakes and scrolls.
    CHECK(core.onReport(motion(0, 20), 10));                  // autoY_ = 28 > 10
    CHECK_EQ(core.tick(11, 8), 0.0);
    frames(core, 19, 100);
    long scrolled = h.hi;
    CHECK(scrolled != 0L);
    // Returning into the dead zone parks again.
    core.onReport(motion(0, -24), 105);                       // autoY_ = 4 <= 10
    CHECK(std::isinf(core.tick(106, 8)));
    core.parked = true;
    // Moving outside again resumes without a new press.
    CHECK(core.onReport(motion(0, 20), 120));                 // autoY_ = 24 > 10
    CHECK_EQ(core.tick(121, 8), 0.0);
    frames(core, 129, 200);
    CHECK(h.hi != scrolled);
    core.onReport(button(BTN_SIDE, 0), 210);
}

// #34: Shapes must recognize long high-rate gestures identically across rates and never fire a prefix on overflow.
static void testShapesHighRate() {
    auto runPath = [](int rateKhz, int rightDownAct) {
        FakeHost h; Core core(h);
        BtnMap m; m.button = 4; m.drag = 14; m.act[T_GR] = 14;   // Right = Volume up
        m.act[T_SH0 + 4] = rightDownAct;                         // kShapes[4] = Right, down
        core.setSettings(baseCfg(), { m });
        core.onReport(button(BTN_SIDE, 1), 0);
        const int step = 8 / rateKhz;                            // 1 at 8 kHz, 4 at 2 kHz
        const double dt = 1.0 / rateKhz;
        double t = 0;
        for (int moved = 0; moved < 4000; moved += step) { t += dt; core.onReport(motion(step, 0), t); }
        for (int moved = 0; moved < 2000; moved += step) { t += dt; core.onReport(motion(0, step), t); }
        core.onReport(button(BTN_SIDE, 0), t + 1.0);
        return std::pair<int, int>{ h.acts(14), rightDownAct ? h.acts(rightDownAct) : 0 };
    };
    for (int rate : { 2, 8 }) {
        auto [r, rd] = runPath(rate, 0);
        CHECK_EQ(r, 0);
    }
    for (int rate : { 2, 8 }) {
        auto [r, rd] = runPath(rate, 2);
        CHECK_EQ(r, 0);
        CHECK_EQ(rd, 1);
    }
    {   // Overflow path (> 4,000 direction turns): bounded and must never silently execute a prefix.
        FakeHost h; Core core(h);
        BtnMap m; m.button = 4; m.drag = 14; m.act[T_GR] = 14; m.act[T_SH0 + 4] = 2;
        core.setSettings(baseCfg(), { m });
        core.onReport(button(BTN_SIDE, 1), 0);
        double t = 0;
        for (int i = 0; i < 4500; i++) {
            t += 0.25;
            core.onReport(i % 2 == 0 ? motion(5, 0) : motion(0, 5), t);
        }
        core.onReport(button(BTN_SIDE, 0), t + 1.0);
        CHECK_EQ(h.acts(14), 0);
        CHECK_EQ(h.acts(2), 0);
    }
    {   // Overflow triggered specifically by the final forced endpoint on release (3,999 turns + final sub-threshold turn).
        FakeHost h; Core core(h);
        BtnMap m; m.button = 4; m.drag = 14; m.act[T_GR] = 14; m.act[T_GDR] = 15; m.act[T_SH0 + 4] = 2;
        core.setSettings(baseCfg(), { m });
        core.onReport(button(BTN_SIDE, 1), 0);
        double t = 0;
        for (int i = 0; i < 3999; i++) {
            t += 0.25;
            core.onReport(i % 2 == 0 ? motion(5, 0) : motion(0, 5), t);
        }
        core.onReport(motion(0, 1), t + 0.25);                // below 4-count threshold until release forces it
        core.onReport(button(BTN_SIDE, 0), t + 1.0);          // recordShapePt(true) overflows at 4,000 -> must not fire
        CHECK_EQ(h.acts(14), 0);
        CHECK_EQ(h.acts(15), 0);
        CHECK_EQ(h.acts(2), 0);
    }
}

// #35: Swapping/reordering/removing maps mid-press must never resolve against an unrelated row.
static void testProfileSwapMidPress() {
    auto countKey = [](const FakeHost& h, Cmd::Kind k, int code) {
        int n = 0; for (const auto& c : h.cmds) if (c.kind == k && c.a == code) n++; return n;
    };
    {   // Deferred click + replacement row at index 0.
        FakeHost h; Core core(h);
        BtnMap back; back.button = 4; back.act[T_CLICK] = 14; back.drag = 1;
        BtnMap fwd;  fwd.button = 5;  fwd.act[T_CLICK] = 15;
        core.setSettings(baseCfg(), { back });
        core.onReport(button(BTN_SIDE, 1), 0);
        core.setSettings(baseCfg(), { fwd });
        core.onReport(button(BTN_SIDE, 0), 10);
        CHECK_EQ(h.acts(14), 1);
        CHECK_EQ(h.acts(15), 0);
    }
    {   // Reordered and removed maps during held modifier key -> released once.
        FakeHost h; Core core(h);
        BtnMap back; back.button = 4; back.act[T_CLICK] = ACT_HOLD_CTRL;
        core.setSettings(baseCfg(), { back });
        core.onReport(button(BTN_SIDE, 1), 0);
        core.setSettings(baseCfg(), {});
        core.onReport(button(BTN_SIDE, 0), 10);
        CHECK_EQ(countKey(h, Cmd::KeyDown, KEY_LEFTCTRL), 1);
        CHECK_EQ(countKey(h, Cmd::KeyUp, KEY_LEFTCTRL), 1);
    }
    {   // Gesture flick across map removal/reorder.
        FakeHost h; Core core(h);
        BtnMap back; back.button = 4; back.drag = 7; back.act[T_GR] = 23;
        BtnMap other; other.button = 5; other.drag = 7; other.act[T_GR] = 22;
        core.setSettings(baseCfg(), { back, other });
        core.onReport(button(BTN_SIDE, 1), 0);
        core.setSettings(baseCfg(), { other });
        for (int i = 1; i <= 5; i++) core.onReport(motion(10, 0), i * 5.0);
        core.onReport(button(BTN_SIDE, 0), 30);
        CHECK_EQ(h.acts(23), 1); CHECK_EQ(h.acts(22), 0);
    }
    {   // Button + wheel (Custom actions) with maps swapped while queued.
        FakeHost h; Core core(h);
        BtnMap cust; cust.button = 4; cust.scroll = 10; cust.act[T_SUP] = 14; cust.act[T_SDN] = 15;
        BtnMap rep;  rep.button = 5;  rep.scroll = 10;  rep.act[T_SUP] = 20;  rep.act[T_SDN] = 21;
        core.setSettings(baseCfg(), { cust });
        core.onReport(button(BTN_SIDE, 1), 0);
        core.onReport(wheel(120), 2);
        core.setSettings(baseCfg(), { rep });
        frames(core, 3, 50);
        core.onReport(button(BTN_SIDE, 0), 55);
        CHECK_EQ(h.acts(14), 1); CHECK_EQ(h.acts(20) + h.acts(21), 0);
    }
    {   // Switch apps + map removal -> Alt released exactly once.
        FakeHost h; Core core(h);
        BtnMap sw; sw.button = 4; sw.scroll = 8;
        core.setSettings(baseCfg(), { sw });
        core.onReport(button(BTN_SIDE, 1), 0);
        core.onReport(wheel(-120), 1);
        core.tick(2, 8);
        core.setSettings(baseCfg(), {});
        core.onReport(button(BTN_SIDE, 0), 10);
        frames(core, 11, 100);
        CHECK_EQ(countKey(h, Cmd::KeyDown, KEY_LEFTALT), 1);
        CHECK_EQ(countKey(h, Cmd::KeyUp, KEY_LEFTALT), 1);
    }
    {   // An old-profile press releasing after swap must not join the new profile's click cycle.
        FakeHost h; Core core(h);
        BtnMap profA; profA.button = 4; profA.act[T_CLICK] = 14; profA.act[T_DBL] = 15;
        BtnMap profB; profB.button = 4; profB.act[T_CLICK] = 20; profB.act[T_DBL] = 21;
        core.setSettings(baseCfg(), { profA });
        core.onReport(button(BTN_SIDE, 1), 0);
        core.setSettings(baseCfg(), { profB });
        core.onReport(button(BTN_SIDE, 0), 5);                // releases old profile A press -> fires 14
        core.onReport(button(BTN_SIDE, 1), 90);
        core.onReport(button(BTN_SIDE, 0), 95);               // first tap in profile B -> must NOT fire 21 (double click)
        CHECK_EQ(h.acts(14), 1);
        CHECK_EQ(h.acts(21), 0);
        frames(core, 100, 600);
        CHECK_EQ(h.acts(20), 1);                              // resolves as profile B's single click
    }
}

// #36: A second mapped button must flush (not overwrite) a pending single click.
static void testPendingClickMultiButton() {
    {   // Two distinct taps produce both single actions once, in order.
        FakeHost h; Core core(h);
        BtnMap b; b.button = 4; b.act[T_CLICK] = 14; b.act[T_DBL] = 15;
        BtnMap f; f.button = 5; f.act[T_CLICK] = 20; f.act[T_DBL] = 21;
        core.setSettings(baseCfg(), { b, f });
        core.onReport(button(BTN_SIDE, 1), 0);  core.onReport(button(BTN_SIDE, 0), 10);
        core.onReport(button(BTN_EXTRA, 1), 50); core.onReport(button(BTN_EXTRA, 0), 60);
        frames(core, 61, 900);
        CHECK_EQ(h.acts(14), 1);
        CHECK_EQ(h.acts(20), 1);
        CHECK_EQ(h.acts(15) + h.acts(21), 0);
        std::vector<int> order;
        for (const auto& c : h.cmds) if (c.kind == Cmd::Act) order.push_back(c.a);
        CHECK(order.size() == 2 && order[0] == 14 && order[1] == 20);
    }
    {   // Pending text/shortcut arguments survive flush; double/triple click on same binding suppresses lower level.
        FakeHost h; Core core(h);
        BtnMap b; b.button = 4; b.act[T_CLICK] = ACT_TEXT; b.txt[T_CLICK] = L"hello"; b.act[T_DBL] = 3;
        BtnMap f; f.button = 5; f.act[T_CLICK] = ACT_SHORTCUT; f.key[T_CLICK] = (1 << 8) | 0x43;
        f.act[T_DBL] = 20; f.act[T_TRI] = 21;
        core.setSettings(baseCfg(), { b, f });
        core.onReport(button(BTN_SIDE, 1), 0);  core.onReport(button(BTN_SIDE, 0), 10);
        core.onReport(button(BTN_EXTRA, 1), 40);  core.onReport(button(BTN_EXTRA, 0), 50);
        core.onReport(button(BTN_EXTRA, 1), 80);  core.onReport(button(BTN_EXTRA, 0), 90);
        core.onReport(button(BTN_EXTRA, 1), 120); core.onReport(button(BTN_EXTRA, 0), 130);
        frames(core, 131, 900);
        CHECK_EQ(h.acts(ACT_TEXT), 1);
        CHECK_EQ(h.acts(ACT_SHORTCUT), 0);
        CHECK_EQ(h.acts(20), 0);
        CHECK_EQ(h.acts(21), 1);
        CHECK(h.cmds.size() == 2 && h.cmds[0].a == ACT_TEXT && h.cmds[0].text == L"hello" && h.cmds[1].a == 21);
    }
}

// #37: Holding an unrelated mapped button must preserve Precision mode and custom acceleration.
static void testPrecisionDuringHold() {
    {
        FakeHost h; Core core(h);
        BtnMap back; back.button = 4; back.act[T_CLICK] = ACT_PRECISION;
        BtnMap fwd;  fwd.button = 5;  fwd.act[T_CLICK] = 14;  // Volume up, no drag
        BtnMap prec; prec.button = 3; prec.drag = 6;          // Dedicated Precision drag
        core.setSettings(baseCfg(), { back, fwd, prec });
        core.onReport(button(BTN_SIDE, 1), 0); core.onReport(button(BTN_SIDE, 0), 10);
        h.relX = 0;
        core.onReport(motion(100, 0), 20);
        CHECK_EQ(h.relX, 35L);                                // before hold
        h.relX = 0;
        core.onReport(button(BTN_EXTRA, 1), 30);              // hold Forward (da == 0)
        core.onReport(motion(100, 0), 40);
        CHECK_EQ(h.relX, 35L);                                // during unrelated mapped hold
        h.relX = 0;
        core.onReport(button(BTN_EXTRA, 0), 50);
        core.onReport(motion(100, 0), 60);
        CHECK_EQ(h.relX, 35L);                                // after hold
        // Dedicated Precision drag must NOT apply the 0.35 factor twice.
        h.relX = 0;
        core.onReport(button(BTN_MIDDLE, 1), 70);
        core.onReport(motion(100, 0), 80);
        CHECK_EQ(h.relX, 35L);
        core.onReport(button(BTN_MIDDLE, 0), 90);
    }
    {   // Pointer-locking drag still consumes motion even with Precision toggled on.
        FakeHost h; Core core(h);
        BtnMap back; back.button = 4; back.act[T_CLICK] = ACT_PRECISION;
        BtnMap pan;  pan.button = 5;  pan.drag = 1;
        core.setSettings(baseCfg(), { back, pan });
        core.onReport(button(BTN_SIDE, 1), 0); core.onReport(button(BTN_SIDE, 0), 10);
        core.onReport(button(BTN_EXTRA, 1), 20);
        h.relX = h.relY = 0;
        core.onReport(motion(0, 20), 30);
        CHECK_EQ(h.relX + h.relY, 0L);
        core.onReport(button(BTN_EXTRA, 0), 40);
    }
    {   // Custom acceleration curve produces identical output during an unrelated mapped hold.
        Config c = baseCfg(); c.curve = 1; c.curveSens = 10; c.curveAccel = 50; c.curveCap = 30; c.curveOffset = 0;
        BtnMap fwd; fwd.button = 5; fwd.act[T_CLICK] = 14;
        FakeHost hFree, hHeld; Core cFree(hFree), cHeld(hHeld);
        cFree.setSettings(c, { fwd }); cHeld.setSettings(c, { fwd });
        cHeld.onReport(button(BTN_EXTRA, 1), 0);
        long rawTotal = 0;
        for (int i = 1; i <= 20; i++) {
            const int dx = 8;
            rawTotal += dx;
            hFree.relX = hHeld.relX = 0;
            cFree.onReport(motion(dx, 0), i * 1.0);
            cHeld.onReport(motion(dx, 0), i * 1.0);
            CHECK_EQ(hHeld.relX, hFree.relX);
        }
        cHeld.onReport(button(BTN_EXTRA, 0), 25);
        CHECK(rawTotal > 0);
    }
    {   // Non-locking window Move drag keeps Precision scaling even with lockPointer enabled.
        FakeHost h; Core core(h);
        Config c = baseCfg(); c.lockPointer = 1;
        BtnMap back; back.button = 4; back.act[T_CLICK] = ACT_PRECISION;
        BtnMap move; move.button = 5; move.drag = 11;         // Move window (non-locking)
        core.setSettings(c, { back, move });
        core.onReport(button(BTN_SIDE, 1), 0); core.onReport(button(BTN_SIDE, 0), 10);
        core.onReport(button(BTN_EXTRA, 1), 20);
        h.relX = 0;
        core.onReport(motion(100, 0), 30);                    // crosses drag threshold
        CHECK_EQ(h.relX, 35L);
        core.onReport(button(BTN_EXTRA, 0), 40);
    }
}

// #38: High-resolution wheel remainders must not leak between button-scroll and modifier paging.
static void testWheelAccIsolation() {
    auto setup = [](Core& core) {
        Config c = baseCfg(); c.modAlt = 4;                  // Alt + wheel = Page by page
        BtnMap m; m.button = 4; m.scroll = 4;                // Back + wheel = Volume
        core.setSettings(c, { m });
    };
    {   // Half a volume notch followed by half a page notch triggers neither.
        FakeHost h; Core core(h); setup(core);
        core.onReport(button(BTN_SIDE, 1), 0);
        core.onReport(wheel(60), 1);
        core.onReport(button(BTN_SIDE, 0), 2);
        h.modState = 4;
        core.onReport(wheel(60), 10);
        frames(core, 11, 100);
        CHECK_EQ(h.acts(14) + h.acts(15), 0);
        CHECK_EQ(h.acts(47) + h.acts(48), 0);
    }
    {   // Two half-notches in one continuous page gesture trigger one page (both directions), opposite cancels.
        FakeHost h; Core core(h); setup(core);
        h.modState = 4;
        core.onReport(wheel(60), 0); core.onReport(wheel(60), 5);
        frames(core, 6, 50);
        CHECK_EQ(h.acts(47), 1); CHECK_EQ(h.acts(48), 0);
        core.onReport(wheel(-60), 60); core.onReport(wheel(-60), 65);
        frames(core, 66, 120);
        CHECK_EQ(h.acts(48), 1);
        core.onReport(wheel(60), 130); core.onReport(wheel(-60), 135);
        frames(core, 136, 200);
        CHECK_EQ(h.acts(47), 1); CHECK_EQ(h.acts(48), 1);
    }
    {   // Button release between two half-notches clears the button-scroll remainder.
        FakeHost h; Core core(h); setup(core);
        core.onReport(button(BTN_SIDE, 1), 0); core.onReport(wheel(60), 1); core.onReport(button(BTN_SIDE, 0), 2);
        core.onReport(button(BTN_SIDE, 1), 10); core.onReport(wheel(60), 11); core.onReport(button(BTN_SIDE, 0), 12);
        frames(core, 13, 100);
        CHECK_EQ(h.acts(14) + h.acts(15), 0);
    }
    {   // An intervening non-paging wheel event (e.g. tilt) clears any pending page remainder.
        FakeHost h; Core core(h);
        Config c = baseCfg(); c.modAlt = 4; c.tilt = 2;      // Alt+wheel = Page, tilt = Back/Forward
        BtnMap m; m.button = 4; m.scroll = 4;
        core.setSettings(c, { m });
        h.modState = 4;
        core.onReport(wheel(60), 0);                          // half a page notch
        h.modState = 0;
        core.onReport(button(BTN_SIDE, 1), 10);
        core.onReport(hwheel(120), 15);                       // tilt action must clear page remainder
        core.onReport(button(BTN_SIDE, 0), 20);
        h.modState = 4;
        core.onReport(wheel(60), 30);                         // only half a notch again -> no page emitted
        frames(core, 31, 100);
        CHECK_EQ(h.acts(47) + h.acts(48), 0);
        CHECK_EQ(h.acts(5), 1);                               // tilt right -> Forward
    }
}

// #39: Unrelated mouse button releases must not commit Switch apps while the initiating button is held.
static void testSwitchAppsRelease() {
    auto countKey = [](const FakeHost& h, Cmd::Kind k, int code) {
        int n = 0;
        for (const auto& c : h.cmds) if (c.kind == k && c.a == code) n++;
        return n;
    };
    {
        FakeHost h; Core core(h);
        BtnMap m; m.button = 4; m.scroll = 8;
        core.setSettings(baseCfg(), { m });
        core.onReport(button(BTN_SIDE, 1), 0);
        core.onReport(wheel(-120), 1);
        core.tick(2, 8);
        CHECK_EQ(countKey(h, Cmd::KeyDown, KEY_LEFTALT), 1);
        CHECK_EQ(countKey(h, Cmd::KeyUp, KEY_LEFTALT), 0);
        CHECK_EQ(h.acts(ACT_SHORTCUT), 1);
        // Unrelated Left press & release must keep Alt held.
        core.onReport(button(BTN_LEFT, 1), 3);
        core.onReport(button(BTN_LEFT, 0), 4);
        core.tick(10, 8);
        CHECK_EQ(core.pressedButton(), 4);
        CHECK_EQ(countKey(h, Cmd::KeyUp, KEY_LEFTALT), 0);
        // Subsequent notches continue the same selection, and releasing Back drains pending steps then releases Alt once.
        core.onReport(wheel(-120), 12);
        core.onReport(wheel(-120), 13);
        core.onReport(button(BTN_SIDE, 0), 14);
        frames(core, 15, 100);
        CHECK_EQ(countKey(h, Cmd::KeyDown, KEY_LEFTALT), 1);
        CHECK_EQ(h.acts(ACT_SHORTCUT), 3);
        CHECK_EQ(countKey(h, Cmd::KeyUp, KEY_LEFTALT), 1);
    }
    {   // Cancellation via reset() releases Alt exactly once.
        FakeHost h; Core core(h);
        BtnMap m; m.button = 4; m.scroll = 8;
        core.setSettings(baseCfg(), { m });
        core.onReport(button(BTN_SIDE, 1), 0);
        core.onReport(wheel(-120), 1);
        core.tick(2, 8);
        core.reset();
        core.onReport(button(BTN_SIDE, 0), 10);
        frames(core, 11, 100);
        CHECK_EQ(countKey(h, Cmd::KeyUp, KEY_LEFTALT), 1);
    }
    {   // Disconnect AFTER button release lets the already-released selection finish draining cleanly.
        FakeHost h; Core core(h);
        BtnMap m; m.button = 4; m.scroll = 8;
        core.setSettings(baseCfg(), { m });
        core.onReport(button(BTN_SIDE, 1), 0, 1);
        core.onReport(wheel(-120), 1, 1);
        core.onReport(wheel(-120), 2, 1);
        core.onReport(button(BTN_SIDE, 0), 3, 1);             // released before tick drains queue
        core.onDeviceRemoved(1);                              // mouse unplugged post-release
        frames(core, 4, 100);
        CHECK_EQ(countKey(h, Cmd::KeyDown, KEY_LEFTALT), 1);
        CHECK_EQ(h.acts(ACT_SHORTCUT), 2);
        CHECK_EQ(countKey(h, Cmd::KeyUp, KEY_LEFTALT), 1);
    }
    {   // A successor Switch apps gesture on device 2 finishes device 1's released gesture first.
        FakeHost h; Core core(h);
        BtnMap m; m.button = 4; m.scroll = 8;
        core.setSettings(baseCfg(), { m });
        core.onReport(button(BTN_SIDE, 1), 0, 1);
        core.onReport(wheel(-120), 1, 1);
        core.tick(2, 8);
        core.onReport(button(BTN_SIDE, 0), 3, 1);             // device 1 released -> pending Alt up
        core.onReport(button(BTN_SIDE, 1), 4, 2);             // device 2 starts new Switch apps before tick
        core.onReport(wheel(-120), 5, 2);
        core.tick(6, 8);
        CHECK_EQ(countKey(h, Cmd::KeyUp, KEY_LEFTALT), 1);    // device 1's gesture completed its Alt release
        CHECK_EQ(countKey(h, Cmd::KeyDown, KEY_LEFTALT), 2);  // device 2 started a fresh Alt hold
        core.onReport(button(BTN_SIDE, 0), 10, 2);
        frames(core, 11, 100);
        CHECK_EQ(countKey(h, Cmd::KeyUp, KEY_LEFTALT), 2);
        CHECK_EQ(h.acts(ACT_SHORTCUT), 2);
    }
}

// #40: Cancelling a whole-notch glide must not leak retained partial wheel units on either axis.
static void testWholeNotchCancel() {
    auto countAfter = [](int mode, bool horiz) {
        FakeHost h; Core core(h); core.setSettings(baseCfg(), {});
        core.setExcl(4);
        core.onReport(horiz ? hwheel(120) : wheel(120), 0);
        core.tick(0, 16);                                     // partial amount accumulated (< 120)
        long beforeV = h.hi, beforeH = h.hiH;
        if (mode == 0) core.setExcl(3);                       // focus change to Ignore everything
        else if (mode == 1) core.onReport(button(BTN_LEFT, 1), 16);   // click-to-stop
        else if (mode == 2) h.modState = 1;                   // modifier cancellation
        else core.stopGlide();                                // direct focus change
        core.tick(17, 16);
        frames(core, 33, 500);
        return std::abs(h.hi - beforeV) + std::abs(h.hiH - beforeH);
    };
    for (int mode : { 0, 1, 2, 3 })
        for (bool horiz : { false, true })
            CHECK_EQ(countAfter(mode, horiz), 0L);

    // Control: natural completion keeps whole-notch rounding and hi-res distance conservation.
    for (bool horiz : { false, true }) {
        FakeHost h; Core core(h);
        Config c = baseCfg(); c.hspeed = 0;
        core.setSettings(c, {});
        core.setExcl(4);
        core.onReport(horiz ? hwheel(120) : wheel(120), 0);
        core.onReport(horiz ? hwheel(120) : wheel(120), 1);
        frames(core, 1, 3000);
        long tot = horiz ? h.hiH : h.hi;
        CHECK_EQ(tot % 120, 0L);
        CHECK_EQ(tot, 360L);
    }
    for (bool horiz : { false, true }) {
        FakeHost h; Core core(h);
        Config c = baseCfg(); c.hspeed = 0;
        core.setSettings(c, {});
        core.onReport(horiz ? hwheel(120) : wheel(120), 0);
        frames(core, 0, 3000);
        CHECK_EQ(horiz ? h.hiH : h.hi, 150L);
    }
}

// rtkit grants SCHED_RR | SCHED_RESET_ON_FORK, and sched_getscheduler reports the flag:
// such a thread is real-time, and SIGXCPU must be able to demote it.
static void testRtPolicy() {
    CHECK(rt::isRealtimePolicy(SCHED_RR));
    CHECK(rt::isRealtimePolicy(SCHED_FIFO));
    CHECK(rt::isRealtimePolicy(SCHED_RR | SCHED_RESET_ON_FORK));
    CHECK(rt::isRealtimePolicy(SCHED_FIFO | SCHED_RESET_ON_FORK));
    CHECK(!rt::isRealtimePolicy(SCHED_OTHER));
    CHECK(!rt::isRealtimePolicy(SCHED_OTHER | SCHED_RESET_ON_FORK));
    CHECK(!rt::isRealtimePolicy(SCHED_BATCH));
    CHECK(!rt::isRealtimePolicy(-1));
    CHECK(rt::isRealtimePolicy(sched_getscheduler(0)) == (sched_getscheduler(0) == SCHED_RR || sched_getscheduler(0) == SCHED_FIFO));
}

// The engine samples the modifiers outside its lock, only when tickNeedsMods() says a
// frame reads them, and passes them to tick(). kModsUnknown (not sampled) must never
// stop a glide or press Ctrl; the next frame decides.
static void testModsSampling() {
    {   // glide guard
        FakeHost h; Core core(h); core.setSettings(baseCfg(), {});
        CHECK(!core.tickNeedsMods());
        core.onReport(wheel(-120), 0);
        CHECK(core.tickNeedsMods());                        // a wheel glide: the guards read modifiers
        const int asked = h.modsCalls;
        core.tick(8, 8, 0);
        core.tick(16, 8, kModsUnknown);
        CHECK_EQ(h.modsCalls, asked);                       // a sampled or unknown value: Host::mods() isn't asked
        CHECK(core.axV.rem != 0.0);                         // unknown never stops it
        core.tick(24, 8, 1);                                // Ctrl went down mid-glide
        CHECK(core.axV.rem == 0.0);
        frames(core, 32, 300);
        CHECK(!core.tickNeedsMods());                       // idle: nothing to sample
    }
    {   // zoom waits a frame for an unknown Ctrl instead of pressing ours blindly
        BtnMap m; m.button = 4; m.scroll = 2;
        FakeHost h; Core core(h); core.setSettings(baseCfg(), { m });
        core.onReport(button(BTN_SIDE, 1), 0);
        core.onReport(wheel(120), 5);
        CHECK(core.tickNeedsMods());
        g_t = 8;  CHECK(core.tick(8, 8, kModsUnknown) == 0.0);   // still busy
        CHECK(h.log.empty());                                     // no Ctrl, no wheel yet
        g_t = 16; core.tick(16, 8, 0);                            // the user holds nothing: our Ctrl goes down
        CHECK(!h.log.empty() && h.log.front().kind == 'c' && h.log.front().v == 1);
        CHECK(!core.tickNeedsMods());                             // ours is down: no more asking
        g_t = 25; core.tick(25, 9, kModsUnknown);
        long w = 0; for (auto& e : h.log) if (e.kind == 'w') w += e.v;
        CHECK_EQ(w, 120L);                                        // zoomed once Ctrl had led by 8 ms
    }
    {   // the user's own Ctrl: no virtual Ctrl at all
        BtnMap m; m.button = 4; m.scroll = 2;
        FakeHost h; Core core(h); core.setSettings(baseCfg(), { m });
        core.onReport(button(BTN_SIDE, 1), 0);
        core.onReport(wheel(120), 5);
        g_t = 8; core.tick(8, 8, 1);
        CHECK(!h.log.empty() && h.log.front().kind == 'w');
        for (auto& e : h.log) CHECK(e.kind != 'c');
    }
}

static void testSwapSettings() {
    FakeHost h; Core core(h);
    Config a = baseCfg(); a.speedPx = 222;
    std::vector<BtnMap> ma = backMap(2, 3, 25);
    core.setSettings(a, ma);
    Config b = baseCfg(); b.speedPx = 333;
    std::vector<BtnMap> mb;
    core.swapSettings(b, mb);
    CHECK_EQ(core.cfg().speedPx, 333);
    CHECK_EQ(b.speedPx, 222);                               // the old ones come back to be freed by the caller
    CHECK_EQ(mb.size(), ma.size());
}

// The batch a locked pass fills: order kept, same-device writes merged, full means full.
static void testOutBatch() {
    auto mk = [](int code) { input_event e{}; e.type = EV_REL; e.code = (uint16_t)code; return e; };
    static OutBatch b;                                      // ~12 KB: not on the stack
    b.clear();
    input_event p3[3] = { mk(1), mk(2), mk(3) }, p2[2] = { mk(4), mk(5) }, k2[2] = { mk(6), mk(7) }, p1[1] = { mk(8) };
    CHECK(b.add(false, p3, 3) && b.add(false, p2, 2) && b.add(true, k2, 2) && b.add(false, p1, 1));
    CHECK(b.add(false, p1, 0));                             // nothing to add is fine
    std::vector<std::pair<bool, int>> runs; std::vector<int> codes;
    b.each([&](bool kbd, const input_event* e, int n) { runs.push_back({ kbd, n }); for (int i = 0; i < n; i++) codes.push_back(e[i].code); });
    CHECK_EQ(runs.size(), 3u);
    CHECK(runs[0] == std::make_pair(false, 5) && runs[1] == std::make_pair(true, 2) && runs[2] == std::make_pair(false, 1));
    for (int i = 0; i < 8; i++) CHECK_EQ(codes[i], i + 1);
    b.clear();
    int added = 0;
    while (b.add(false, p1, 1)) added++;
    CHECK_EQ(added, OutBatch::kWrites);                     // out of write slots before events
    b.clear();
    static input_event big[OutBatch::kEvents + 1];
    CHECK(!b.add(false, big, OutBatch::kEvents + 1));
    CHECK(b.add(false, big, OutBatch::kEvents));
    CHECK(!b.add(true, big, 1));
}

int main() {
    testRtPolicy();
    testModsSampling();
    testSwapSettings();
    testDevProfile();
    testOutBatch();
    testWheelEmission();
    testGlideLeave();
    testZoomCtrl();
    testStopScroll();
    testSlowPrecise();
    testWheelEventTime();
    testScrollNavigate();
    testGesturePointerMoves();
    testButtons();
    testGestureCombinations();
    testShake();
    testRules();
    testMigration();
    testDragInertiaPollingRates();
    testCurvePollingRates();
    testSmoothZoomScope();
    testDragInertiaExclusion();
    testDeviceRemoval();
    testFlickWakeBounded();
    testAutoscrollDeadZone();
    testShapesHighRate();
    testProfileSwapMidPress();
    testPendingClickMultiButton();
    testPrecisionDuringHold();
    testWheelAccIsolation();
    testSwitchAppsRelease();
    testWholeNotchCancel();
    benchHotPath();
    return finish("linux_core");
}
