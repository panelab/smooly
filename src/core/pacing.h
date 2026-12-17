// pacing.h: frame pacing for the animation threads, free of any OS API so
// tests/pacing_test.cpp can drive it anywhere. The engine owns the clock (QPC ticks on
// Windows) and the waiting; this decides when the next frame is due.
#pragma once
#include <cmath>
#include <cstdint>

namespace smooly {

// The frame rate follows the screen under the cursor, kept inside this range: below 60
// a glide reads as steps, above 240 the extra events only cost the app repaints.
static const double kMinFrameHz = 60.0;
static const double kMaxFrameHz = 240.0;

// A refresh rate given as a fraction (DISPLAYCONFIG_RATIONAL on Windows): 59.94 Hz is
// 60000/1001, which the integer dmDisplayFrequency rounds to 59 or 60. 0 = unusable.
inline double rationalHz(uint32_t num, uint32_t den) {
    if (num == 0 || den == 0) return 0.0;
    return (double)num / (double)den;
}

// The rate to pace at: `hz` when it is a real rate, else `fallback`, clamped to the range.
inline double frameHz(double hz, double fallback) {
    if (!(hz > 1.0)) hz = fallback;
    if (hz < kMinFrameHz) hz = kMinFrameHz;
    if (hz > kMaxFrameHz) hz = kMaxFrameHz;
    return hz;
}

// The same inside the range [lo, hi] (Linux paces 30..500 Hz).
inline double frameHz(double hz, double fallback, double lo, double hi) {
    if (!(hz > 1.0)) hz = fallback;
    if (hz < lo) hz = lo;
    if (hz > hi) hz = hi;
    return hz;
}

// Absolute frame deadlines on a monotonic tick clock. Deadlines are kept as doubles so
// a fractional period (59.94 Hz on a 10 MHz clock is 166833.33 ticks) never drifts.
struct FramePacer {
    double period = 0.0;    // ticks per frame
    double due = 0.0;       // absolute deadline of the next frame; 0 = not anchored

    void setRate(double ticksPerSec, double hz) { period = ticksPerSec / hz; }
    bool anchored() const { return due != 0.0; }
    void reset() { due = 0.0; }
    // A frame ran at `now`: schedule the next one. The first frame anchors the schedule;
    // after a stall longer than a frame it re-anchors instead of firing a catch-up burst.
    void advance(int64_t now) {
        if (due == 0.0) { due = (double)now + period; return; }
        due += period;
        if (due < (double)now) due = (double)now + period;
    }
    // Ticks left until the next deadline (<= 0: due now).
    int64_t wait(int64_t now) const { return (int64_t)(due - (double)now); }
    // The clock reading to integrate the first frame of a glide from. A loop that wakes
    // from idle with motion queued renders one frame's worth right away instead of a
    // near-zero step that emits nothing and then waits out a whole period: every glide
    // starts on the wake, not one frame late.
    int64_t primedPrev(int64_t now) const { return now - (int64_t)(period + 0.5); }
};

// The Linux frame thread's schedule, on CLOCK_MONOTONIC nanoseconds: a FramePacer plus
// the park and wake rules, so tests/pacing_test.cpp can replay them. The thread sleeps on
// a timerfd armed (TFD_TIMER_ABSTIME) at deadline(); anything else that wakes it while
// frames run (the wake eventfd, a signal) waits again without moving the schedule.
struct FrameClock {
    FramePacer pace;
    int64_t prev = 0;           // when the last frame ran
    bool parked = true;         // no frame scheduled: the next one starts a glide

    void setHz(double hz) { pace.setRate(1e9, hz); }
    // A frame runs at `now`: the step to integrate, in ms. Waking from a park it is one
    // whole period, so a glide emits on the wake instead of a frame later. A stall counts
    // as at most 100 ms, never a jump.
    double begin(int64_t now) {
        const int64_t from = parked ? pace.primedPrev(now) : prev;
        prev = now;
        const double dt = (double)(now - from) / 1e6;
        return dt < 100.0 ? dt : 100.0;
    }
    // The tick wants the next frame: the absolute deadline to sleep until.
    int64_t next(int64_t now) {
        if (parked) { pace.reset(); parked = false; }
        pace.advance(now);
        return deadline();
    }
    // Rounded up: a timer armed at it never fires before the deadline.
    int64_t deadline() const { return (int64_t)std::ceil(pace.due); }
    // A wake at `now` runs the frame only once its deadline has passed.
    bool due(int64_t now) const { return parked || now >= deadline(); }
    void park() { parked = true; pace.reset(); }
};

// A CLOCK_MONOTONIC nanosecond count as a timespec's two fields (timerfd_settime).
inline void splitNs(int64_t ns, int64_t* sec, long* nsec) {
    if (ns < 0) ns = 0;
    *sec = ns / 1000000000;
    *nsec = (long)(ns % 1000000000);
}

// Throttle for redrawing a system cursor while it animates (the shake zoom). Each redraw
// builds a cursor image and calls SetSystemCursor, a few ms of work that also makes
// Windows swap the cursor shape. A 240 Hz zoom that redraws every frame for a 1 px change
// costs four times the work of 60 Hz for a step nobody can see. So: at most kRedrawHz
// redraws a second, and a size change under kMinStepPx waits unless it is the final size.
struct CursorRedraw {
    static constexpr double kRedrawHz = 60.0;
    static constexpr int kMinStepPx = 2;
    int px = -1, len = -1, ang = -1;    // last drawn: size, trail length, trail angle
    double atMs = -1e9;                 // when it was drawn

    // `settled`: the size has reached its target, so draw it exactly.
    bool want(int npx, int nlen, int nang, double nowMs, bool settled) const {
        if (npx == px && nlen == len && nang == ang) return false;
        if (nowMs - atMs < 1000.0 / kRedrawHz - 0.5) return false;   // 0.5 ms slack for a 60 Hz frame landing early
        const int step = npx > px ? npx - px : px - npx;
        if (nlen == len && nang == ang && step < kMinStepPx && !settled) return false;
        return true;
    }
    void drew(int npx, int nlen, int nang, double nowMs) { px = npx; len = nlen; ang = nang; atMs = nowMs; }
    void reset() { *this = CursorRedraw(); }
};

} // namespace smooly
