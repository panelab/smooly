// physics.h: smooly's scroll physics, free of Win32 so tests/physics_test.cpp can
// drive it on any machine. smooth.cpp owns the threads and the emission; everything
// that decides how far and how fast a glide moves lives here.
#pragma once
#include <cmath>

// One scroll axis in flight.
struct ScrollAxis {
    double rem    = 0.0;   // distance still owed (wheel units, signed)
    double vel    = 0.0;   // current payout velocity (units/ms, signed, matches rem)
    double cruise = 0.0;   // distance (magnitude) still to pay before drag takes over
    double a = 0.0, b = 1.0, vs = 0.0;   // this axis's active drag parameters
};

// The shape of a glide: how long a notch cruises and the drag curve v' = -a·v^b that
// then brings it to a stop below speed vs.
struct Curve { double baseMs, a, b, vs; };

// ---- scroll physics: the Mac Mouse Fix "HybridCurve" model ------------------
// A notch first CRUISES at a constant speed (a linear "base curve"), then hands off
// to a physical DRAG curve v'(t) = -a·v(t)^b that decays to a stop. The cruise gives
// an immediate, controlled response; the drag tail is what makes the glide read as
// real momentum rather than a timed animation landing on a mark.
//
// Constants come from Mac Mouse Fix's ScrollConfig.swift (px/s), converted to smooly's
// units/ms (120 wheel units = one notch, ~2 units per pixel):
//        a_ms = a_px · 500^(b-1) / 1000        v_ms = v_px · 0.002
// e.g. MMF's most-used pair (dragCoefficient 15, dragExponent 1.05) -> a_ms 0.0205.
//   index: 0 Off · 1 Low · 2 Medium · 3 High · 4 Very High · 5 Buttery
static const double kBaseMsBySmoothness[6] = { 0.0, 90.0,   140.0,  190.0,  220.0,   260.0   };
static const double kDragExp[6]            = { 1.0, 1.05,   1.05,   1.00,   0.90,    0.70    };
static const double kDragCoef[6]           = { 0.0, 0.0205, 0.0205, 0.0170, 0.01343, 0.00620 };
// Speed below which the curve counts as stopped (units/ms). A sub-linear exponent
// decays very slowly at the tail, so the gentler levels need this floor to settle.
static const double kDragStop[6]           = { 0.0, 0.15,   0.10,   0.06,   0.06,    0.06    };

// Drag-to-scroll (pan/grab) uses the same machinery with a much heavier drag, so the
// content stays glued to the hand instead of floating behind it.
static const double kDragPanA  = 0.08;
static const double kDragPanB  = 1.0;
static const double kDragPanVs = 0.30;

// The curve for a smoothness preset (1..5), stretched by `glide` (1.0 = as tuned):
// a longer glide cruises longer and decays more slowly, a shorter one the reverse.
inline Curve curveFor(int smoothness, double glide = 1.0) {
    int s = (smoothness >= 1 && smoothness <= 5) ? smoothness : 3;
    if (glide < 0.25) glide = 0.25; else if (glide > 4.0) glide = 4.0;
    return { kBaseMsBySmoothness[s] * glide, kDragCoef[s] / glide, kDragExp[s], kDragStop[s] };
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

// Add scroll distance to an axis and (re)plan its hybrid curve. The cruise speed never
// drops below what the axis is already doing, so a burst of notches reads as one
// continuously accelerating motion instead of restarting; and the cruise/drag split is
// sized so the two phases together land exactly on `rem`.
inline void planScroll(ScrollAxis& ax, double dist, double cap, const Curve& c) {
    if ((dist > 0 && ax.rem < 0) || (dist < 0 && ax.rem > 0)) { ax.rem = 0; ax.vel = 0; ax.cruise = 0; }  // crisp reversal
    ax.rem += dist;
    if (ax.rem >  cap) ax.rem =  cap;
    if (ax.rem < -cap) ax.rem = -cap;
    ax.a = c.a; ax.b = c.b; ax.vs = c.vs;

    double D = std::fabs(ax.rem);
    if (D <= 0.0) { ax.vel = 0; ax.cruise = 0; return; }

    double v = D / c.baseMs, cur = std::fabs(ax.vel);
    if (v < cur) v = cur;                       // never decelerate on a fresh notch

    double dd = dragDistance(v, ax.a, ax.b, ax.vs);
    if (dd >= D) {                              // the tail alone would overshoot: enter slower
        v = dragSpeedForDistance(D, ax.a, ax.b, ax.vs);
        ax.cruise = 0.0;
    } else {
        ax.cruise = D - dd;                     // cruise pays the rest, then drag decelerates
    }
    ax.vel = (ax.rem > 0) ? v : -v;
}

// Release momentum: hand the release velocity straight to a drag curve and let the
// physics decide how far it coasts. Returns false when too slow to coast at all.
inline bool planInertia(ScrollAxis& ax, double vel, double cap, double minVel) {
    if (vel > -minVel && vel < minVel) return false;
    ax.a = kDragPanA; ax.b = kDragPanB; ax.vs = kDragPanVs;
    ax.cruise = 0.0;
    double d = dragDistance(std::fabs(vel), ax.a, ax.b, ax.vs);
    if (d > cap) d = cap;
    ax.rem = (vel > 0) ? d : -d;
    ax.vel = vel;
    return true;
}

// Advance an axis by dtMs and return the distance to emit this frame. Spends what's
// left of the cruise first, then integrates the drag ODE over the rest of the frame.
// Integrating per frame (rather than evaluating a closed-form d(t)) is what lets a
// new notch re-plan mid-glide without reconstructing a start-of-animation pose.
inline double stepAxis(ScrollAxis& ax, double dtMs) {
    if (ax.rem == 0.0) { ax.vel = 0.0; ax.cruise = 0.0; return 0.0; }
    const double sgn = ax.rem > 0.0 ? 1.0 : -1.0;
    double v = std::fabs(ax.vel), left = dtMs, move = 0.0;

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

inline void stopAxis(ScrollAxis& ax) { ax.rem = ax.vel = ax.cruise = 0.0; }

// Acceleration: a per-axis counter rises with each notch (weighted by its share of a
// notch, so hi-res wheels count fairly) and decays over time; the boost ramps in once
// several notches arrive close together, so a single quick flick doesn't overshoot.
inline double accelBoost(double& burst, double intervalMs, double notch,
                         double amount, double rampNotches, double decayPerSec) {
    if (amount <= 0.0) return 1.0;
    double dtSec = intervalMs / 1000.0; if (dtSec > 5.0) dtSec = 5.0;
    burst = burst * std::exp(-decayPerSec * dtSec) + notch;
    if (rampNotches < 1.5) rampNotches = 1.5;
    double ramp = (burst - 1.0) / (rampNotches - 1.0);
    if (ramp < 0) ramp = 0; else if (ramp > 1) ramp = 1;
    return 1.0 + amount * ramp;
}

// ---- custom pointer curve ---------------------------------------------------------
// Gain applied to a move of `vel` counts/ms: `sens` at rest, rising by `accel` per
// count/ms past `offset`, never above max(cap, sens).
inline double curveGain(double vel, double sens, double accel, double cap, double offset) {
    double g = sens * (1.0 + accel * (vel > offset ? vel - offset : 0.0));
    double top = cap > sens ? cap : sens;
    return g > top ? top : g;
}
