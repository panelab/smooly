// Shake to locate: tells a quick back-and-forth wiggle of the mouse from ordinary movement.
// Header-only, no platform code: Windows feeds it screen pixels from its mouse hook, Linux
// raw device counts.
//
// It works on strokes, not on single reports. A mouse at 500-1000 Hz moves only a few
// pixels per report even in a brisk shake, so a per-report threshold (the old detector:
// 6 px a report) only ever saw violent shakes. Here every report adds to the stroke under
// way; a stroke ends when travel turns back by more than a little jitter, and it counts
// when it was long enough and quick enough. Enough counted strokes in a row on one axis
// make a shake. Both axes are watched, so a vertical or diagonal shake works as macOS's
// does, while drawing a slow line, dragging, or a single flick never does.
#pragma once
#include <cmath>

namespace smooly {

struct ShakeTuning {
    double strokePx;     // travel a stroke needs to count
    double strokeMs;     // and the most time it may take
    int    strokes;      // counted reversals in a row that make a shake
};
// Gentle, Normal, Hard (Config::shakeSens).
inline constexpr ShakeTuning kShakeTuning[3] = {
    { 24.0, 320.0, 2 },
    { 36.0, 260.0, 3 },
    { 64.0, 200.0, 4 },
};
inline constexpr double kShakeGapMs = 350.0;   // longer between counted reversals: start again

struct ShakeDetector {
    struct Axis {
        double stroke = 0.0;       // signed travel of the stroke under way
        double back = 0.0;         // travel against it since its far end (not yet a reversal)
        double start = 0.0, backStart = 0.0, last = 0.0;
        double lastRev = -1e18;
        int    count = 0;          // counted reversals in a row

        // True when this move makes a shake.
        bool feed(double d, double now, const ShakeTuning& t) {
            if (d == 0.0) return false;
            // A pause, or a stroke going on longer than a shake's: only its latest part can
            // be the first stroke of a shake. Without this, a shake started out of ordinary
            // movement had that movement's old start time, and its first stroke never counted.
            if (stroke == 0.0 || now - last > t.strokeMs) { stroke = d; back = 0.0; start = last = now; return false; }
            last = now;
            if ((d > 0.0) == (stroke > 0.0)) {         // onward: jitter against it is forgiven
                if (now - start > t.strokeMs) { stroke = d; start = now; }
                else stroke += back + d;
                back = 0.0;
                return false;
            }
            if (back == 0.0) backStart = now;
            back += d;
            const double hyst = std::fmax(3.0, t.strokePx * 0.25);
            if (std::fabs(back) < hyst) return false;
            // Turned back: the stroke that just ended counts if it was a brisk one.
            const bool brisk = std::fabs(stroke) >= t.strokePx && backStart - start <= t.strokeMs;
            stroke = back; back = 0.0; start = backStart;
            if (!brisk) { count = 0; return false; }
            if (now - lastRev > kShakeGapMs) count = 0;
            lastRev = now;
            return ++count >= t.strokes;
        }
    };
    Axis x, y;

    // One move of (dx, dy) at `now` (ms). `sens`: Config::shakeSens.
    bool feed(double dx, double dy, double now, int sens) {
        const ShakeTuning& t = kShakeTuning[sens < 0 || sens > 2 ? 1 : sens];
        const bool fx = x.feed(dx, now, t);
        const bool fy = y.feed(dy, now, t);
        return fx || fy;
    }
};

} // namespace smooly
