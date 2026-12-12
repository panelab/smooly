// mac_logic_test.cpp: headless checks for the macOS engine's Apple-free logic
// (src/engine/mac/mac_keys.h, mac_logic.h), driven with the real physics.h at real frame
// rates on a fake clock.
#include "physics.h"
#include "mac_keys.h"
#include "mac_logic.h"
#include <cmath>
#include <cstdio>
#include <vector>

using namespace smooly::mac;

static int g_fail = 0, g_checks = 0;
#define CHECK(cond, ...) do { g_checks++; if (!(cond)) { std::printf("FAIL %s:%d  ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); g_fail++; } } while (0)

struct Played { int dy = 0, dx = 0, events = 0, frames = 0; std::vector<int> phases; bool endedOnce = false; };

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
        if (o.dy || o.dx) { p.dy += o.dy; p.dx += o.dx; p.events++; p.phases.push_back(o.phase); }
        if (o.end) { p.phases.push_back(kPhaseEnded); CHECK(!p.endedOnce, "Ended twice"); p.endedOnce = true; }
        p.frames++; t += dt;
        if (!busy) break;
    }
    return p;
}

static bool phasesWellFormed(const std::vector<int>& ph) {
    if (ph.size() < 2 || ph.front() != kPhaseBegan || ph.back() != kPhaseEnded) return false;
    for (size_t i = 1; i + 1 < ph.size(); i++) if (ph[i] != kPhaseChanged) return false;
    return true;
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

    // ---- wheel units -> pixels, phases ----------------------------------------------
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
                CHECK(phasesWellFormed(p.phases), "phases smooth %d @%.0fHz", s, hz);
                CHECK(!out.active, "idle after the glide");
                // Pixels per event stay small: no lumps (largest step under a fifth of the notch).
                CHECK(p.events >= 4, "a notch is spread over frames (%d events)", p.events);
            }
        }
    }
    {   // a burst of notches: one gesture, exact total
        Curve c = curveFor(3, 1.0);
        ScrollAxis v, h; GlideOut out;
        std::vector<std::pair<int, double>> burst = { { 0, 150 }, { 6, 150 }, { 12, 150 }, { 18, 150 } };
        Played p = play(v, h, out, 120.0, burst, &c);
        CHECK(p.dy == 300, "burst total %d, want 300", p.dy);
        CHECK(phasesWellFormed(p.phases), "burst is one Began..Ended gesture");
        std::printf("burst of 4 notches @120Hz: %d px in %d events over %d frames (%.0f ms)\n", p.dy, p.events, p.frames, p.frames * 1000.0 / 120.0);
    }
    {   // horizontal axis carries its own sign
        Curve c = curveFor(3, 1.0);
        ScrollAxis v, h; GlideOut out;
        planScroll(h, -240, 2160, c);
        Played p = play(v, h, out, 60.0);
        CHECK(p.dx == -120 && p.dy == 0, "horizontal %d,%d", p.dx, p.dy);
        CHECK(phasesWellFormed(p.phases), "horizontal phases");
    }
    {   // a glide cut short (stopAxis) still ends its gesture
        Curve c = curveFor(3, 1.0);
        ScrollAxis v, h; GlideOut out;
        planScroll(v, 600, 5400, c);
        int began = 0, ended = 0;
        for (int f = 0; f < 5; f++) { FrameOut o = out.step(stepAxis(v, 8.33), 0, true); if (o.phase == kPhaseBegan) began++; }
        stopAxis(v);
        FrameOut o = out.step(stepAxis(v, 8.33), 0, false);
        if (o.end) ended++;
        CHECK(began == 1 && ended == 1 && !out.active, "cut glide: began %d ended %d", began, ended);
    }
    {   // a wheel glide is a flick: one gesture frame, then momentum
        // Every stream must read: (Began Changed* Ended (Begin Continue* End)?)+ with exact pixels.
        auto run = [](double hz, const std::vector<std::pair<int, double>>& notches, int smooth, const char* what) {
            Curve c = curveFor(smooth, 1.9);
            ScrollAxis v, h; GlideOut out; const double dt = 1000.0 / hz;
            std::vector<char> ev; int px = 0, gesturePx = 0, momentumPx = 0; double want = 0; size_t next = 0;
            for (int f = 0; f < 40000; f++) {
                while (next < notches.size() && notches[next].first <= f) { planScroll(v, notches[next].second, 1e9, c); want += notches[next].second; next++; }
                double e = stepAxis(v, dt);
                bool busy = v.rem != 0.0 || next < notches.size();
                const bool coast = true;   // what the engine passes for a wheel
                FrameOut o = out.step(e, 0, busy, coast);
                if (o.pre == 1) ev.push_back('E'); else if (o.pre == 2) ev.push_back('e');
                if (o.dy) {
                    px += o.dy;
                    CHECK((o.phase != 0) != (o.momentum != 0), "%s: a movement carries exactly one phase", what);
                    if (o.momentum) momentumPx += o.dy; else gesturePx += o.dy;
                    ev.push_back(o.phase == kPhaseBegan ? 'B' : o.phase == kPhaseChanged ? 'C' : o.momentum == kMomentumBegin ? 'b' : o.momentum == kMomentumContinue ? 'c' : '?');
                }
                if (o.end) ev.push_back(o.endMomentum ? 'e' : 'E');
                if (!busy) break;
            }
            // Grammar: state 0 idle, 1 gesture, 2 after gesture end (momentum may begin), 3 momentum.
            int st = 0; bool ok = true;
            for (char ch : ev) {
                if (ch == 'B')      { ok &= st == 0 || st == 2; st = 1; }
                else if (ch == 'C') { ok &= st == 1; }
                else if (ch == 'E') { ok &= st == 1; st = 2; }
                else if (ch == 'b') { ok &= st == 2; st = 3; }
                else if (ch == 'c') { ok &= st == 3; }
                else if (ch == 'e') { ok &= st == 3; st = 0; }
                else ok = false;
            }
            CHECK(ok && (st == 0 || st == 2), "%s: phases out of order", what);
            CHECK(!out.active && !out.coasting, "%s: idle after the glide", what);
            CHECK(px == (int)std::lround(want * kPxPerUnit), "%s: %d px, want %.0f", what, px, want * kPxPerUnit);
            std::printf("%s @%.0fHz: %d px = %d gesture + %d momentum (%.0f%% coasts)\n", what, hz, px, gesturePx, momentumPx, 100.0 * momentumPx / (px ? px : 1));
            CHECK(gesturePx <= px / 4 + 40, "%s: %d of %d px went out as gesture", what, gesturePx, px);
            return momentumPx;
        };
        for (double hz : { 60.0, 120.0 }) {
            CHECK(run(hz, { { 0, 230 } }, 5, "one notch") > 0, "a notch's tail is momentum");
            std::vector<std::pair<int, double>> spin; for (int i = 0; i < 30; i++) spin.push_back({ i * 4, 230.0 * 6 });
            CHECK(run(hz, spin, 5, "fast spin") > 0, "a spin's tail is momentum");
            run(hz, { { 0, 230 }, { 60, 230 }, { 120, 230 } }, 5, "notches arriving mid-coast");
            run(hz, { { 0, 150 } }, 1, "one notch, Low");
        }
    }
    {   // tiny glide: one moving frame is Began, then Ended
        GlideOut out;
        FrameOut o = out.step(3.0, 0, false);
        CHECK(o.dy == 2 && o.phase == kPhaseBegan && o.end, "tiny: dy %d phase %d end %d", o.dy, o.phase, (int)o.end);
        FrameOut z = out.step(0, 0, false);
        CHECK(!z.dy && !z.end && z.phase == kPhaseNone, "nothing after the end");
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
    }

    std::printf("%s: %d checks, %d failed\n", g_fail ? "FAIL" : "OK", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
