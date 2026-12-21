// mac_logic_test.cpp: headless checks for the macOS engine's Apple-free logic
// (src/engine/mac/mac_keys.h, mac_logic.h), driven with the real physics.h at real frame
// rates on a fake clock.
#include "physics.h"
#include "mac_keys.h"
#include "mac_logic.h"
#include <cmath>
#include <cstdio>
#include <string>
#include <algorithm>
#include <vector>

using namespace smooly::mac;

static int g_fail = 0, g_checks = 0;
#define CHECK(cond, ...) do { g_checks++; if (!(cond)) { std::printf("FAIL %s:%d  ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); g_fail++; } } while (0)

struct Played { int dy = 0, dx = 0, events = 0, frames = 0, maxStep = 0; };

// Play queued glides to rest at `hz` the way frameTick does: step both axes, hand the
// units to GlideOut, record what would be posted.
static Played play(ScrollAxis& v, ScrollAxis& h, GlideOut& out, double hz,
                   const std::vector<std::pair<int, double>>& notchesAt = {}, const Curve* c = nullptr) {
    Played p; const double dt = 1000.0 / hz; double t = 0;
    size_t next = 0;
    for (int f = 0; f < 20000; f++) {
        while (next < notchesAt.size() && notchesAt[next].first <= f) {   // a notch arriving mid-glide
            planScroll(v, notchesAt[next].second, std::fabs(notchesAt[next].second) * kMaxNotchStack, *c);
            next++;
        }
        double ev = stepAxis(v, dt), eh = stepAxis(h, dt);
        bool busy = v.rem != 0.0 || h.rem != 0.0 || next < notchesAt.size();
        FrameOut o = out.step(ev, eh, busy);
        if (o.dy || o.dx) { p.dy += o.dy; p.dx += o.dx; p.events++; if (std::abs(o.dy) > p.maxStep) p.maxStep = std::abs(o.dy); }
        p.frames++; t += dt;
        if (!busy) break;
    }
    return p;
}

int main() {
    // ---- VK -> kVK -----------------------------------------------------------------
    CHECK(winVkToMac('A') == mk::A && mk::A == 0x00, "A");
    CHECK(winVkToMac('C') == 0x08, "C");
    CHECK(winVkToMac('V') == 0x09, "V");
    CHECK(winVkToMac('Z') == 0x06, "Z");
    CHECK(winVkToMac('Q') == 0x0C, "Q");
    CHECK(winVkToMac('0') == 0x1D && winVkToMac('1') == 0x12 && winVkToMac('5') == 0x17 && winVkToMac('9') == 0x19, "digits");
    CHECK(winVkToMac(0x0D) == 0x24, "Return");
    CHECK(winVkToMac(0x09) == 0x30, "Tab");
    CHECK(winVkToMac(0x20) == 0x31, "Space");
    CHECK(winVkToMac(0x08) == 0x33, "Backspace -> Delete");
    CHECK(winVkToMac(0x2E) == 0x75, "Delete -> ForwardDelete");
    CHECK(winVkToMac(0x1B) == 0x35, "Escape");
    CHECK(winVkToMac(0x25) == 0x7B && winVkToMac(0x27) == 0x7C && winVkToMac(0x28) == 0x7D && winVkToMac(0x26) == 0x7E, "arrows");
    CHECK(winVkToMac(0x21) == 0x74 && winVkToMac(0x22) == 0x79 && winVkToMac(0x24) == 0x73 && winVkToMac(0x23) == 0x77, "nav");
    CHECK(winVkToMac(0x70) == 0x7A && winVkToMac(0x74) == 0x60 && winVkToMac(0x7A) == 0x67 && winVkToMac(0x7B) == 0x6F, "F1 F5 F11 F12");
    CHECK(winVkToMac(0x83) == 0x5A && winVkToMac(0x84) == -1, "F20 / F21");
    CHECK(winVkToMac(0x5B) == mk::Command && winVkToMac(0x11) == mk::Control && winVkToMac(0x12) == mk::Option && winVkToMac(0x10) == mk::Shift, "mods");
    CHECK(winVkToMac(0xBB) == 0x18 && winVkToMac(0xBD) == 0x1B && winVkToMac(0xDB) == 0x21 && winVkToMac(0xDD) == 0x1E, "= - [ ]");
    CHECK(winVkToMac(0x60) == 0x52 && winVkToMac(0x69) == 0x5C && winVkToMac(0x68) == 0x5B, "numpad");
    CHECK(winVkToMac(0xAF) == (kMedia | nx::SoundUp) && isMedia(winVkToMac(0xB3)) && (winVkToMac(0xB3) & 0xFF) == 16, "media");
    CHECK(winVkToMac(0x13) == -1 && winVkToMac(0x2C) == -1, "no Pause / PrintScreen");
    // every A-Z / 0-9 maps to a distinct code
    { bool seen[256] = {}; bool dup = false;
      for (int vk : { 'A','B','C','D','E','F','G','H','I','J','K','L','M','N','O','P','Q','R','S','T','U','V','W','X','Y','Z',
                      '0','1','2','3','4','5','6','7','8','9' }) { int k = winVkToMac(vk); if (k < 0 || seen[k]) dup = true; else seen[k] = true; }
      CHECK(!dup, "letters / digits collide"); }
    CHECK(isModifierKey(mk::Command) && isModifierKey(mk::Control) && !isModifierKey(mk::Tab), "modifier keys");
    CHECK(hasFnFlag(mk::LeftArrow) && isArrowKey(mk::UpArrow) && hasFnFlag(mk::F11) && !hasFnFlag(mk::A), "fn flags");
    CHECK(winVkFromName(L"ctrl") == 0x11 && winVkFromName(L"Cmd") == 0x5B && winVkFromName(L"f5") == 0x74
          && winVkFromName(L"t") == 'T' && winVkFromName(L"enter") == 0x0D && winVkFromName(L"=") == 0xBB && winVkFromName(L"nope") == 0, "macro names");

    // ---- wheel units -> pixels ------------------------------------------------------
    const double hzs[] = { 60.0, 120.0, 144.0, 240.0 };
    for (int s = 1; s <= 5; s++) {
        Curve c = curveFor(s, 1.0);
        for (double hz : hzs) {
            for (double units : { 120.0, 150.0, -150.0, 600.0 }) {
                ScrollAxis v, h; GlideOut out;
                planScroll(v, units, units < 0 ? -units * 9 : units * 9, c);
                Played p = play(v, h, out, hz);
                int want = (int)std::lround(units * kPxPerUnit);
                CHECK(p.dy == want, "smooth %d @%.0fHz %.0f units: %d px, want %d", s, hz, units, p.dy, want);
                CHECK(p.dx == 0, "no sideways leak");
                CHECK(out.accV == 0.0 && out.accH == 0.0, "nothing left over after the glide");
                // Pixels per event stay small: no lumps.
                CHECK(p.events >= 4, "a notch is spread over frames (%d events)", p.events);
            }
        }
    }
    {   // a burst of notches: exact total
        Curve c = curveFor(3, 1.0);
        ScrollAxis v, h; GlideOut out;
        std::vector<std::pair<int, double>> burst = { { 0, 150 }, { 6, 150 }, { 12, 150 }, { 18, 150 } };
        Played p = play(v, h, out, 120.0, burst, &c);
        CHECK(p.dy == 300, "burst total %d, want 300", p.dy);
        std::printf("burst of 4 notches @120Hz: %d px in %d events over %d frames (%.0f ms)\n", p.dy, p.events, p.frames, p.frames * 1000.0 / 120.0);
    }
    {   // horizontal axis carries its own sign
        Curve c = curveFor(3, 1.0);
        ScrollAxis v, h; GlideOut out;
        planScroll(h, -240, 2160, c);
        Played p = play(v, h, out, 60.0);
        CHECK(p.dx == -120 && p.dy == 0, "horizontal %d,%d", p.dx, p.dy);
    }
    {   // a glide cut short (stopAxis): the fraction in hand goes out, then nothing
        Curve c = curveFor(3, 1.0);
        ScrollAxis v, h; GlideOut out;
        planScroll(v, 600, 5400, c);
        int got = 0; double fed = 0;
        for (int f = 0; f < 5; f++) { double e = stepAxis(v, 8.33); fed += e; got += out.step(e, 0, true).dy; }
        stopAxis(v);
        got += out.step(stepAxis(v, 8.33), 0, false).dy;
        CHECK(std::fabs(got - fed * kPxPerUnit) <= 0.5 + 1e-9, "cut glide: %d px of %.2f", got, fed * kPxPerUnit);
        FrameOut z = out.step(0, 0, false);
        CHECK(!z.dy && !z.dx, "nothing after the end");
    }
    {   // a fast spin: every pixel planned goes out, whatever the refresh rate
        for (double hz : { 60.0, 120.0 }) {
            Curve c = curveFor(5, 1.9);
            ScrollAxis v, h; GlideOut out;
            std::vector<std::pair<int, double>> spin; double want = 0;
            for (int i = 0; i < 30; i++) { spin.push_back({ i * 4, 230.0 * 6 }); }
            Played p; { const double dt = 1000.0 / hz; size_t next = 0;
                for (int f = 0; f < 40000; f++) {
                    while (next < spin.size() && spin[next].first <= f) { planScroll(v, spin[next].second, 1e9, c); want += spin[next].second; next++; }
                    const double e = stepAxis(v, dt); const bool busy = v.rem != 0.0 || next < spin.size();
                    p.dy += out.step(e, 0, busy).dy;
                    if (!busy) break;
                } }
            CHECK(p.dy == (int)std::lround(want * kPxPerUnit), "fast spin @%.0fHz: %d px, want %.0f", hz, p.dy, want * kPxPerUnit);
        }
    }
    {   // both axes at once: a diagonal pan keeps its direction in every frame
        ScrollAxis v, h; GlideOut out; int gy = 0, gx = 0, both = 0, moving = 0;
        Curve pan{ kDragGlideMs, kDragPanA, kDragPanB, kDragPanVs };
        for (int f = 0; f < 120; f++) {
            if (f < 60) { planScroll(v, -8.8, kInertiaCap, pan); planScroll(h, 6.6, kInertiaCap, pan); }
            const double ev = stepAxis(v, 8.33), eh = stepAxis(h, 8.33);
            FrameOut o = out.step(ev, eh, v.rem != 0.0 || h.rem != 0.0 || f < 60);
            gy += o.dy; gx += o.dx;
            if (o.dy || o.dx) { moving++; if (o.dy && o.dx) both++; }
        }
        CHECK(gy == -264 && gx == 198, "diagonal pan %d,%d, want -264,198", gy, gx);
        CHECK(both >= moving - 2, "diagonal pan: %d of %d frames move on both axes", both, moving);
    }
    {   // tiny glide: one moving frame, rounded
        GlideOut out;
        FrameOut o = out.step(3.0, 0, false);
        CHECK(o.dy == 2 && o.dx == 0, "tiny: dy %d", o.dy);
        FrameOut z = out.step(0, 0, false);
        CHECK(!z.dy && !z.dx, "nothing after the end");
    }
    {   // pan drag: many small feeds, exact total
        ScrollAxis v, h; GlideOut out; double fed = 0; int got = 0;
        Curve pan{ kDragGlideMs, kDragPanA, kDragPanB, kDragPanVs };
        for (int f = 0; f < 120; f++) {
            if (f < 60) { planScroll(v, 3.3, kInertiaCap, pan); fed += 3.3; }
            FrameOut o = out.step(stepAxis(v, 8.33), stepAxis(h, 8.33), v.rem != 0.0 || f < 60);
            got += o.dy;
        }
        CHECK(got == (int)std::lround(fed * kPxPerUnit), "pan total %d, want %ld", got, std::lround(fed * kPxPerUnit));
    }

    // ---- pinch / rotate ---------------------------------------------------------------
    // Plays GestureEase the way the frame loop does. Events: B Began, C Changed, E Ended.
    struct Pinch { std::string ev; double sum = 0, maxStep = 0, first = 0; int frames = 0, endFrame = -1; std::vector<double> vals; };
    auto pinch = [](double hz, const std::vector<std::pair<int, double>>& adds, double tau, int heldUntil, double endMs, int maxFrames = 4000) {
        GestureEase g; Pinch p; const double dt = 1000.0 / hz; size_t next = 0; bool started = false;
        for (int f = 0; f < maxFrames; f++) {
            double add = 0; while (next < adds.size() && adds[next].first <= f) add += adds[next++].second;
            const bool held = f < heldUntil;
            if (!started && add == 0.0) continue;          // the loop is not running before the first input
            started = true;
            const GestureEase::Out o = g.step(add, dt, tau, held, held ? endMs : (heldUntil > 0 ? 0.0 : endMs), 0.0005);
            if (o.begin) p.ev += 'B';
            if (o.value != 0.0) { p.ev += 'C'; p.sum += o.value; p.vals.push_back(o.value); if (std::fabs(o.value) > p.maxStep) p.maxStep = std::fabs(o.value); if (p.first == 0.0) p.first = o.value; }
            if (o.end) { p.ev += 'E'; p.endFrame = f; }
            p.frames++;
            if (!o.going && next >= adds.size() && !held) break;
            if (!o.going && held && f + 1 < heldUntil && next >= adds.size()) { f = heldUntil - 1; }   // the loop sleeps until the release
        }
        CHECK(!g.active && g.rem == 0.0, "pinch: at rest when done");
        return p;
    };
    auto wellFormed = [](const std::string& ev) {   // (B C+ E)+
        int st = 0;
        for (char c : ev) {
            if (c == 'B') { if (st != 0) return false; st = 1; }
            else if (c == 'C') { if (st != 1 && st != 2) return false; st = 2; }
            else if (c == 'E') { if (st != 2) return false; st = 0; }
        }
        return st == 0 && !ev.empty();
    };
    for (double hz : { 60.0, 100.0, 120.0, 240.0 }) {
        {   // one wheel notch: one gesture, the whole notch, eased out, ended soon after
            Pinch p = pinch(hz, { { 0, kPinchPerNotch } }, kGestWheelTau, 0, kGestQuietMs);
            CHECK(wellFormed(p.ev) && std::count(p.ev.begin(), p.ev.end(), 'B') == 1, "notch @%.0f: %s", hz, p.ev.c_str());
            CHECK(std::fabs(p.sum - kPinchPerNotch) < 1e-12, "notch @%.0f: sum %.6f", hz, p.sum);
            bool falling = true; for (size_t i = 1; i + 1 < p.vals.size(); i++) if (p.vals[i] > p.vals[i - 1] + 1e-12) falling = false;
            CHECK(falling, "notch @%.0f: each frame moves less than the one before", hz);
            CHECK(p.ev[0] == 'B' && p.ev[1] == 'C', "notch @%.0f: the first frame already moves", hz);
            CHECK(p.maxStep < kPinchPerNotch * 0.35, "notch @%.0f: no lump (largest frame %.4f)", hz, p.maxStep);
            const double endMs = p.endFrame * 1000.0 / hz;
            CHECK(endMs >= kGestQuietMs - 1000.0 / hz && endMs < kGestQuietMs + 2000.0 / hz, "notch @%.0f: ended after %.0f ms", hz, endMs);
            if (hz == 120.0) std::printf("pinch, one notch @120Hz: %zu Changed events, first %.4f, ended after %.0f ms\n", p.vals.size(), p.first, endMs);
        }
        {   // notches in a row are one gesture; a pause makes two
            Pinch a = pinch(hz, { { 0, kPinchPerNotch }, { (int)(0.06 * hz), kPinchPerNotch }, { (int)(0.33 * hz), -kPinchPerNotch } }, kGestWheelTau, 0, kGestQuietMs);
            CHECK(wellFormed(a.ev) && std::count(a.ev.begin(), a.ev.end(), 'B') == 1, "run @%.0f: one gesture (%s)", hz, a.ev.c_str());
            CHECK(std::fabs(a.sum - kPinchPerNotch) < 1e-12, "run @%.0f: sum %.6f", hz, a.sum);
            Pinch b = pinch(hz, { { 0, kPinchPerNotch }, { (int)(1.0 * hz), kPinchPerNotch } }, kGestWheelTau, 0, kGestQuietMs);
            CHECK(wellFormed(b.ev) && std::count(b.ev.begin(), b.ev.end(), 'B') == 2, "pause @%.0f: two gestures", hz);
            CHECK(std::fabs(b.sum - 2 * kPinchPerNotch) < 1e-12, "pause @%.0f: sum %.6f", hz, b.sum);
        }
        {   // a drag: open while held, however long the hand rests, ended by the release
            std::vector<std::pair<int, double>> drag; for (int i = 0; i < 30; i++) drag.push_back({ i, 3 * kPinchPerPx });
            const int release = (int)(3.0 * hz);
            Pinch p = pinch(hz, drag, kGestDragTau, release, 0.0);
            CHECK(wellFormed(p.ev) && std::count(p.ev.begin(), p.ev.end(), 'B') == 1, "drag @%.0f: one gesture", hz);
            CHECK(std::fabs(p.sum - 90 * kPinchPerPx) < 1e-12, "drag @%.0f: sum %.6f", hz, p.sum);
            CHECK(p.endFrame == release, "drag @%.0f: ended on the release frame (%d, want %d)", hz, p.endFrame, release);
            CHECK(p.frames < (int)(1.0 * hz), "drag @%.0f: no frames while the hand rests (%d ran)", hz, p.frames);
        }
    }
    {   // the same notch reaches the same point in the same time at any refresh rate
        auto outAfter = [](double hz, double ms) { GestureEase g; double s = 0; const double dt = 1000.0 / hz; bool first = true;
            for (double t = 0; t < ms - 1e-9; t += dt) { s += g.step(first ? 1.0 : 0.0, dt, kGestWheelTau, false, kGestQuietMs, 0.0).value; first = false; } return s; };
        CHECK(std::fabs(outAfter(60.0, 100.0) - outAfter(240.0, 100.0)) < 1e-9, "ease is rate independent");
        CHECK(outAfter(120.0, 100.0) > 0.88, "a notch is mostly out after 100 ms (%.3f)", outAfter(120.0, 100.0));
    }
    {   // let go mid-ease (wheel): what is owed still goes out, then it ends without the wait
        GestureEase g; std::string ev; double sum = 0; int n = 0;
        GestureEase::Out o = g.step(kPinchPerNotch, 8.33, kGestWheelTau, false, kGestQuietMs, 0.0005); sum += o.value;
        for (; n < 200 && g.active; n++) { o = g.step(0, 8.33, kGestWheelTau, false, 0.0, 0.0005); sum += o.value; }
        CHECK(o.end && !o.going && std::fabs(sum - kPinchPerNotch) < 1e-12, "let go: sum %.6f", sum);
        CHECK(n * 8.33 < 400.0, "let go: done in %.0f ms", n * 8.33);
    }
    CHECK(dragLive(false, false) && dragLive(false, true) && dragLive(true, true) && !dragLive(true, false), "a press that scrolled does not start a drag");

    // ---- whole notches ----------------------------------------------------------------
    for (double hz : hzs) {
        Curve c = curveFor(3, 1.0);
        ScrollAxis v; NotchOut n; int lines = 0, events = 0;
        planScroll(v, 360, 3240, c);
        for (int f = 0; f < 10000; f++) {
            double u = stepAxis(v, 1000.0 / hz);
            int k = n.take(u, v.rem != 0.0);
            if (k) { lines += k; events++; }
            if (v.rem == 0.0) break;
        }
        CHECK(lines == 3, "whole notches @%.0f: %d lines, want 3", hz, lines);
        CHECK(events == 3, "one line event per notch (%d)", events);
    }
    { NotchOut n; CHECK(n.take(70, false) == 1, "70 units round up to a notch"); CHECK(n.take(50, false) == 0, "50 units round down"); }
    { NotchOut n; CHECK(n.take(-130, true) == -1 && n.take(-60, false) == -1, "negative notches"); }

    // ---- button maps ------------------------------------------------------------------
    {
        std::vector<BtnMap> maps(5);
        maps[0].button = 4;                          // Back
        maps[1].button = 4; maps[1].mods = 1;        // Ctrl + Back
        maps[2].button = 4; maps[2].with = 1;        // Back while Left held
        maps[3].button = 1;                          // plain Left: never managed
        maps[4].button = 2; maps[4].mods = 8;        // Cmd + Right
        CHECK(pickMap(maps, 4, 0, 0) == 0, "plain back");
        CHECK(pickMap(maps, 4, 1, 0) == 1, "ctrl back");
        CHECK(pickMap(maps, 4, 0, 1) == 2, "chord beats plain");
        CHECK(pickMap(maps, 4, 2, 0) == 0, "shift back falls back to plain");
        CHECK(pickMap(maps, 1, 0, 0) == -1, "plain left never");
        CHECK(pickMap(maps, 2, 0, 0) == -1 && pickMap(maps, 2, 8, 0) == 4, "right only with Cmd");
        BtnMap g; g.act[T_GUR] = 5;
        CHECK(gestSlot(g, 30, -30) == T_GUR && gestSlot(g, 30, 30) == T_GR && gestSlot(g, -2, -40) == T_GU && gestSlot(g, -40, 1) == T_GL, "gesture slots");
    }

    {   // Trackpad: direction, speed with carried fractions, sideways.
        CHECK(!trackpadFlip(0, true) && !trackpadFlip(0, false), "leave as is never flips");
        CHECK(trackpadFlip(1, false) && !trackpadFlip(1, true), "natural flips only a traditional system");
        CHECK(trackpadFlip(2, true) && !trackpadFlip(2, false), "traditional flips only a natural system");
        TrackpadShaper sh;
        TrackpadIn in; in.fy = 1.5; in.ly = 1; in.py = 7;
        TrackpadOut o = sh.apply(in, true, 1.0, false);
        CHECK(o.fy == -1.5 && o.ly == -1 && o.py == -7 && o.px == 0, "flip at 1x is exact");
        long sum = 0;
        TrackpadIn one; one.py = 1;
        for (int i = 0; i < 10; i++) sum += sh.apply(one, false, 1.5, false).py;
        CHECK(sum == 15, "1.5x over ten 1-point events adds up to 15 (got %ld)", sum);
        sh.reset(); sum = 0;
        TrackpadIn neg; neg.py = -3;
        for (int i = 0; i < 4; i++) sum += sh.apply(neg, false, 0.5, false).py;
        CHECK(sum == -6, "0.5x of -12 is -6 (got %ld)", sum);
        TrackpadIn v; v.fy = 2; v.py = 10;
        o = sh.apply(v, false, 1.0, true);
        CHECK(o.fy == 0 && o.py == 0 && o.fx == 2 && o.px == 10, "sideways moves vertical onto the horizontal axis");
    }

    {   // The app under the pointer: when to ask the window server again, and whose rules apply.
        HoverCache c;
        CHECK(!c.fresh(10, 10, 0, 0), "nothing cached yet");
        c.set(10, 10, 1000, 3, 42);
        CHECK(c.fresh(10, 10, 1000, 3) && c.fresh(10, 10, 1000 + kHoverStillMs - 1, 3), "pointer at rest: the answer stands");
        CHECK(!c.fresh(10, 10, 1000 + kHoverStillMs, 3), "...but not for ever: a window can open under it");
        CHECK(c.fresh(11, 10, 1000 + kHoverMoveMs - 1, 3), "pointer moving: reused for a moment");
        CHECK(!c.fresh(11, 10, 1000 + kHoverMoveMs, 3) && !c.fresh(10, 500, 1000 + kHoverMoveMs, 3), "pointer moved: ask again");
        CHECK(!c.fresh(10, 10, 1001, 4), "another app came to the front: ask again");
        CHECK(!c.fresh(10, 10, 999, 3), "a clock that went back never trusts the cache");
        int asks = 0; double t = 0;                       // a 2 s scroll at 100 events a second
        HoverCache still, moving;
        for (int i = 0; i < 200; i++, t += 10) {
            if (!still.fresh(300, 300, t, 0)) { asks++; still.set(300, 300, t, 0, 7); }
        }
        CHECK(asks == 2, "pointer at rest for 2 s: 2 lookups (got %d)", asks);
        asks = 0; t = 0;
        for (int i = 0; i < 200; i++, t += 10) {
            if (!moving.fresh(300 + i, 300, t, 0)) { asks++; moving.set(300 + i, 300, t, 0, 7); }
        }
        CHECK(asks == 40, "pointer moving for 2 s: 20 lookups a second (got %d)", asks);
        // reusable: an older answer for nearly the same point stands while it is asked again
        // off the tap thread; a real move or another app in front asks on the spot.
        HoverCache r; r.set(300, 300, 1000, 5, 9);
        CHECK(!r.fresh(300, 300, 1000 + kHoverStillMs, 5) && r.reusable(300, 300, 1000 + kHoverStillMs, 5), "at rest past a second: reused, refreshed in the background");
        CHECK(r.reusable(302, 298, 1100, 5) && !r.reusable(303, 300, 1100, 5), "a hand on a still mouse drifts 2 px; 3 px is a move");
        CHECK(!r.reusable(300, 300, 1000 + kHoverStaleMs, 5) && !r.reusable(300, 300, 1100, 6) && !r.reusable(300, 300, 999, 5), "too old, another app in front, clock went back: ask now");
        int sync = 0; HoverCache drift; t = 0;           // 2 s of notches, hand drifting a pixel back and forth
        for (int i = 0; i < 200; i++, t += 10) {
            const double x = 300 + (i % 3) - 1;
            if (!drift.fresh(x, 300, t, 0) && !drift.reusable(x, 300, t, 0)) { sync++; drift.set(x, 300, t, 0, 7); }
        }
        CHECK(sync == 1, "drifting hand: one lookup on the tap thread in 2 s (got %d)", sync);

        CHECK(cgToAppKitY(0, 982) == 982 && cgToAppKitY(982, 982) == 0 && cgToAppKitY(100, 982) == 882, "top-left y to bottom-left y");
        CHECK(cgToAppKitY(-200, 982) == 1182, "a display above the main one");

        const long me = 500, front = 600, other = 700;
        CHECK(rulePid(other, front, me) == other, "the window under the pointer wins over the app in front");
        CHECK(rulePid(other, me, me) == other, "smooly in front, pointer over another app: that app's rules");
        CHECK(rulePid(me, front, me) == me, "pointer over smooly's window, another app in front: smooly's own window");
        CHECK(rulePid(me, me, me) == me, "pointer over smooly's window, smooly in front");
        CHECK(rulePid(0, front, me) == front, "window not known: the event's target");
        CHECK(rulePid(0, me, me) == 0, "window not known, smooly in front: the app in front's rules, not 'own window'");
        CHECK(rulePid(0, 0, me) == 0, "nothing known");
    }

    // ---- FramePacer: one frame per app frame, whichever vsync the app's frames start at ----
    {
        auto lcg = [](unsigned& x) { x = x * 1664525u + 1013904223u; return (x >> 8) / 16777216.0; };
        unsigned seed = 7;
        for (double hz : { 60.0, 120.0, 144.0 }) {
            const double p = 1000.0 / hz, h = p / 2, q = p / 4;
            int bad = 0, coldBad = 0, atOnce = 0, waited = 0; double maxWait = 0, stepErr = 0;
            for (int run = 0; run < 3000; run++) {
                const double g0 = 1000.0 + lcg(seed) * p;          // the link's vsyncs: g0 + k p
                const bool warm = run % 3 != 0;                    // a slot is known from the glide before
                FramePacer pc;
                if (warm) { double dt; pc.last = g0 - 9 * p; pc.locked = false; pc.next(g0 - 8 * p, p, g0 - 8 * p + 0.2, &dt); }
                const double t0 = g0 + 3 * p + lcg(seed) * p;      // the notch
                std::vector<double> sent; double steps = 0, slot = 0;
                double armed = 0, armedDt = 0;
                if (pc.begin(t0, p, &slot)) { sent.push_back(t0); steps += p; atOnce++; }
                else { armed = slot; armedDt = p; waited++; if (slot - t0 > maxWait) maxWait = slot - t0;
                       CHECK(slot > t0 && slot - t0 <= 0.75 * p + 0.7 + 1e-9, "a first frame that waits, waits 3/4 of a period and a bit at most"); }
                CHECK(warm || slot == 0.0, "no slot known: the first frame goes at once");
                // vsync callbacks from the first one after the notch; an armed slot fires in between
                for (int k = 0; k < 40; k++) {
                    const double g = g0 + k * p, cb = g + 0.2;
                    if (cb < t0) continue;
                    if (armed != 0.0 && armed <= cb) { sent.push_back(armed); steps += armedDt; pc.ran(armed); armed = 0.0; }
                    double dt = 0; const double s = pc.next(g, p, cb, &dt);
                    if (s != 0.0) { armed = s; armedDt = dt; }
                }
                stepErr += std::fabs(steps - sent.size() * p) > 1e-6;
                for (size_t i = warm ? 1 : 2; i < sent.size(); i++)
                    CHECK(std::fabs(std::fmod(sent[i] - g0 - 3 * q + 100 * p, p)) < 1e-6 || std::fabs(std::fmod(sent[i] - g0 - 3 * q + 100 * p, p) - p) < 1e-6,
                          "slots sit 3/4 of a period after the link's vsync");
                // An app whose frames start at the link's vsyncs, and one half a period off; it
                // draws the line up to half a millisecond either side of the vsync.
                const double off = (run % 5 - 2) * 0.25;
                for (int par = 0; par < 2; par++) {
                    const double b0 = g0 + par * h + off;
                    std::vector<int> cnt(64, 0);
                    for (double t : sent) { int f = (int)std::floor((t - b0) / p); if (f >= 0 && f < 64) cnt[f]++; }
                    const int f0 = (int)std::floor((sent.front() - b0) / p), f1 = (int)std::floor((sent.back() - b0) / p);
                    for (int f = f0; f <= f1; f++) if (cnt[f] != 1) { if (warm) bad++; else if (f > f0 + 1) coldBad++; }
                }
            }
            CHECK(bad == 0, "%.0f Hz, slot known: every app frame gets exactly one event, both phases (%d bad)", hz, bad);
            CHECK(coldBad == 0, "%.0f Hz, no slot known: exactly one per app frame after the first two (%d bad)", hz, coldBad);
            CHECK(stepErr == 0, "%.0f Hz: the physics steps one period per frame", hz);
            CHECK(atOnce > 1200 && waited > 1200 && maxWait > 0.7 * p, "%.0f Hz: both kinds of start were covered (%d at once, %d waited)", hz, atOnce, waited);
        }
        {
            const double p = 1000.0 / 120.0, q = p / 4; FramePacer pc; double slot = 0, dt = 0;
            CHECK(pc.begin(100.0, p, &slot), "cold start");
            double s = pc.next(104.0, p, 104.2, &dt);
            CHECK(std::fabs(s - (104.0 + 3 * q)) < 1e-9 && dt == p, "first slot 3/4 after the vsync (%.3f)", s);
            pc.ran(s);
            const double s2 = pc.next(104.0 + p, p, 104.2 + p, &dt);
            CHECK(std::fabs(s2 - s - p) < 1e-9 && std::fabs(dt - p) < 1e-9, "next slot one period on");
            CHECK(pc.next(104.0 + p, p, 104.3 + p, &dt) == s2, "the same vsync twice: the same slot");
            pc.ran(s2);
            const double s3 = pc.next(104.0 + 2 * p, p, s2 + p + 3.0, &dt);   // 3 ms past its slot
            CHECK(std::fabs(s3 - s2 - 2 * p) < 1e-9 && std::fabs(dt - 2 * p) < 1e-9, "a missed slot: one frame later, two periods of physics");
            pc.ran(s3);
            const double s4 = pc.next(104.0 + 3.5 * p, p, 104.2 + 3.5 * p, &dt);   // the link moved half a period
            CHECK(std::fabs(s4 - s3 - 1.5 * p) < 1e-9 && std::fabs(dt - 1.5 * p) < 1e-9, "the link moves half a period: the next frame 1.5 periods on, stepping 1.5 periods");
            pc.ran(s4);
            const double s5 = pc.next(104.0 + 5.5 * p, p, 104.2 + 5.5 * p, &dt);
            CHECK(std::fabs(s5 - s4 - p) < 1e-9, "and one period from there");
            pc.ran(s5);
            // the next glide, 20 s later: the slot is still known
            const double t1 = s5 + 2400 * p + 0.3 * p;                       // 0.7 of a period before a slot
            CHECK(!pc.begin(t1, p, &slot) && std::fabs(slot - (s5 + 2401 * p)) < 1e-6, "the slot is remembered: this start waits for it");
            CHECK(pc.begin(s5 + 2400 * p + 0.1 * p, p, &slot), "just after a slot: at once");
            const double s6 = pc.next(s5 + 2400 * p + q, p, s5 + 2400 * p + q + 0.2, &dt);
            CHECK(std::fabs(s6 - (s5 + 2401 * p)) < 1e-6 && dt == p, "and the next frame is the slot after it");
            CHECK(pc.begin(s5 + 2 * FramePacer::kKeepMs, p, &slot) && pc.anchorP == 0.0, "too long ago: the slot is forgotten");
            pc.next(0.0, p, 0.2, &dt); CHECK(pc.begin(50.0, 1000.0 / 60.0, &slot) && pc.anchorP == 0.0, "another refresh rate: forgotten");
        }
        // predict: where the next frame goes before the link's first vsync after a resume.
        {
            const double p = 1000.0 / 120.0, q = p / 4; FramePacer pc; double slot = 0, dt = 0, pdt = 0;
            CHECK(pc.predict(100.0, p, &pdt) == 0.0, "no slot known: nothing to predict");
            pc.begin(100.0, p, &slot);
            double s = pc.next(104.0, p, 104.2, &dt); pc.ran(s);
            // A notch less than a frame after the last frame (startFrames' !fresh case).
            const double t = s + 0.4 * p;
            const double ps = pc.predict(t, p, &pdt);
            CHECK(std::fabs(ps - (s + p)) < 1e-9 && std::fabs(pdt - p) < 1e-9, "after a frame at a slot: the next slot, one period of physics (%.3f)", ps);
            CHECK(pc.next(104.0 + p, p, t + 0.1, &dt) == ps && dt == pdt, "and the link's vsync then agrees with it");
            CHECK(pc.predict(t, 1000.0 / 60.0, &pdt) == 0.0, "another rate: no prediction");
            CHECK(pc.predict(t + 2 * FramePacer::kKeepMs, p, &pdt) == 0.0, "too old: no prediction");
            // A first frame sent at once with a slot known: the next frame is the slot at least
            // half a period on, not the 100 ms watchdog.
            FramePacer pb; pb.begin(100.0, p, &slot); s = pb.next(104.0, p, 104.2, &dt); pb.ran(s);
            const double t2 = s + 600 * p + 0.1 * p;          // just after a slot: goes at once
            CHECK(pb.begin(t2, p, &slot), "goes at once");
            const double s2 = pb.predict(t2, p, &pdt);
            CHECK(s2 - t2 >= 2 * q - 1e-9 && s2 - t2 <= p + 1e-9 && std::fabs(pdt - p) < 1e-9, "predicted 1/2 to 1 period on (%.3f ms)", s2 - t2);
            CHECK(std::fabs(std::fmod(s2 - s, p)) < 1e-6 || std::fabs(std::fmod(s2 - s, p) - p) < 1e-6, "on the slot grid");
            // A vsync from far away (a bad timestamp) costs no loop and still lands just ahead.
            FramePacer pf; pf.begin(1e8, p, &slot);
            const double sf = pf.next(0.0, p, 1e8, &dt);
            CHECK(sf + (q - FramePacer::slack(p)) > 1e8 && sf - 1e8 <= p + 1e-6, "a vsync time near 0 at uptime 1e8 ms: the next slot just ahead (%.3f)", sf - 1e8);
        }
        // linkPeriod: glitches fall back to the display's rate, real rates stay.
        {
            const double n = 1000.0 / 120.0;
            CHECK(linkPeriod(n, n) == n && linkPeriod(1000.0 / 60.0, n) == 1000.0 / 60.0, "real periods kept (ProMotion held at 60 too)");
            CHECK(linkPeriod(0.0, n) == n && linkPeriod(-3.0, n) == n && linkPeriod(250.0, n) == n, "0, negative, a quarter second: nominal");
            CHECK(linkPeriod(std::nan(""), n) == n && linkPeriod(INFINITY, n) == n, "not finite: nominal");
            CHECK(std::fabs(linkPeriod(0.0, 0.0) - 1000.0 / 60.0) < 1e-12, "no nominal either: 60 Hz");
            CHECK(linkPeriod(1000.0 / 240.0, n) == 1000.0 / 240.0 && linkPeriod(1000.0 / 30.0, n) == 1000.0 / 30.0, "240 and 30 Hz are real");
        }
        // FramePacer::period: a ProMotion panel held at 60 keeps its slot from glide to glide.
        {
            const double top = 1000.0 / 120.0, held = 1000.0 / 60.0; FramePacer pc; double slot = 0, dt = 0;
            CHECK(pc.period(0.0, top) == top, "no slot known: the nominal period");
            pc.begin(100.0, top, &slot);
            double s = pc.next(105.0, held, 105.5, &dt); pc.ran(s);
            const double now = s + 503.0;   // off the slot grid
            CHECK(pc.period(now, top) == held, "slot known: the period the link ticks at");
            pc.begin(now, pc.period(now, top), &slot);
            CHECK(pc.anchorP == held && pc.predict(now, held, &dt) >= now, "the next glide keeps the slot");
            CHECK(pc.begin(now, top, &slot) && pc.anchorP == 0.0, "the top rate alone would have lost it");
            FramePacer po; po.begin(100.0, top, &slot); po.ran(po.next(105.0, held, 105.5, &dt));
            CHECK(po.period(105.5 + 2 * FramePacer::kKeepMs, top) == top, "too long ago: the nominal period again");
            po.forget();
            CHECK(po.period(106.0, top) == top, "forgotten: the nominal period");
        }
        // ClickCount: replayed clicks count on as real ones do.
        {
            ClickCount cc; const double iv = 500.0;
            CHECK(cc.next(2, 1000.0, 10, 10, iv) == 1, "first click");
            CHECK(cc.next(2, 1200.0, 11, 9, iv) == 2, "second, quick and close: double");
            CHECK(cc.next(2, 1400.0, 12, 10, iv) == 3, "third: triple");
            CHECK(cc.next(2, 2000.0, 12, 10, iv) == 1, "too slow: starts over");
            CHECK(cc.next(3, 2100.0, 12, 10, iv) == 1, "another button: starts over");
            CHECK(cc.next(3, 2200.0, 12 + kClickSlopPx + 1, 10, iv) == 1, "moved too far: starts over");
            CHECK(cc.next(3, 2100.0, 12 + kClickSlopPx + 1, 10, iv) == 1, "clock went back: starts over");
        }
        // IdleGrace: interactive drags ride out empty frames, glides stop at once.
        {
            IdleGrace g; const double dt = 1000.0 / 120.0;
            CHECK(g.keep(true, false, dt, kIdleGraceMs) && !g.keep(false, false, dt, kIdleGraceMs), "a glide stops on its first empty frame");
            int kept = 0;
            while (g.keep(false, true, dt, kIdleGraceMs) && kept < 1000) kept++;
            CHECK(kept == (int)std::ceil(kIdleGraceMs / dt) - 1 || kept == (int)std::ceil(kIdleGraceMs / dt), "a drag keeps going ~%.0f ms of empty frames (%d frames)", kIdleGraceMs, kept);
            for (int i = 0; i < 5; i++) g.keep(false, true, dt, kIdleGraceMs);
            CHECK(g.keep(true, true, dt, kIdleGraceMs) && g.idle == 0.0, "a report resets the grace");
            // A 125 Hz mouse on a 120 Hz screen: the loop never stops mid-drag.
            bool stopped = false; double t = 0, nextReport = 0; IdleGrace h;
            for (int f = 0; f < 1200; f++) {
                t += dt; bool moved = false;
                while (nextReport <= t) { moved = true; nextReport += 8.0; }
                if (!h.keep(moved, true, dt, kIdleGraceMs)) stopped = true;
            }
            CHECK(!stopped, "125 Hz reports on a 120 Hz loop: no stop and restart");
        }
        // screenHz / displayAt: the rate cached per display.
        {
            CHECK(screenHz(120, 0) == 120 && screenHz(0, 0) == 60 && screenHz(0, 144) == 144, "ProMotion 120 where the mode says 0; nothing known: 60");
            CHECK(screenHz(60, 59.94) == 60 && screenHz(500, 0) == 240 && screenHz(24, 0) == 60, "kept in 60..240");
            std::vector<DisplayRate> ds(2);
            ds[0].id = 1; ds[0].b = { 0, 0, 1512, 982 }; ds[0].hz = 120;
            ds[1].id = 2; ds[1].b = { 1512, -200, 2560, 1440 }; ds[1].hz = 60;
            CHECK(displayAt(ds, 10, 10) && displayAt(ds, 10, 10)->id == 1, "built-in");
            CHECK(displayAt(ds, 1600, -100) && displayAt(ds, 1600, -100)->id == 2, "external, above the main one's top");
            CHECK(!displayAt(ds, -5, 10) && !displayAt(ds, 1511.5, 1000), "off every display: none");
        }
    }

    // ---- Dock swipes
    {
        const double w = 1512, h = 982;
        // At the Normal swipe distance one Space of hand travel is one Space of progress.
        for (int sp : { 1, 2, 3, 8 }) {
            const double k = swipePerPx(kSwipeH, w, h, sp, 1.0);
            CHECK(std::fabs(k * (w + kSwipeGapPx) - swipeUnit(sp)) < 1e-9, "a Space's travel is a Space (%d Spaces)", sp);
            CHECK(std::fabs(swipePerPx(kSwipeH, w, h, sp, 1.6) * 1.6 - k) < 1e-12, "Long needs 1.6x the travel");
        }
        CHECK(std::fabs(swipePerPx(kSwipeV, w, h, 4, 1.0) * h * kSwipeOpenFrac - 1.0) < 1e-9, "half the height opens Mission Control");
        CHECK(swipeUnit(2) == 2.0 && swipeUnit(3) == 1.5 && swipeUnit(1) == 2.0, "Space units");

        // A hand at a steady speed, frames at `hz` carrying what came in: the velocity is the
        // hand's in units per second, whatever the frame rate.
        for (double hz : { 60.0, 120.0 }) {
            SwipeTrack s; const double dt = 1000.0 / hz, perMs = 0.003;   // 3 units / s
            s.begin(0.0, 0.0, 1.0);
            double t = 0.0;
            while (t < 100.0) { t += dt; s.add(t, perMs * dt); }
            const double v = s.velocity(t + 1.0);
            CHECK(std::fabs(v - 3.0) < 1e-6, "steady hand at %.0f Hz: %.4f units/s", hz, v);
            CHECK(swipeCompletes(s.prog, v, 1.0), "a flick a third of the way completes (%.2f)", s.prog);
            CHECK(s.velocity(t + kSwipeStillMs + 5.0) == 0.0, "stopped before letting go: no velocity");
        }
        // Position alone decides a still hand.
        CHECK(!swipeCompletes(0.45, 0.0, 1.0) && swipeCompletes(0.55, 0.0, 1.0), "still hand: half way decides");
        CHECK(!swipeCompletes(-0.45, 0.0, 1.0) && swipeCompletes(-0.55, 0.0, 1.0), "the same the other way");
        CHECK(swipeCompletes(0.8, 0.0, 1.5) && !swipeCompletes(0.7, 0.0, 1.5), "half of a wide Space unit");
        // A hand heading back springs back, however far it went.
        CHECK(!swipeCompletes(0.9, -1.0, 1.0), "moving back at release springs back");
        CHECK(swipeCompletes(0.9, -0.3, 1.0), "a slight drift back still completes");
        CHECK(!swipeCompletes(0.0, 5.0, 1.0), "no progress, no switch");
        // The release velocity always points along the progress when it completes (a flipped one
        // made macOS 27 rebound), and never pushes on when it springs back.
        CHECK(swipeExitVelocity(0.6, 0.0, true) == kSwipeMinExitV, "completing from rest still leaves");
        CHECK(swipeExitVelocity(-0.6, 0.0, true) == -kSwipeMinExitV, "completing left leaves left");
        CHECK(swipeExitVelocity(-0.6, -4.0, true) == -4.0 && swipeExitVelocity(0.6, 4.0, true) == 4.0, "the hand's own speed");
        CHECK(swipeExitVelocity(0.4, 2.0, false) == 0.0, "springing back: no push the wrong way");
        CHECK(swipeExitVelocity(0.4, -2.0, false) == -2.0, "springing back with the hand");
        // One step at most, and coming back undoes it at once.
        SwipeTrack s; s.begin(0.0, 0.3, 1.0);
        s.add(10.0, 2.0); CHECK(s.prog == 1.0, "stops at one Space (%.2f)", s.prog);
        s.add(20.0, -0.25); CHECK(std::fabs(s.prog - 0.75) < 1e-12, "and back at once (%.2f)", s.prog);
        s.begin(0.0, -3.0, 1.5); CHECK(s.prog == -1.5, "the other way too");
        for (int i = 0; i < 40; i++) s.add(i * 8.0, 0.01);   // the window keeps the last few
        CHECK(s.n == SwipeTrack::kN && std::fabs(s.velocity(39 * 8.0) - 1.25) < 1e-9, "a ring of the last frames (%.3f)", s.velocity(39 * 8.0));
    }
    // ---- Precision drag
    {
        PrecisePointer p; p.nd = 2;
        p.disp[0] = { 0, 0, 1512, 982 }; p.disp[1] = { 1512, 0, 1920, 1080 };
        p.begin(100.0, 100.0);
        for (int i = 0; i < 100; i++) p.move(1.0, 0.0, kPrecisionFactor);
        CHECK(std::fabs(p.x - (100.0 + 100 * kPrecisionFactor)) < 1e-9, "sub-pixel steps add up (%.3f)", p.x);
        p.begin(10.0, 10.0); p.move(-100.0, -100.0, kPrecisionFactor);
        CHECK(p.x == 0.0 && p.y == 0.0, "stops at the display's edge (%.2f, %.2f)", p.x, p.y);
        p.begin(1500.0, 500.0); p.move(100.0, 0.0, kPrecisionFactor);
        CHECK(p.x > 1512.0 && p.disp[1].has(p.x, p.y), "crosses onto the next display");
        p.begin(1500.0, 970.0); p.move(0.0, 100.0, kPrecisionFactor);
        CHECK(p.y < 982.0 && p.disp[0].has(p.x, p.y), "never below a display (%.2f)", p.y);
        PrecisePointer q; q.begin(5, 5); q.move(-100, 0, 0.5); CHECK(q.x == -45.0, "no displays known: unclamped");
    }
    // ---- Move / Resize window
    {
        const PxRect r = { 100, 80, 800, 600 };
        PxRect m = winDragRect(r, 11, 30, -20);
        CHECK(m.x == 130 && m.y == 60 && m.w == 800 && m.h == 600, "move: by the travel");
        PxRect z = winDragRect(r, 12, -2000, 50);
        CHECK(z.x == 100 && z.y == 80 && z.w == kWinMinW && z.h == 650, "resize: from the top left, not below the minimum");
        PxRect g = winStepRect(r, 1, 3000, 2000);
        CHECK(std::fabs(g.x + g.w / 2 - 500) < 1e-9 && std::fabs(g.y + g.h / 2 - 380) < 1e-9 && g.w > 800, "a notch grows it around its centre");
        PxRect back = winStepRect(g, -1, 3000, 2000);
        CHECK(std::fabs(back.w - 800) < 1e-9 && std::fabs(back.x - 100) < 1e-9, "and a notch back undoes it");
        PxRect cap = winStepRect(r, 40, 1512, 982);
        CHECK(cap.w == 1512 && cap.h == 982, "no bigger than the display");
        PxRect low = winStepRect(r, -60, 1512, 982);
        CHECK(low.w == kWinMinW && low.h == kWinMinH, "no smaller than the minimum");
    }
    // ---- Autoscroll dead-zone parking (#33) & coalesced media steps (macOS volume fix)
    {
        CHECK(!autoMoving(false, 50, 50), "autoscroll off is never moving");
        CHECK(!autoMoving(true, 0, 0) && !autoMoving(true, kAutoDeadPx, -kAutoDeadPx), "autoscroll inside dead zone stays parked");
        CHECK(autoMoving(true, kAutoDeadPx + 1, 0) && autoMoving(true, 0, -kAutoDeadPx - 1), "autoscroll outside dead zone moves");

        CoalescedSteps q;
        q.add(5); q.add(-2);
        CHECK(q.pending == 3, "opposing steps cancel (got %d)", q.pending);
        q.add(100);
        CHECK(q.pending == q.cap, "positive burst clamped to %d (got %d)", q.cap, q.pending);
        q.add(-100);
        CHECK(q.pending == -q.cap, "negative burst clamped to %d (got %d)", -q.cap, q.pending);
        int taken = 0;
        while (int s = q.takeOne()) { CHECK(s == -1, "step sign"); taken++; }
        CHECK(taken == q.cap && q.pending == 0, "drains cleanly (%d)", taken);
        q.add(4); q.clear();
        CHECK(q.pending == 0 && q.takeOne() == 0, "clear drops pending steps");
    }

    std::printf("%s: %d checks, %d failed\n", g_fail ? "FAIL" : "OK", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
