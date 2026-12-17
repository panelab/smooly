// pacing_test.cpp: headless checks for pacing.h, the frame pacing the Windows animation
// loop runs on. No OS API, so it builds anywhere:
//   g++ -std=c++17 -O2 tests/pacing_test.cpp -o pacing_test && ./pacing_test
// It replays the loop's frame schedule on a virtual 10 MHz clock (QueryPerformanceCounter's
// usual rate) with the same plan / step / integer emission the loop does.
#include "../src/core/pacing.h"
#include "../src/core/physics.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { std::printf("FAIL %s:%d  ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); g_fail++; } } while (0)

static const double kQpc = 10000000.0;

// A notch queued while the loop is parked, played to rest. `primed` is the new wake
// (integrate one period on the wake); otherwise the old one (prev = the wake time).
// Returns the tick of the first non-zero wheel event after the wake, and the total sent.
struct Glide { int64_t firstAt = -1; int total = 0; int frames = 0; };
static Glide playFromWake(double hz, bool primed) {
    ScrollAxis ax;
    planScroll(ax, 150.0, 150.0 * 9, curveFor(3));
    smooly::FramePacer pace; pace.setRate(kQpc, hz);
    const int64_t wake = 123456789;
    int64_t prev = primed ? pace.primedPrev(wake) : wake, cur = wake;
    double acc = 0.0;
    Glide g;
    while (ax.rem != 0.0 && g.frames < 10000) {
        double dtMs = (double)(cur - prev) * 1000.0 / kQpc;
        prev = cur;
        acc += stepAxis(ax, dtMs);
        int w = (int)acc; acc -= w;
        if (w) { if (g.firstAt < 0) g.firstAt = cur - wake; g.total += w; }
        pace.advance(cur);
        cur = (int64_t)std::ceil(pace.due);   // the timer fires on the deadline
        g.frames++;
    }
    g.total += (int)std::lround(acc);
    return g;
}

int main() {
    // A fractional refresh rate survives as a fraction.
    CHECK(std::fabs(smooly::rationalHz(60000, 1001) - 59.94006) < 1e-4, "59.94 Hz = %.6f", smooly::rationalHz(60000, 1001));
    CHECK(std::fabs(smooly::rationalHz(144000, 1000) - 144.0) < 1e-9, "144 Hz");
    CHECK(smooly::rationalHz(0, 1) == 0.0 && smooly::rationalHz(60, 0) == 0.0, "an empty rational is unusable");

    // Unusable rates fall back; real ones are clamped to the range.
    CHECK(smooly::frameHz(0.0, 120.0) == 120.0, "0 Hz falls back");
    CHECK(smooly::frameHz(1.0, 120.0) == 120.0, "1 Hz (hardware default) falls back");
    CHECK(smooly::frameHz(30.0, 120.0) == 60.0, "30 Hz clamps to 60");
    CHECK(smooly::frameHz(360.0, 120.0) == 240.0, "360 Hz clamps to 240");
    CHECK(smooly::frameHz(143.98, 120.0) == 143.98, "143.98 Hz kept exactly");

    // A fractional period accumulates without drift: after an hour of 59.94 Hz frames the
    // deadline is where the exact rate puts it. Whole-tick periods would be ~0.6 ms off.
    {
        smooly::FramePacer p; p.setRate(kQpc, smooly::rationalHz(60000, 1001));
        const int64_t t0 = 1000;
        p.advance(t0);
        const long n = 60L * 60L * 60L;   // about an hour of frames
        for (long i = 1; i < n; i++) p.advance((int64_t)p.due);
        const double exact = (double)t0 + (double)n * kQpc * 1001.0 / 60000.0;
        CHECK(std::fabs(p.due - exact) < 1.0, "drift after an hour: %.3f ticks", p.due - exact);
        const double whole = (double)t0 + (double)n * std::floor(kQpc * 1001.0 / 60000.0);
        CHECK(std::fabs(whole - exact) > 1000.0, "whole-tick periods would drift (%.0f ticks)", exact - whole);
    }

    // A stall longer than a frame re-anchors instead of firing a burst of late frames.
    {
        smooly::FramePacer p; p.setRate(kQpc, 120.0);
        p.advance(0);
        CHECK(std::fabs(p.due - kQpc / 120.0) < 1e-6, "first deadline one period out");
        p.advance(5000000);   // half a second late
        CHECK(std::fabs(p.due - (5000000 + kQpc / 120.0)) < 1e-6, "re-anchored after a stall: %.1f", p.due);
        CHECK(p.wait(5000000) > 0, "next frame is in the future");
        p.reset();
        CHECK(!p.anchored(), "reset unanchors");
    }

    // The first wheel event of a glide goes out on the wake. The old loop integrated a
    // near-zero step on the wake, sent nothing and waited a full period: every scroll
    // started one frame late. Both send the same total.
    for (double hz : { 60.0, 120.0, 144.0, 240.0 }) {
        Glide oldG = playFromWake(hz, false), newG = playFromWake(hz, true);
        const int64_t period = (int64_t)(kQpc / hz);
        CHECK(newG.firstAt == 0, "%.0f Hz: first event %lld ticks after the wake, want 0", hz, (long long)newG.firstAt);
        CHECK(oldG.firstAt >= period - 1, "%.0f Hz: old loop's first event at %lld (expected a period late)", hz, (long long)oldG.firstAt);
        CHECK(newG.total == 150 && oldG.total == 150, "%.0f Hz: total %d / %d, want 150", hz, newG.total, oldG.total);
        CHECK(newG.frames <= oldG.frames, "%.0f Hz: primed glide takes %d frames vs %d", hz, newG.frames, oldG.frames);
    }

    // The Linux frame clock: the first frame after a park integrates a whole period.
    {
        smooly::FrameClock c; c.setHz(120.0);
        const int64_t wake = 5000000000LL;
        CHECK(std::fabs(c.begin(wake) - 1000.0 / 120.0) < 1e-3, "first frame after a park: %.4f ms", c.begin(wake));
        c = smooly::FrameClock(); c.setHz(120.0);
        c.begin(wake);
        const int64_t d1 = c.next(wake);
        CHECK(d1 - wake == 8333334, "first deadline one period out, rounded up: %lld", (long long)(d1 - wake));
        CHECK(!c.due(d1 - 1) && c.due(d1), "due exactly at the deadline");
        CHECK(std::fabs(c.begin(d1) - 1000.0 / 120.0) < 1e-3, "a running frame integrates the time since the last");
        c.park();
        CHECK(c.due(0) && !c.pace.anchored(), "parked: any wake runs a frame");
    }

    // Spurious wakes and EINTR while frames run. The old loop ticked on any wake (a stray
    // eventfd write, a signal) and then advanced its deadline a period past the one it was
    // waiting for. A stray wake just after a frame ran a frame with dt about 0, and the frame
    // that was due never ran: the next step moved two periods' worth at once. The clock
    // ignores wakes before the deadline, so every frame lands on the exact schedule.
    for (double hz : { 59.94, 74.973, 120.0, 143.98, 240.0 }) {
        const double period = 1e9 / hz;
        // The old loop, transcribed, with a stray wake 0.2 ms after every 5th frame.
        double nextDue = 0, t = 1e9, prevT = 1e9; int oldDropped = 0, oldTiny = 0;
        for (int i = 0; t < 2e9; i++) {
            nextDue = nextDue == 0 ? t + period : nextDue + period;
            if (nextDue < t) nextDue = t + period;
            const double wake = (i % 5 == 4) ? t + 2e5 : nextDue;
            const double dt = wake - prevT;
            if (dt < period * 0.5) oldTiny++;
            if (dt > period * 1.5) oldDropped++;
            prevT = t = wake;
        }
        // The clock with the same stray wakes: each one is checked and waits again.
        smooly::FrameClock c; c.setHz(hz);
        int64_t now = 1000000000LL;
        c.begin(now); int64_t due = c.next(now);
        int frames = 1, late = 0, ignored = 0; int64_t maxOff = 0; double worstDt = 0;
        int64_t last = now;
        while (now < 2000000000LL) {
            if (frames % 5 == 4 && !c.due(last + 200000)) ignored++;   // the stray wake: not due, wait again
            now = due;                                                  // the timer fires on the deadline
            CHECK(c.due(now), "%.3f Hz: due on its deadline", hz);
            const double dt = c.begin(now);
            worstDt = std::max(worstDt, std::fabs(dt - period / 1e6));
            if ((double)(now - last) > period * 1.5) late++;
            const int64_t exact = 1000000000LL + (int64_t)std::ceil(period * frames);
            maxOff = std::max(maxOff, (int64_t)std::llabs(now - exact));
            last = now;
            due = c.next(now);
            frames++;
        }
        CHECK(late == 0, "%.3f Hz: %d late frames", hz, late);
        CHECK(ignored > 0, "%.3f Hz: stray wakes were ignored", hz);
        CHECK(worstDt < 1e-3, "%.3f Hz: every step is one period (worst off by %.6f ms)", hz, worstDt);
        CHECK(maxOff <= 1, "%.3f Hz: frames on the exact schedule (worst %lld ns)", hz, (long long)maxOff);
        CHECK(std::abs(frames - (int)std::lround(hz)) <= 1, "%.3f Hz: %d frames in a second", hz, frames);
        CHECK(oldTiny > 0 && oldDropped == oldTiny, "%.3f Hz: the old loop lost a frame per stray wake (%d of %d)", hz, oldDropped, oldTiny);
    }

    // A rate change mid-glide re-paces from the next frame, without a burst or a gap.
    {
        smooly::FrameClock c; c.setHz(60.0);
        int64_t now = 0; c.begin(now); now = c.next(now);
        c.begin(now); c.setHz(144.0);
        const int64_t d = c.next(now);
        CHECK(std::llabs(d - now - (int64_t)std::ceil(1e9 / 144.0)) <= 1, "next frame one 144 Hz period out: %lld", (long long)(d - now));
    }

    // splitNs for timerfd_settime.
    {
        int64_t sec; long nsec;
        smooly::splitNs(5123456789LL, &sec, &nsec);
        CHECK(sec == 5 && nsec == 123456789, "split %lld.%09ld", (long long)sec, nsec);
        smooly::splitNs(-5, &sec, &nsec);
        CHECK(sec == 0 && nsec == 0, "a negative time is now");
    }

    // Shake cursor redraws: at most 60 a second, and no 1 px steps until the size settles.
    {
        smooly::CursorRedraw r;
        CHECK(r.want(32, 0, 0, 0.0, false), "first draw always goes out");
        r.drew(32, 0, 0, 0.0);
        CHECK(!r.want(32, 0, 0, 100.0, false), "nothing changed: no redraw");
        CHECK(!r.want(40, 0, 0, 4.2, false), "240 Hz frame 4 ms later: too soon");
        CHECK(!r.want(40, 0, 0, 12.5, false), "120 Hz frame 8 ms later: too soon");
        CHECK(r.want(40, 0, 0, 16.4, false), "a 60 Hz frame that lands a little early still redraws");
        CHECK(!r.want(33, 0, 0, 50.0, false), "1 px growth waits");
        CHECK(r.want(33, 0, 0, 50.0, true), "1 px to the final size draws");
        CHECK(r.want(33, 6, 0, 50.0, false), "trail change draws even at the same size");
        CHECK(r.want(32, 0, 90, 50.0, false), "trail angle change draws");

        // A 300 ms grow from 32 to 96 px on a 240 Hz loop: about 18 redraws instead of
        // 72, and the last one is the exact final size.
        smooly::CursorRedraw g; int draws = 0, last = -1;
        for (int f = 0; f <= 72 + 24; f++) {
            const double t = f * 1000.0 / 240.0, k = std::min(1.0, t / 300.0);
            const int px = (int)(32 + 64 * k + 0.5);
            if (g.want(px, 0, 0, t, k >= 1.0)) { g.drew(px, 0, 0, t); draws++; last = px; }
        }
        CHECK(draws >= 15 && draws <= 22, "grow drew %d times, want about 18", draws);
        CHECK(last == 96, "grow ends at %d px, want 96", last);
        g.reset();
        CHECK(g.px == -1 && g.want(32, 0, 0, 0.0, false), "reset forgets the last draw");
    }

    if (g_fail) { std::printf("\n%d check(s) failed\n", g_fail); return 1; }
    std::printf("all checks passed\n");
    return 0;
}
