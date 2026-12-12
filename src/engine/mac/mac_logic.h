// mac_logic.h: the macOS engine's decisions that need no Apple API, kept apart so
// tests/mac can build and run them anywhere (no Apple headers in here).
//
//   GlideOut   one animation frame of physics output (wheel units) -> whole pixels and the
//              gesture scroll phase to stamp on the synthetic continuous scroll event
//   NotchOut   the same for "Scroll in whole notches" apps: whole line events only
//   FramePacer when each frame of a glide goes out, against the display's vsync
//   pickMap    which BtnMap a press belongs to
//   HoverCache when to ask again which window the pointer is over; rulePid: whose rules apply
//   gestSlot   which flick slot a Gesture drag lands in
//
// Sign conventions are macOS's own throughout: axis 1 positive = scroll up (content
// moves down), axis 2 positive = scroll left (content moves right).
#pragma once
#include <cmath>
#include <vector>
#include "config.h"

namespace smooly { namespace mac {

// Wheel units (120 = one notch, the unit physics.h works in) to pixels. The physics was
// tuned at ~2 units per pixel (see physics.h), so a native 120-unit notch is 60 px and the
// default Speed (150) is 75 px a notch.
static const double kPxPerUnit = 0.5;

// CGScrollPhase values (kCGScrollPhaseBegan / Changed / Ended); keycheck.cpp asserts them.
enum : int { kPhaseNone = 0, kPhaseBegan = 1, kPhaseChanged = 2, kPhaseEnded = 4 };

// CGMomentumScrollPhase values (kCGMomentumScrollPhaseBegin / Continue / End).
enum : int { kMomentumNone = 0, kMomentumBegin = 1, kMomentumContinue = 2, kMomentumEnd = 3 };

struct FrameOut {
    int  dy = 0, dx = 0;       // pixels to post this frame (0, 0 = no movement event)
    int  phase = kPhaseNone;   // gesture phase of the movement event, or
    int  momentum = kMomentumNone;   // its momentum phase (one of the two is set when it moves)
    int  pre = 0;              // before the movement: 1 post a zero-delta gesture Ended,
                               // 2 post a zero-delta momentum End
    bool end = false;          // after it: post a zero-delta end event,
    bool endMomentum = false;  // a momentum End when set, else a gesture Ended
};

// Turns one frame of a glide into what to post, carrying sub-pixel remainders so the
// pixels add up to exactly the distance planned.
//
// The events are phased the way a trackpad flick is: one gesture frame (Began, then Ended)
// and the rest as momentum (Begin, Continue, End) whenever `coast` is set, which the engine
// does for everything a wheel sets off. A button dragging the content (pan, autoscroll) is a
// hand on the page: gesture phase (Began, Changed) until it lets go, then momentum.
// Apps let a gesture drag a page past its end for as long as it pushes, but give momentum
// one small bounce and then ignore it. Sent as all-gesture, a fast spin at the top of a
// page dragged the whole page off screen.
struct GlideOut {
    double accV = 0.0, accH = 0.0;
    bool   active = false;     // a Began / Begin went out and its end has not
    bool   coasting = false;   // active, and in the momentum part
    FrameOut step(double unitsV, double unitsH, bool busy, bool coast = false) {
        FrameOut o;
        accV += unitsV * kPxPerUnit;
        accH += unitsH * kPxPerUnit;
        if (busy) {
            o.dy = (int)accV; o.dx = (int)accH;            // truncate toward zero, keep the rest
            accV -= o.dy; accH -= o.dx;
        } else {                                            // at rest: round off the last fraction
            o.dy = (int)std::lround(accV); o.dx = (int)std::lround(accH);
            accV = accH = 0.0;
        }
        if (o.dy || o.dx) {
            if (!active)                { o.phase = kPhaseBegan; active = true; coasting = false; }
            else if (!coasting && coast) { o.pre = 1; o.momentum = kMomentumBegin; coasting = true; }
            else if (coasting && coast)   o.momentum = kMomentumContinue;
            else if (coasting)          { o.pre = 2; o.phase = kPhaseBegan; coasting = false; }
            else                          o.phase = kPhaseChanged;
        }
        if (!busy && active) { o.end = true; o.endMomentum = coasting; active = false; coasting = false; }
        return o;
    }
    void reset() { accV = accH = 0.0; active = false; coasting = false; }
};

// "Scroll in whole notches": the glide's timing, but sent as whole line events (one line
// event per 120 units), for apps that move a full step for any wheel event.
struct NotchOut {
    double acc = 0.0;
    int take(double units, bool busy) {
        acc += units;
        int n = (int)(acc / 120.0);
        acc -= n * 120.0;
        if (!busy) {                                        // ended between notches: round it
            if (std::fabs(acc) >= 60.0 - 1e-6) n += acc > 0 ? 1 : -1;
            acc = 0.0;
        }
        return n;
    }
};

// ---- frames locked to the display -------------------------------------------------------
// When each frame of a glide goes out, given the display link's vsync times.
//
// An app takes the scroll events that reached it once per frame of its own, at a vsync. Two
// events inside one of its frames move the page twice in that frame and none in the next
// leaves it standing: judder, even with the right number of events a second. So frames go
// out once per refresh, at a fixed point between vsyncs (a slot).
//
// The slot is three quarters of a period after the link's vsync. Measured on a 120 Hz panel:
//   - An app's frames start at a vsync or half a period after one (two display links, even
//     in one process, can run half a period apart). A quarter period after a half-period
//     point is as far from both lines as a slot can be.
//   - Of the two such points, the one in the first half is no good: for about 4 ms after a
//     vsync the window server holds posted events until its own frame is done (1 to 4 ms,
//     different every frame), which drops them right onto the half-period line. In the
//     second half an event is through in 0.1 ms.
//   - Moving the slot half a period in mid-glide does not help: the display's cadence moves
//     after it within three frames.
// The slot is remembered between glides (the link's clock and the display's drift apart by
// a few millionths), so the next glide need not wait for the link's first vsync.
//
// The first frame: with a slot known, a glide that starts in the quarter period after one
// sends its first frame at once (it reaches the app a frame sooner, whichever line the app
// has); any other start waits for the slot, 5/6 of a period at most, since sending at once
// would gain nothing or cost a doubled frame. With no slot known the first frame goes at
// once and the link's first vsync places the next.
//
// All times are in ms on one clock; `last` is the slot itself, not when the timer fired, so
// the physics steps by whole periods and the pixels do not wobble with the scheduler.
struct FramePacer {
    static constexpr double kKeepMs = 300000.0;   // how long a slot stays known without a vsync
    double last = 0.0;       // when the last frame went out
    bool   locked = false;   // `last` is a slot (not a frame sent at once)
    double anchor = 0.0;     // a slot: every slot is anchor + n periods
    double anchorP = 0.0;    // the period it was learnt at (0 = no slot known)
    double anchorAt = 0.0;   // when a vsync last confirmed it
    static double slack(double p) { return p < 8.4 ? p / 12.0 : 0.7; }   // where an app draws its line is known to this much
    void forget() { anchorP = 0.0; }
    // A glide starts. True = send the first frame now. False = it waits for *slot.
    bool begin(double now, double p, double* slot) {
        if (anchorP > 0.0 && std::fabs(p - anchorP) < 0.01 * p && now >= anchorAt && now - anchorAt < kKeepMs) {
            const double s = anchor + std::ceil((now - anchor) / p) * p;
            if (s - now <= 0.75 * p + slack(p)) { last = s - p; locked = true; *slot = s; return false; }
        } else anchorP = 0.0;
        last = now; locked = false; *slot = 0.0;
        return true;
    }
    void ran(double slot) { last = slot; locked = true; }
    // A vsync at `g`, period `p`. Returns the slot of the next frame (it may be `now` or
    // just past: run it at once) and the time that frame steps the physics by in *dt.
    double next(double g, double p, double now, double* dt) {
        const double q = p * 0.25;
        anchor = g + 3.0 * q; anchorP = p; anchorAt = now;
        const double late = q - slack(p);            // how far past a slot a frame may still go out
        double s;
        if (!locked) {
            s = anchor + std::ceil((last + 2.0 * q - anchor) / p) * p;   // half a period after the frame sent at once, at least
            while (s + late <= now) s += p;
            *dt = p;                                 // the frame sent at once stepped one period too
        } else {
            s = anchor + std::ceil((last + 3.0 * q - anchor) / p) * p;   // one period on (1.5 if the link moved half a period)
            while (s + late <= now) s += p;          // missed it: the physics steps the time that passed
            *dt = s - last;
        }
        return s;
    }
};

// The map a press belongs to: the most specific one whose modifiers and chord partner
// match (Ctrl + Back beats Back). Plain left and right are never managed on macOS (only
// their modifier / chord variants), so a normal click always works. -1 = none.
inline int pickMap(const std::vector<BtnMap>& maps, int btn, int mods, int with) {
    int best = -1, bestScore = -1;
    for (int i = 0; i < (int)maps.size(); i++) {
        const BtnMap& m = maps[i];
        if (m.button != btn) continue;
        if (m.with && m.with != with) continue;
        if (m.mods && m.mods != mods) continue;
        if (btn <= 2 && !m.mods && !m.with) continue;
        int sc = (m.with ? 2 : 0) + (m.mods ? 1 : 0);
        if (sc > bestScore) { best = i; bestScore = sc; }
    }
    return best;
}

// Which gesture slot a flick (screen y grows downward) lands in. Diagonals only count
// once they have an action; otherwise the nearest of up / down / left / right.
inline int gestSlot(const BtnMap& m, double dx, double dy) {
    double ang = std::atan2(dy, dx) * 180.0 / 3.14159265358979;
    int oct = ((int)std::floor((ang + 22.5 + 360.0) / 45.0)) % 8;   // 0 R 1 DR 2 D 3 DL 4 L 5 UL 6 U 7 UR
    static const int k8[8] = { T_GR, T_GDR, T_GD, T_GDL, T_GL, T_GUL, T_GU, T_GUR };
    if ((oct & 1) && m.act[k8[oct]]) return k8[oct];
    if (std::fabs(dx) >= std::fabs(dy)) return dx > 0 ? T_GR : T_GL;
    return dy > 0 ? T_GD : T_GU;
}

// ---- trackpad -------------------------------------------------------------------------
// A trackpad (or Magic Mouse) gesture is already smooth: smooly never re-times it, it only
// reshapes each event. Direction, speed and the Ctrl / Alt + scroll actions apply per event:
//   flip   reverse both axes (the gesture's direction differs from what the user picked)
//   scale  speed x Turbo / Precise
//   swap   "Scroll sideways": vertical movement goes out horizontal
// Integer fields (lines, points) lose fractions when scaled, so the remainder carries over
// from event to event and resets when a new gesture begins.
struct TrackpadIn  { double fy = 0, fx = 0; long ly = 0, lx = 0, py = 0, px = 0; };
struct TrackpadOut { double fy = 0, fx = 0; long ly = 0, lx = 0, py = 0, px = 0; };
struct TrackpadShaper {
    double remLy = 0, remLx = 0, remPy = 0, remPx = 0;
    void reset() { remLy = remLx = remPy = remPx = 0; }
    static long carry(double v, double& rem) { double t = v + rem; long n = (long)std::trunc(t); rem = t - n; return n; }
    TrackpadOut apply(const TrackpadIn& in, bool flip, double scale, bool swap) {
        const double s = flip ? -scale : scale;
        double fy = in.fy * s, fx = in.fx * s;
        double ly = in.ly * s, lx = in.lx * s, py = in.py * s, px = in.px * s;
        if (swap) {   // up/down becomes left/right; any sideways part stays sideways
            fx += fy; fy = 0; lx += ly; ly = 0; px += py; py = 0;
        }
        TrackpadOut o;
        o.fy = fy; o.fx = fx;
        if (scale == 1.0 && !swap) {   // exact: no rounding when only the direction changes
            o.ly = (long)ly; o.lx = (long)lx; o.py = (long)py; o.px = (long)px;
        } else {
            o.ly = carry(ly, remLy); o.lx = carry(lx, remLx); o.py = carry(py, remPy); o.px = carry(px, remPx);
        }
        return o;
    }
};
// Whether a gesture needs flipping: the user's pick against what macOS does by itself
// (event.isDirectionInvertedFromDevice is true under the system's Natural scrolling).
inline bool trackpadFlip(int tpDir, bool systemNatural) {
    return (tpDir == 1 && !systemNatural) || (tpDir == 2 && systemNatural);
}

// ---- the app under the pointer ----------------------------------------------------------
// A wheel or button event goes to the window under the pointer, but at a session tap its
// target process is the app in front. Taken at its word, an app's rules were applied to
// other apps' windows while it was in front, and with smooly's own window in front nothing
// was smoothed anywhere. So the engine asks the window server which window the pointer is
// over, and HoverCache says when the last answer still stands:
//   pointer still     for kHoverStillMs (a window can open or close under it)
//   pointer moving    for kHoverMoveMs, so a scroll while moving asks 20 times a second at most
//   gen changed       never (another app came to the front)
static const double kHoverStillMs = 1000.0, kHoverMoveMs = 50.0;
struct HoverCache {
    double x = 0, y = 0, at = 0; int gen = -1; long pid = 0;
    bool   valid = false;
    bool fresh(double px, double py, double nowMs, int g) const {
        if (!valid || g != gen) return false;
        const double age = nowMs - at;
        if (age < 0) return false;
        return (px == x && py == y) ? age < kHoverStillMs : age < kHoverMoveMs;
    }
    void set(double px, double py, double nowMs, int g, long p) { x = px; y = py; at = nowMs; gen = g; pid = p; valid = true; }
};

// Event locations are in global display coordinates (origin at the top left of the main
// display, y down); AppKit's screen coordinates start at its bottom left, y up.
inline double cgToAppKitY(double y, double mainDisplayHeight) { return mainDisplayHeight - y; }

// The process whose Apps-list rules an event gets: the owner of the window under the
// pointer (`hover`, 0 = not known), else the event's own target. `own` back means smooly's
// own window (always native). 0 means fall back to the app in front: also when the target
// is smooly itself, since being in front does not put the pointer over its window.
inline long rulePid(long hover, long target, long own) {
    if (hover > 0) return hover;
    return target == own ? 0 : target;
}

}} // namespace smooly::mac
