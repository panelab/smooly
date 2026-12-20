// physics_test.cpp: headless checks for physics.h. No Win32, so it builds anywhere:
//   g++ -std=c++17 -O2 tests/physics_test.cpp -o physics_test && ./physics_test
// It drives the same plan/step calls the animation thread makes, at real frame rates,
// with the same integer emission (sub-unit remainders carried) the app uses, and prints
// the message-rate table quoted in the README.
#include "../src/core/physics.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { std::printf("FAIL %s:%d  ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); g_fail++; } } while (0)

struct Run { int total = 0, messages = 0; double ms = 0; std::vector<int> emitted; };

// Play an axis to rest at `hz`, emitting whole wheel units like EmitWheel does.
static Run play(ScrollAxis& ax, double hz, double maxMs = 5000) {
    Run r; double acc = 0, dt = 1000.0 / hz;
    while (ax.rem != 0.0 && r.ms < maxMs) {
        acc += stepAxis(ax, dt);
        int w = ax.rem ? frameUnits(acc) : (int)std::lround(acc); acc -= w;
        if (w) { r.total += w; r.messages++; r.emitted.push_back(w); }
        r.ms += dt;
    }
    return r;
}

int main() {
    const double rates[3] = { 60, 120, 144 };
    std::printf("One notch (150 units), message count and glide length per smoothness:\n");
    std::printf("  %-10s %8s %8s %8s   %s\n", "smoothness", "60 Hz", "120 Hz", "144 Hz", "glide at 120 Hz");
    static const char* names[6] = { "Off", "Low", "Medium", "High", "Very High", "Buttery" };
    for (int s = 1; s <= 5; s++) {
        int msgs[3] = {}; double ms120 = 0;
        for (int i = 0; i < 3; i++) {
            ScrollAxis ax;
            planScroll(ax, 150.0, 150.0 * 9, curveFor(s));
            Run r = play(ax, rates[i]);
            msgs[i] = r.messages;
            if (i == 1) ms120 = r.ms;
            CHECK(std::abs(r.total - 150) <= 1, "smoothness %d at %.0f Hz: total %d, want 150", s, rates[i], r.total);
            // No lump at the end: the last message may not exceed the largest of the
            // previous three by more than one unit (the bug was ...+2, +1, +2, +1, +5).
            size_t n = r.emitted.size();
            if (n >= 4) {
                int last = std::abs(r.emitted[n - 1]), prev = 0;
                for (size_t k = n - 4; k < n - 1; k++) if (std::abs(r.emitted[k]) > prev) prev = std::abs(r.emitted[k]);
                CHECK(last <= prev + 1, "smoothness %d at %.0f Hz: final message %d after %d (end jump)", s, rates[i], last, prev);
            }
        }
        std::printf("  %-10s %8d %8d %8d   %.0f ms\n", names[s], msgs[0], msgs[1], msgs[2], ms120);
    }

    // Compare one notch with the same input delivered in eight high-resolution
    // packets before the first frame. Check fractional motion and integer output
    // through a late frame, including the longest and shortest slider settings.
    for (double hz : {60., 90., 120., 144., 165., 240.}) {
        for (double glide : {.4, 1., 2.5}) {
            double previous = 0;
            for (int s = 1; s <= 5; ++s) {
                ScrollAxis one, split;
                const Curve c = curveFor(s, glide);
                planScroll(one, 150, 1500, c);
                for (int i = 0; i < 8; ++i) planScroll(split, -18.75, 1500, c);
                double elapsed = 0, distance = 0;
                int emitted = 0;
                for (int f = 0; f < 500 && one.rem; ++f) {
                    const double dt = f == 5 ? 31. : 1000. / hz;
                    const double step = stepAxis(one, dt);
                    CHECK(std::fabs(step + stepAxis(split, dt)) < 1e-8, "packet-dependent glide");
                    CHECK(step >= 0 && one.rem >= 0, "reversed in a coast");
                    if (!f) CHECK(step > 0, "missed first frame");
                    distance += step;
                    elapsed += dt;
                    const double owed = distance - emitted;
                    emitted += one.rem ? frameUnits(owed) : (int)std::lround(owed);
                    CHECK(std::fabs(emitted - distance) <= .500001, "frame rounding drift");
                }
                CHECK(emitted == 150 && !one.rem && !split.rem, "wrong final distance");
                CHECK(elapsed >= previous, "higher smoothness ended sooner");
                previous = elapsed;
            }
        }
    }
    CHECK(!frameUnits(.5) && !frameUnits(-.5), "half-unit oscillation");

    // Eight evenly spaced turns per second. Check the velocity envelope
    // after the first second, separately from integer pixel quantization. Mac Mouse
    // Fix's curve pulses a little with each notch (about 10% of the 1.2 units/ms mean).
    {
        ScrollAxis ax;
        double low = 1e9, high = 0;
        for (int i = 0; i < 24; ++i) {
            const double before = ax.vel;
            planScroll(ax, 150, 1500, curveFor(3));
            if (i) CHECK(std::fabs(ax.vel - before) < 1e-9, "velocity step on retarget");
            for (int f = 0; f < 15; ++f) {
                stepAxis(ax, 1000. / 120);
                if (i >= 8) { low = std::min(low, ax.vel); high = std::max(high, ax.vel); }
            }
        }
        CHECK(high - low < .25, "steady reading speed varies by %.3f units/ms", high - low);
        stopAxis(ax);
        CHECK(stepAxis(ax, 16) == 0 && !ax.vel, "stopped wheel resumed");
    }
    {
        ScrollAxis ax;
        planScroll(ax, 150, 1500, curveFor(3, 2.5));
        CHECK(stepAxis(ax, 40) > 18, "long glide starts too slowly");
        planInertia(ax, -2, 4000, 1.2);
        CHECK(stepAxis(ax, 8) < 0, "wheel tail leaked into release inertia");
    }

    {   // a steady spin (10 notches/s for 1 s, smoothness High, 120 Hz): every unit lands,
        // and the speed changes smoothly frame to frame instead of jumping at each notch
        ScrollAxis ax; double acc = 0, prevMove = -1, maxJump = 0; int total = 0;
        const double dt = 1000.0 / 120;
        int frame = 0;
        for (int n = 0; n < 10; n++) {
            planScroll(ax, 150.0, 150.0 * 9, curveFor(3));
            for (double t = 0; t + 1e-9 < 100.0; t += dt, frame++) {
                double m = stepAxis(ax, dt);
                if (frame > 24 && prevMove >= 0) maxJump = std::max(maxJump, std::fabs(m - prevMove));   // past the start
                prevMove = m;
                acc += m; int w = (int)acc; acc -= w; total += w;
            }
        }
        Run tail = play(ax, 120);
        total += tail.total;
        std::printf("steady spin: largest frame-to-frame change in distance %.2f units\n", maxJump);
        CHECK(std::abs(total - 1500) <= 1, "spin: total %d, want 1500", total);
        CHECK(maxJump < 2.5, "spin: speed jumps %.2f units between frames", maxJump);
    }

    {   // a burst of five notches 40 ms apart lands on the sum
        ScrollAxis ax; Run r; double acc = 0; const double dt = 1000.0 / 120;
        for (int n = 0; n < 5; n++) {
            planScroll(ax, 150.0, 150.0 * 9, curveFor(3));
            for (double t = 0; t < 40; t += dt) { acc += stepAxis(ax, dt); int w = (int)acc; acc -= w; r.total += w; }
        }
        Run tail = play(ax, 120);
        int total = r.total + tail.total;
        CHECK(std::abs(total - 750) <= 2, "burst: total %d, want 750", total);
    }
    {   // a reversal drops what was owed instead of eating into it
        ScrollAxis ax;
        planScroll(ax, 450.0, 1350.0, curveFor(3));
        stepAxis(ax, 8.3);
        planScroll(ax, -150.0, 1350.0, curveFor(3));
        CHECK(ax.rem == -150.0, "reversal: rem %.1f, want -150", ax.rem);
    }
    {   // the backlog cap holds
        ScrollAxis ax;
        for (int i = 0; i < 30; i++) planScroll(ax, 150.0, 150.0 * 9, curveFor(3));
        CHECK(ax.rem <= 150.0 * 9 + 1e-9, "cap: rem %.1f over 1350", ax.rem);
    }
    {   // release inertia coasts exactly the drag distance of its speed
        ScrollAxis ax;
        bool on = planInertia(ax, 3.0, 4000.0, 1.2);
        double want = dragDistance(3.0, kInertiaA, 1.0, kInertiaVs);
        Run r = play(ax, 120);
        CHECK(on, "inertia didn't start at 3 units/ms");
        CHECK(std::abs(r.total - want) <= 1.0, "inertia: total %d, want %.1f", r.total, want);
        ScrollAxis slow;
        CHECK(!planInertia(slow, 0.5, 4000.0, 1.2), "inertia started below the minimum speed");
    }
    {   // the closed-form drag pieces agree with each other
        for (double b : { 0.7, 0.9, 1.0, 1.05, 2.0 }) {
            double a = 0.02, v0 = 2.5, t = 37.0;
            double v1 = dragVelAfter(v0, a, b, t);
            double d = dragDistance(v0, a, b, v1);
            double back = dragSpeedForDistance(d, a, b, v1);
            CHECK(std::fabs(back - v0) < 1e-6, "drag b=%.2f: speed-for-distance %.6f, want %.6f", b, back, v0);
        }
    }
    {   // the High curve: one 90 px notch cruises, then drags out in about 0.4 s
        ScrollAxis ax;
        planScroll(ax, 180.0, 1800.0, curveFor(3));
        Run r = play(ax, 120);
        CHECK(std::abs(r.total - 180) <= 1, "High notch: total %d, want 180", r.total);
        CHECK(r.ms > 300 && r.ms < 480, "High notch glide %.0f ms, want about 380", r.ms);
        Run lo, hi; ScrollAxis a1, a2;
        planScroll(a1, 180.0, 1800.0, curveFor(3, 0.5)); lo = play(a1, 120);
        planScroll(a2, 180.0, 1800.0, curveFor(3, 2.0)); hi = play(a2, 120);
        CHECK(lo.ms < r.ms && r.ms < hi.ms, "glide doesn't scale the coast: %.0f / %.0f / %.0f", lo.ms, r.ms, hi.ms);
    }
    {   // acceleration: reading pace is 1x, the boost follows the tick rate up to 1 + amount
        WheelAccel w;
        CHECK(wheelBoost(w, 1e9, 1.0, 1.0) == 1.0, "a lone notch was boosted");
        double b = 1;
        for (int i = 0; i < 6; i++) b = wheelBoost(w, 200, 1.0, 1.0);
        CHECK(b == 1.0, "5 notches/s boosted to %.2f", b);
        WheelAccel f;
        for (int i = 0; i < 20; i++) b = wheelBoost(f, 15, 1.0, 1.0);
        CHECK(std::fabs(b - 2.0) < 0.02, "a 66 notches/s spin reached %.2f, want 2.0", b);
        WheelAccel m;
        double mid = 1;
        for (int i = 0; i < 20; i++) mid = wheelBoost(m, 40, 1.0, 1.0);
        CHECK(mid > 1.2 && mid < 1.5, "25 notches/s boosted to %.2f", mid);
        WheelAccel off;
        for (int i = 0; i < 20; i++) b = wheelBoost(off, 15, 1.0, 0.0);
        CHECK(b == 1.0, "acceleration off still boosted to %.2f", b);
        // Hi-res wheels report fractions of a notch: the rate is the same spin.
        WheelAccel hr;
        for (int i = 0; i < 160; i++) b = wheelBoost(hr, 15.0 / 8, 1.0 / 8, 1.0);
        CHECK(std::fabs(b - 2.0) < 0.02, "hi-res spin reached %.2f, want 2.0", b);
    }
    {   // fast scroll: quick swipes in a row go further from the third one, 1.33x then 2x
        WheelAccel w;
        auto swipe = [&](double gapMs) {   // 4 notches 50 ms apart (20/s), after a gap
            double b = wheelBoost(w, gapMs, 1.0, 1.0);
            for (int i = 0; i < 3; i++) b = wheelBoost(w, 50, 1.0, 1.0);
            return b;
        };
        const double s1 = swipe(1e9), s2 = swipe(400), s3 = swipe(400), s4 = swipe(400);
        CHECK(std::fabs(s2 - s1) < 1e-9, "the second swipe sped up: %.2f vs %.2f", s2, s1);
        CHECK(std::fabs(s3 / s1 - 1.33) < 0.01, "third swipe x%.2f, want 1.33", s3 / s1);
        CHECK(std::fabs(s4 / s1 - 2.0) < 0.02, "fourth swipe x%.2f, want 2.0", s4 / s1);
        const double after = swipe(900);
        CHECK(std::fabs(after - s1) < 1e-9, "a pause didn't end fast scroll: %.2f", after);
    }
    {   // pointer curve: flat below the offset, rising after it, capped, never below sensitivity
        CHECK(curveGain(0.5, 1.0, 0.08, 3.0, 2.0) == 1.0, "curve boosted a slow hand");
        double prev = 0.0; bool mono = true;
        for (double v = 0; v <= 100; v += 0.5) { double g = curveGain(v, 1.0, 0.08, 3.0, 2.0); if (g < prev) mono = false; prev = g; }
        CHECK(mono, "curve gain falls somewhere as speed rises");
        CHECK(std::fabs(curveGain(1000.0, 1.0, 0.08, 3.0, 2.0) - 3.0) < 1e-9, "curve cap not respected");
        CHECK(curveGain(1000.0, 2.5, 0.08, 1.5, 2.0) == 2.5, "a cap below sensitivity slowed the pointer");
        CHECK(curveGain(50.0, 1.0, 0.0, 3.0, 2.0) == 1.0, "acceleration 0 still boosted");
    }
    {   // RateVel2D: consistent release velocity across 1–8 kHz polling rates, and pause drops coast
        double v1k = 0.0;
        for (double hz : { 1000.0, 2000.0, 4000.0, 8000.0 }) {
            RateVel2D rv;
            const double dt = 1000.0 / hz;
            const double targetVx = 1.5, targetVy = -4.0;   // units/ms
            rv.begin(0.0);
            double t = 0.0;
            for (int i = 1; i <= (int)(80.0 / dt); i++) {
                t = i * dt;
                rv.feed(targetVx * dt, targetVy * dt, t);
            }
            if (hz == 1000.0) v1k = rv.vy;
            CHECK(std::fabs(rv.vy - targetVy) < 0.05, "RateVel2D @%.0f Hz vy=%.3f, want %.3f", hz, rv.vy, targetVy);
            CHECK(std::fabs(rv.vx - targetVx) < 0.05, "RateVel2D @%.0f Hz vx=%.3f, want %.3f", hz, rv.vx, targetVx);
            CHECK(std::fabs(rv.vy - v1k) < 0.05, "RateVel2D @%.0f Hz diverges from 1 kHz (%.3f vs %.3f)", hz, rv.vy, v1k);
            CHECK(rv.movingAt(t + 10.0, 40.0), "RateVel2D @%.0f Hz: moving right after flick", hz);
            CHECK(!rv.movingAt(t + 50.0, 40.0), "RateVel2D @%.0f Hz: still moving after 50 ms pause", hz);
        }
    }
    {   // RateSpeed: polling-rate-independent pointer speed across 1–8 kHz + bursts + idle gap reset
        double s1k = 0.0;
        for (double hz : { 1000.0, 2000.0, 4000.0, 8000.0 }) {
            RateSpeed rs;
            const double dt = 1000.0 / hz;
            const double target = 8.0;   // counts/ms
            double t = 0.0, last = 0.0;
            for (int i = 0; i <= (int)(80.0 / dt); i++) {
                t = i * dt;
                last = rs.feed(target * dt, 0.0, t);
            }
            if (hz == 1000.0) s1k = last;
            CHECK(std::fabs(last - target) < 0.05, "RateSpeed @%.0f Hz=%.3f, want %.3f", hz, last, target);
            CHECK(std::fabs(last - s1k) < 0.05, "RateSpeed @%.0f Hz diverges from 1 kHz (%.3f vs %.3f)", hz, last, s1k);
            // After an idle gap (>80 ms), previous high speed does not bleed into a slow move.
            double afterGap = rs.feed(0.5, 0.0, t + 120.0);
            CHECK(afterGap < 0.2, "RateSpeed @%.0f Hz: high speed bled across idle gap (%.3f)", hz, afterGap);
        }
        // Bursting sub-0.5ms packets (e.g. 0.125 ms USB burst) does not spike speed.
        RateSpeed rs;
        double s = 0.0;
        for (int i = 0; i <= 160; i++) s = rs.feed(0.25, 0.0, i * 0.125);   // 2.0 counts/ms
        CHECK(std::fabs(s - 2.0) < 0.05, "RateSpeed burst=%.3f, want 2.0", s);
        rs.reset();
        CHECK(rs.lastT < 0.0 && rs.vel == 0.0, "RateSpeed reset clears state");
    }

    if (g_fail) { std::printf("\n%d check(s) failed\n", g_fail); return 1; }
    std::printf("\nall checks passed\n");
    return 0;
}
