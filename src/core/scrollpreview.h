#pragma once
#include "config.h"
#include "physics.h"

// Local preview only. One native notch spans two 24 px rows. Retarget the
// same axis on successive turns so a burst doesn't start parallel animations.
struct ScrollPreview {
    ScrollAxis axis;
    double burst = 0;

    double turn(const Config& c, double notches, double interval) {
        if (interval > 2000) { burst = 0; stopAxis(axis); }
        const double direction = c.enabled && c.reverse ? -1 : 1;
        if (!c.enabled || !c.scrollOn || !c.smoothness) {
            stopAxis(axis);
            return notches * 48 * direction;
        }
        const bool slow = slowNotch(c.slowPrecise, 0, interval);
        const double boost = accelBoost(burst, interval, std::fabs(notches), c.accelAmt / 10., c.accelRamp, kAccelDecay);
        const double unit = c.speedPx * boost * (slow ? c.precise / 100. : 1.);
        const double distance = notches * direction * unit;
        if (c.stopRev && std::fabs(axis.rem) > unit * .25 && axis.rem * distance < 0)
            stopAxis(axis);
        else
            planScroll(axis, distance, unit * kMaxNotchStack, slow ? curveFor(1) : curveFor(c.smoothness, c.glide / 100.));
        return 0;
    }
    double step(double ms) { return stepAxis(axis, ms) * .4; }
};
