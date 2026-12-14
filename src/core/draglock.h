// draglock.h: "Scroll & Navigate" (Click and Drag), the Mac Mouse Fix way: one drag either
// scrolls or swipes, decided by its first few pixels and kept until the button is let go.
//   · mostly up / down: it scrolls (the content follows the hand, with momentum on release)
//   · mostly sideways: it's a swipe, and goes back or forward once, like a two-finger
//     trackpad swipe (hand to the right = back)
// Locking the direction is what lets one binding do both: a vertical scroll never turns
// into a page change on a slightly diagonal hand, and a swipe never scrolls the page.
#pragma once
#include <cmath>

static const double kLockPx      = 14.0;   // travel before a drag commits to scroll or swipe
static const double kLockSideway = 1.6;    // sideways if |dx| beats |dy| by this much

struct DragLock {
    enum { Undecided = 0, Scroll = 1, Swipe = 2 };
    int    mode = Undecided;
    double ax = 0, ay = 0;        // absolute travel while undecided
    double bx = 0, by = 0;        // signed travel while undecided (scroll pays it once locked)
    double swipe = 0;             // signed sideways travel since locking to Swipe
    bool   fired = false;         // a swipe acts once per drag

    void reset() { *this = DragLock(); }

    // Feed one move. Returns true on the move that decided the mode.
    bool feed(double dx, double dy) {
        if (mode != Undecided) return false;
        ax += std::fabs(dx); ay += std::fabs(dy); bx += dx; by += dy;
        if (ax < kLockPx && ay < kLockPx) return false;
        mode = ax > ay * kLockSideway ? Swipe : Scroll;
        if (mode == Swipe) swipe = bx;
        return true;
    }
    // Swipe mode: +1 (back) or -1 (forward) once the hand has travelled navPx sideways,
    // then 0 for the rest of the drag. Pass the move that decided the mode as 0 (feed has
    // counted it already); inv is -1 with "invert drag".
    int swipeStep(double dx, double navPx, int inv) {
        if (mode != Swipe || fired) return 0;
        swipe += dx;
        if (std::fabs(swipe) < navPx) return 0;
        fired = true;
        return inv * swipe > 0 ? 1 : -1;
    }
};
