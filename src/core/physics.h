// physics.h: smooly's scroll physics, free of Win32 so tests/physics_test.cpp can
// drive it on any machine. The platform engines own pacing and event emission.
#pragma once
#include <cmath>

// Quantize accumulated motion to the nearest unit, retaining the signed
// fraction for the next frame. Leave exact half units pending until the final
// flush so a stationary axis cannot alternate between +1 and -1.
inline int frameUnits(double value) {
    const int whole = static_cast<int>(value);
    const double fraction = value - whole;
    return whole + (fraction > .5 ? 1 : fraction < -.5 ? -1 : 0);
}

// One scroll axis in flight.
struct ScrollAxis {
    bool   glide  = false; // a wheel glide (engines round its frames with frameUnits)
    double rem    = 0.0;   // distance still owed (wheel units, signed)
    double vel    = 0.0;   // current payout velocity (units/ms, signed, matches rem)
    double cruise = 0.0;   // distance (magnitude) still to pay before drag takes over
    double a = 0.0, b = 1.0, vs = 0.0;   // this axis's active drag parameters
    double vt = 0.0, acc = 0.0;          // ramping up to speed vt at acc units/ms^2 (acc 0: no ramp)
    double base = -1.0;  // speed before this frame's first plan (-1: none), so packets that
                         // arrive together plan exactly like one notch
};

// A hybrid curve: cruise at a constant speed, then a drag curve
// v' = -a·v^b decelerates the rest of the way, ending once the speed falls to vs.
// `wheel` marks a wheel glide (as opposed to drag-to-scroll).
struct Curve { double baseMs, a, b, vs; bool wheel = false; };

// Drag-to-scroll (pan/grab) uses the same machinery with a much heavier drag, so the
// content stays glued to the hand instead of floating behind it.
static const double kDragPanA  = 0.08;
static const double kDragPanB  = 1.0;
static const double kDragPanVs = 0.30;
// Letting go mid-drag coasts on a far lighter drag (about a 300 ms decay, like a trackpad
// fling); the pan's own curve would stop it within a few frames.
static const double kInertiaA  = 1.0 / 300.0;
static const double kInertiaVs = 0.05;

// The curve constants below are in pixels and seconds; smooly's units are wheel units
// and milliseconds, 2 units to the pixel (macOS, see mac_logic.h kPxPerUnit).
static const double kUnitsPerPx = 2.0;
inline Curve pxCurve(double baseMs, double coefficient, double exponent, double stopPxPerSec) {
    const double a = coefficient * std::pow(kUnitsPerPx, 1.0 - exponent) * std::pow(1000.0, exponent) / 1e6;
    return { baseMs, a, exponent, stopPxPerSec * kUnitsPerPx / 1000.0, true };
}

// Smoothness levels. High (the default): 220 ms cruise, drag 40·v^0.7, stop at 30 px/s.
// Low and Medium cruise shorter on a near-linear drag; Very High and Buttery coast longer.
// Glide scales the coast: above 100% the drag is lighter, below it heavier.
inline Curve curveFor(int smoothness, double glide = 1.0) {
    const int s = (smoothness >= 1 && smoothness <= 5) ? smoothness : 3;
    if (glide < 0.25) glide = 0.25; else if (glide > 4.0) glide = 4.0;
    static constexpr double base[] = { 0, 140, 145, 220, 250, 280 };
    static constexpr double coef[] = { 0, 15, 23, 40, 30, 22 };
    static constexpr double expo[] = { 0, 1.05, 1.0, 0.7, 0.7, 0.7 };
    static constexpr double stop[] = { 0, 50, 30, 30, 30, 20 };
    return pxCurve(base[s], coef[s] / glide, expo[s], stop[s]);
}

// Distance a drag curve v' = -a·v^b covers while decaying from v0 down to vs
// (the closed-form integral of the solved drag equation).
inline double dragDistance(double v0, double a, double b, double vs) {
    if (v0 <= vs || a <= 0.0) return 0.0;
    if (std::fabs(b - 1.0) < 1e-9) return (v0 - vs) / a;
    if (std::fabs(b - 2.0) < 1e-9) return std::log(v0 / vs) / a;
    double e = 2.0 - b;
    return (std::pow(v0, e) - std::pow(vs, e)) / (a * e);
}
// Speed after decaying for t ms from v0 (the solved drag equation).
inline double dragVelAfter(double v0, double a, double b, double t) {
    if (a <= 0.0 || v0 <= 0.0) return v0;
    if (std::fabs(b - 1.0) < 1e-9) return v0 * std::exp(-a * t);
    double e = 1.0 - b;
    double x = std::pow(v0, e) - a * e * t;
    if (e > 0.0 && x <= 0.0) return 0.0;      // sub-linear drag reaches zero in finite time
    return std::pow(x, 1.0 / e);
}

// Inverse: the entry speed whose drag curve covers exactly `d`.
inline double dragSpeedForDistance(double d, double a, double b, double vs) {
    if (d <= 0.0 || a <= 0.0) return vs;
    if (std::fabs(b - 1.0) < 1e-9) return vs + a * d;
    if (std::fabs(b - 2.0) < 1e-9) return vs * std::exp(a * d);
    double e = 2.0 - b;
    return std::pow(std::pow(vs, e) + a * e * d, 1.0 / e);
}

// Ramp used by the drag-pan path when new movement arrives mid-glide.
static const double kRampMs = 36.0;

// Add scroll distance to an axis and (re)plan its hybrid curve over everything still
// owed, on every tick. The cruise speed never drops below
// what the axis is already doing, and a mid-glide notch ramps up to the new speed over
// kRampMs instead of jumping, so a steady spin doesn't pulse.
inline void planScroll(ScrollAxis& ax, double dist, double cap, const Curve& c) {
    if ((dist > 0 && ax.rem < 0) || (dist < 0 && ax.rem > 0)) { ax = {}; }  // crisp reversal
    ax.rem += dist;
    if (ax.rem >  cap) ax.rem =  cap;
    if (ax.rem < -cap) ax.rem = -cap;
    ax.glide = c.wheel;
    ax.a = c.a; ax.b = c.b; ax.vs = c.vs;

    double D = std::fabs(ax.rem);
    ax.acc = 0.0; ax.vt = 0.0;
    if (D <= 0.0) { ax.vel = 0; ax.cruise = 0; return; }
    const double sg = ax.rem > 0 ? 1.0 : -1.0;

    if (ax.base < 0.0) ax.base = std::fabs(ax.vel);
    double v = D / c.baseMs, cur = ax.base;
    if (v < cur) v = cur;                       // never decelerate on a fresh notch

    double dd = dragDistance(v, ax.a, ax.b, ax.vs);
    if (dd >= D) {                              // the tail alone would overshoot: enter slower
        v = dragSpeedForDistance(D, ax.a, ax.b, ax.vs);
        ax.cruise = 0.0;
        // Mid-glide with plain friction: ramp up to the entry speed v that makes
        // ramp + tail land exactly on D. With b = 1 the tail covers (v - vs) / a, so
        // (cur + v) / 2 * T + (v - vs) / a = D is linear in v.
        if (cur > 0.0 && std::fabs(ax.b - 1.0) < 1e-9 && ax.a > 0.0) {
            const double T = kRampMs;
            const double vr = (D + ax.vs / ax.a - cur * T / 2.0) / (1.0 / ax.a + T / 2.0);
            if (vr > cur * 1.02) { ax.vt = vr; ax.acc = (vr - cur) / T; ax.vel = sg * cur; return; }
        }
    } else {
        ax.cruise = D - dd;                     // cruise pays the rest, then drag decelerates
        if (cur > 0.0 && v > cur * 1.02) {      // mid-glide: ramp up, and cruise for what the ramp didn't pay
            const double ramp = (cur + v) / 2.0 * kRampMs;
            if (ramp <= ax.cruise) {
                ax.cruise -= ramp;
                ax.vt = v; ax.acc = (v - cur) / kRampMs; ax.vel = sg * cur;
                return;
            }
        }
    }
    ax.vel = sg * v;
}

// Release momentum: hand the release velocity straight to a drag curve and let the
// physics decide how far it coasts. Returns false when too slow to coast at all.
inline bool planInertia(ScrollAxis& ax, double vel, double cap, double minVel) {
    if (vel > -minVel && vel < minVel) return false;
    ax.glide = false;
    ax.a = kInertiaA; ax.b = 1.0; ax.vs = kInertiaVs;
    ax.cruise = 0.0; ax.acc = 0.0;
    double d = dragDistance(std::fabs(vel), ax.a, ax.b, ax.vs);
    if (d > cap) d = cap;
    ax.rem = (vel > 0) ? d : -d;
    ax.vel = vel;
    return true;
}

// Advance one frame: spend what's left of the cruise, then integrate the drag over the
// rest of the frame. Per frame rather than closed-form d(t), so a new notch can re-plan
// mid-glide from the current speed.
inline double stepAxis(ScrollAxis& ax, double dtMs) {
    if (dtMs <= 0) return 0;
    ax.base = -1.0;
    if (ax.rem == 0.0) { ax.vel = 0.0; ax.cruise = 0.0; ax.acc = 0.0; return 0.0; }
    const double sgn = ax.rem > 0.0 ? 1.0 : -1.0;
    double v = std::fabs(ax.vel), left = dtMs, move = 0.0;

    if (ax.acc > 0.0) {                        // ramping up to vt at constant acceleration
        const double tr = (ax.vt - v) / ax.acc;
        if (tr <= 0.0) { v = ax.vt; ax.acc = 0.0; }
        else {
            const double t = left < tr ? left : tr;
            move += v * t + 0.5 * ax.acc * t * t;
            v += ax.acc * t; left -= t;
            if (t >= tr) { v = ax.vt; ax.acc = 0.0; }
        }
    }

    if (ax.cruise > 0.0 && v > 0.0) {          // base curve: constant speed
        double seg = v * left;
        if (seg >= ax.cruise) { seg = ax.cruise; left -= seg / v; }
        else                    left = 0.0;
        ax.cruise -= seg;
        move      += seg;
    }
    if (left > 0.0 && v > 0.0) {               // drag curve: v' = -a·v^b, solved exactly
        // Exact, not Euler: a per-frame Euler step undershoots the planned tail, and the
        // shortfall used to be paid in one lump when the glide settled (a visible +4/+5
        // jump right after the motion had slowed to +1/+2).
        double vn = dragVelAfter(v, ax.a, ax.b, left);
        if (vn <= ax.vs) { move += dragDistance(v, ax.a, ax.b, ax.vs); v = 0.0; }   // stops inside this frame
        else             { move += dragDistance(v, ax.a, ax.b, vn);    v = vn;  }
    }

    double D = std::fabs(ax.rem);
    if (move >= D || v <= 0.0) {               // landed (or settled): pay the rest
        double m = ax.rem; ax.rem = 0.0; ax.vel = 0.0; ax.cruise = 0.0; return m;
    }
    ax.rem -= sgn * move;
    ax.vel  = sgn * v;
    if (std::fabs(ax.rem) < 0.5) {             // sub-unit dust: finish now
        double m = sgn * move + ax.rem; ax.rem = 0.0; ax.vel = 0.0; ax.cruise = 0.0; return m;
    }
    return sgn * move;
}

inline void stopAxis(ScrollAxis& ax) { ax = {}; }

// Wheel acceleration: distance per notch grows with the tick rate, and
// a run of quick swipes speeds up further ("fast scroll").
//   * Ticks closer than kConsecutiveMs belong to one swipe. Their rate (ticks/s, smoothed
//     with weight 0.5) sets the sensitivity: 1x up to 6.25 ticks/s, rising linearly to
//     1 + amount at 66.7 ticks/s (medium speed: 90 -> 180 px per tick, amount 1).
//   * A swipe is 2+ consecutive ticks. Swipes less than kSwipeGapMs apart whose ticks
//     came at 12/s or faster count up; from the third such swipe each one goes further:
//     1.33x, 2x, 3.4x ... (swipe threshold 2, speedup 1.33, exponent 7.5), capped at kFastMax.
static const double kConsecutiveMs = 160.0;
static const double kSwipeGapMs    = 600.0;
static const double kSwipeMinRate  = 12.0;
static const double kAccelEndRate  = 1000.0 / 15.0;
static const double kFastMax       = 6.0;

struct WheelAccel {
    double rate = 0;     // smoothed ticks/s within the current swipe
    double ticks = 0;    // notches in the current swipe
    double swipeRate = 0;// the last swipe's rate
    int    swipes = 0;   // consecutive swipes so far
};

inline double wheelBoost(WheelAccel& w, double intervalMs, double notch, double amount) {
    if (amount <= 0.0) { w = {}; return 1.0; }
    if (intervalMs > kConsecutiveMs) {                       // a new swipe starts
        const bool chained = w.ticks >= 2.0 && intervalMs <= kSwipeGapMs && w.swipeRate >= kSwipeMinRate;
        w.swipes = chained ? w.swipes + 1 : 0;
        w.ticks = notch; w.rate = 0;
    } else {
        const double inst = notch * 1000.0 / (intervalMs > 1.0 ? intervalMs : 1.0);
        w.rate = w.rate > 0 ? 0.5 * inst + 0.5 * w.rate : inst;
        w.ticks += notch;
        w.swipeRate = w.rate;
    }
    double x = (w.rate - 1000.0 / kConsecutiveMs) / (kAccelEndRate - 1000.0 / kConsecutiveMs);
    if (x < 0) x = 0; else if (x > 1) x = 1;
    double fast = 1.0;
    if (w.swipes >= 2) {
        const double c = 7.5, b = 1.1, a = 0.33 / (std::pow(b, c) - 1.0);
        fast = a * std::pow(b, (w.swipes - 1) * c) + 1.0 - a;
        if (fast > kFastMax) fast = kFastMax;
    }
    return (1.0 + amount * x) * fast;
}

// ---- custom pointer curve ---------------------------------------------------------
// Gain applied to a move of `vel` counts/ms: `sens` at rest, rising by `accel` per
// count/ms past `offset`, never above max(cap, sens).
inline double curveGain(double vel, double sens, double accel, double cap, double offset) {
    double g = sens * (1.0 + accel * (vel > offset ? vel - offset : 0.0));
    double top = cap > sens ? cap : sens;
    return g > top ? top : g;
}

// Rate-independent 2D velocity estimator (units/ms) for drag-scroll release momentum:
// accumulates deltas across >= 0.5 ms windows and applies time-constant EMA (tau = 2 ms),
// so 1..8 kHz polling rates produce consistent release speed instead of dropping sub-0.5 ms moves.
struct RateVel2D {
    double vx = 0.0, vy = 0.0, lastT = 0.0;
    double winT = 0.0, winX = 0.0, winY = 0.0;
    void begin(double nowMs) { vx = vy = winX = winY = 0.0; winT = lastT = nowMs; }
    void feed(double dx, double dy, double nowMs) {
        winX += dx; winY += dy;
        const double dt = nowMs - winT;
        if (dt >= 0.5 - 1e-6) {
            const double alpha = 1.0 - std::exp(-dt / 2.0);
            vx += alpha * (winX / dt - vx);
            vy += alpha * (winY / dt - vy);
            winX = winY = 0.0;
            winT = nowMs;
        }
        lastT = nowMs;
    }
    bool movingAt(double nowMs, double maxPauseMs = 40.0) const { return nowMs - lastT < maxPauseMs; }
};

// Rate-independent scalar pointer speed estimator (counts/ms) for the custom acceleration curve.
struct RateSpeed {
    double vel = 0.0, remX = 0.0, remY = 0.0;
    double lastT = -1.0, winT = -1.0, winDx = 0.0, winDy = 0.0;
    void reset() { vel = remX = remY = winDx = winDy = 0.0; lastT = winT = -1.0; }
    double feed(double dx, double dy, double nowMs) {
        if (lastT < 0.0 || nowMs - lastT > 80.0) {
            vel = 0.0; winDx = winDy = 0.0; winT = nowMs;
        } else {
            winDx += dx; winDy += dy;
            const double dt = nowMs - winT;
            if (dt >= 0.5 - 1e-6) {
                const double v = std::hypot(winDx, winDy) / dt;
                const double alpha = 1.0 - std::exp(-dt / 2.0);
                vel += alpha * (v - vel);
                winDx = winDy = 0.0;
                winT = nowMs;
            }
        }
        lastT = nowMs;
        return vel;
    }
};
