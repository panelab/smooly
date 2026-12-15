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
    double vt = 0.0, acc = 0.0;          // ramping up to speed vt at acc units/ms^2 (acc 0: no ramp)
};

// The shape of a glide: how long a notch cruises and the drag curve v' = -a·v^b that
// then brings it to a stop below speed vs.
struct Curve { double baseMs, a, b, vs; };

// ---- scroll physics: cruise, then drag ---------------------------------------
// A notch first CRUISES at a constant speed (a linear "base curve"), then hands off
// to a physical DRAG curve v'(t) = -a·v(t)^b that decays to a stop. The cruise gives
// an immediate, controlled response; the drag tail is what makes the glide read as
// real momentum rather than a timed animation landing on a mark.
//
// Each preset is two times, in ms: how long a notch cruises, and the friction time
// constant tau of the tail. smooly's tail is plain exponential friction (b = 1,
// v' = -v/tau, so a = 1/tau): after the cruise the speed falls by a factor e every tau
// ms until it drops under the stop speed. Longer presets cruise longer and coast on
// lighter friction. Units are smooly's own: 120 wheel units = one notch.
//   index:                                     0 Off  1 Low   2 Medium 3 High  4 Very High 5 Buttery
static const double kBaseMsBySmoothness[6] = { 0.0,   80.0,   120.0,   170.0,  210.0,      250.0  };
static const double kTauMs[6]              = { 1.0,   45.0,   60.0,    75.0,   100.0,      140.0  };
static const double kDragExp[6]            = { 1.0,   1.0,    1.0,     1.0,    1.0,        1.0    };
static const double kDragCoef[6]           = { 0.0,   1.0 / kTauMs[1], 1.0 / kTauMs[2], 1.0 / kTauMs[3], 1.0 / kTauMs[4], 1.0 / kTauMs[5] };
// Speed below which a glide counts as stopped (units/ms). Smoother presets settle later,
// so their last pixels arrive more gently.
static const double kDragStop[6]           = { 0.0,   0.15,   0.10,    0.06,   0.05,       0.04   };

// Drag-to-scroll (pan/grab) uses the same machinery with a much heavier drag, so the
// content stays glued to the hand instead of floating behind it.
static const double kDragPanA  = 0.08;
static const double kDragPanB  = 1.0;
static const double kDragPanVs = 0.30;
// Letting go mid-drag coasts on a far lighter drag (about a 300 ms decay, like a trackpad
// fling); the pan's own curve would stop it within a few frames.
static const double kInertiaA  = 1.0 / 300.0;
static const double kInertiaVs = 0.05;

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

// A notch that lands mid-glide speeds the glide up over this long instead of at once.
// Jumping straight to the new speed made a steady spin pulse: every notch kicked the
// speed up and the drag pulled it down again before the next one, a sawtooth the eye
// reads as stutter. Ramping keeps speed continuous (no velocity step, finite
// acceleration), the property Chromium's impulse scroll curves and UIKit's retargeted
// animations keep when a new target arrives. A glide starting from rest still jumps
// to speed on the first frame: that's what makes a notch feel instant.
static const double kRampMs = 36.0;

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
    ax.acc = 0.0; ax.vt = 0.0;
    if (D <= 0.0) { ax.vel = 0; ax.cruise = 0; return; }
    const double sg = ax.rem > 0 ? 1.0 : -1.0;

    double v = D / c.baseMs, cur = std::fabs(ax.vel);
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
    ax.a = kInertiaA; ax.b = 1.0; ax.vs = kInertiaVs;
    ax.cruise = 0.0; ax.acc = 0.0;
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

inline void stopAxis(ScrollAxis& ax) { ax.rem = ax.vel = ax.cruise = ax.acc = 0.0; }

static const double kAccelFastRate = 8.0;   // notches/s where fast-spin acceleration starts
static const double kAccelFastMax  = 2.5;   // its ceiling, times the Acceleration setting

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
    // Spinning faster goes further, the way a free-spinning wheel or macOS's own wheel
    // acceleration does: past kAccelFastRate notches/s the boost keeps growing with the
    // spin rate (in proportion, up to kAccelFastMax times). Reading-speed scrolling,
    // below that rate, is unchanged. The counter's steady state for a rate r is about
    // r/decay + 0.5, so the rate falls out of it without another timer.
    double rate = decayPerSec * (burst - 0.5);
    double fast = rate > kAccelFastRate ? rate / kAccelFastRate : 1.0;
    if (fast > kAccelFastMax) fast = kAccelFastMax;
    return 1.0 + amount * ramp * fast;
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
