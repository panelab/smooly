// Time-based easing for pointer effects (shake to locate). Header-only, no platform code.
#pragma once
#include <algorithm>
#include <cmath>

namespace smooly {

// CSS-style cubic-bezier(x1, y1, x2, y2) timing curve: maps progress t in [0, 1] to eased
// progress. x(s) is solved by Newton steps with a bisection fallback, so it is exact to
// 1e-6 and costs well under a microsecond.
struct CubicBezier {
    double x1, y1, x2, y2;
    static double bez(double a, double b, double s) {          // 1-D bezier with ends 0 and 1
        const double u = 1.0 - s;
        return 3.0 * u * u * s * a + 3.0 * u * s * s * b + s * s * s;
    }
    static double dbez(double a, double b, double s) {
        const double u = 1.0 - s;
        return 3.0 * u * u * a + 6.0 * u * s * (b - a) + 3.0 * s * s * (1.0 - b);
    }
    double operator()(double t) const {
        if (t <= 0.0) return 0.0;
        if (t >= 1.0) return 1.0;
        double s = t;
        for (int i = 0; i < 8; i++) {
            const double e = bez(x1, x2, s) - t, d = dbez(x1, x2, s);
            if (std::fabs(e) < 1e-7) return bez(y1, y2, s);
            if (std::fabs(d) < 1e-6) break;
            s = std::clamp(s - e / d, 0.0, 1.0);
        }
        double lo = 0.0, hi = 1.0; s = t;
        for (int i = 0; i < 40; i++) {
            const double x = bez(x1, x2, s);
            if (std::fabs(x - t) < 1e-7) break;
            (x < t ? lo : hi) = s;
            s = (lo + hi) * 0.5;
        }
        return bez(y1, y2, s);
    }
};

// Grow: quick start, soft landing (like macOS's shake). Shrink: moves the moment it starts
// and settles softly, so the pointer is visibly on its way back at once (a slow-in shrink
// read as hanging big, then snapping).
inline constexpr CubicBezier kShakeGrowCurve   { 0.16, 1.0, 0.3, 1.0 };
inline constexpr CubicBezier kShakeShrinkCurve { 0.25, 0.8, 0.3, 1.0 };
inline constexpr double kShakeGrowMs = 200.0, kShakeShrinkMs = 220.0;

// One eased value that can be retargeted at any moment: a new target starts a new curve
// from wherever the value is now, so turning around mid-way never jumps. The duration is
// scaled by how far the new leg goes compared with a full one (`span`), so a short leg
// doesn't crawl.
struct EasedValue {
    double from = 1.0, to = 1.0, startMs = 0.0, durMs = 0.0;
    const CubicBezier* curve = &kShakeGrowCurve;

    double at(double nowMs) const {
        if (durMs <= 0.0 || nowMs >= startMs + durMs) return to;
        const double t = std::max(0.0, (nowMs - startMs) / durMs);
        return from + (to - from) * (*curve)(t);
    }
    bool done(double nowMs) const { return durMs <= 0.0 || nowMs >= startMs + durMs; }
    // Head for `target`; no-op when already heading there.
    void retarget(double target, double nowMs, double fullMs, const CubicBezier& c, double span) {
        if (target == to) return;
        const double v = at(nowMs);
        const double frac = span > 0.0 ? std::clamp(std::fabs(target - v) / span, 0.35, 1.0) : 1.0;
        from = v; to = target; startMs = nowMs; durMs = fullMs * frac; curve = &c;
        if (std::fabs(target - v) < 1e-9) durMs = 0.0;
    }
    void reset(double v) { from = to = v; durMs = 0.0; }
};

}  // namespace smooly
