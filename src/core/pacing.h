// pacing.h: frame pacing for the animation threads, free of any OS API so
// tests/pacing_test.cpp can drive it anywhere. The engine owns the clock (QPC ticks on
// Windows) and the waiting; this decides when the next frame is due.
#pragma once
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

} // namespace smooly
