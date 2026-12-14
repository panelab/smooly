// Easing curves and the cursor-art resampler (src/core/ease.h, pixscale.cpp).
#include "ease.h"
#include "pixscale.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

using namespace smooly;

// An antialiased arrow-ish shape: a disc of radius r with a black 0.12 r rim, white inside,
// rendered at n x n with 8x8 supersampling, straight BGRA.
static std::vector<uint8_t> disc(int n) {
    std::vector<uint8_t> px((size_t)n * n * 4, 0);
    const double c = n / 2.0, r = n * 0.42, rim = r * 0.12;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            double a = 0, lum = 0;
            for (int sy = 0; sy < 8; sy++)
                for (int sx = 0; sx < 8; sx++) {
                    const double d = std::hypot(x + (sx + 0.5) / 8 - c, y + (sy + 0.5) / 8 - c);
                    if (d <= r) { a += 1; lum += d < r - rim ? 1.0 : 0.0; }
                }
            uint8_t* p = &px[((size_t)y * n + x) * 4];
            const double al = a / 64.0, v = a > 0 ? lum / a : 0;
            p[0] = p[1] = p[2] = (uint8_t)std::lround(v * 255);
            p[3] = (uint8_t)std::lround(al * 255);
        }
    return px;
}

// Root-mean-square difference of premultiplied values, 0..255.
static double rmse(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    double s = 0; size_t n = 0;
    for (size_t i = 0; i < a.size(); i += 4) {
        const double aa = a[i + 3] / 255.0, ba = b[i + 3] / 255.0;
        for (int c = 0; c < 3; c++) { const double d = a[i + c] * aa - b[i + c] * ba; s += d * d; n++; }
        const double d = (aa - ba) * 255; s += d * d; n++;
    }
    return std::sqrt(s / n);
}

// Width in pixels over which alpha climbs from 10 % to 90 % along the middle row.
static double edgeWidth(const std::vector<uint8_t>& px, int n) {
    const uint8_t* row = &px[(size_t)(n / 2) * n * 4];
    int lo = -1, hi = -1;
    for (int x = 0; x < n / 2; x++) {
        if (lo < 0 && row[x * 4 + 3] >= 26) lo = x;
        if (hi < 0 && row[x * 4 + 3] >= 230) hi = x;
    }
    return hi - lo + 1;
}

int main() {
    // ---- curves
    const CubicBezier ease{ 0.25, 0.1, 0.25, 1.0 };
    CHECK(std::fabs(ease(0.5) - 0.8024) < 0.002);                   // CSS "ease" at half time
    CHECK(ease(0.0) == 0.0 && ease(1.0) == 1.0);
    double prev = 0.0; bool mono = true;
    for (int i = 1; i <= 1000; i++) { double v = kShakeGrowCurve(i / 1000.0); if (v < prev - 1e-9) mono = false; prev = v; }
    CHECK(mono);
    CHECK(kShakeGrowCurve(0.25) > 0.6);                              // grows fast at first
    CHECK(kShakeShrinkCurve(0.1) > 0.15 && kShakeShrinkCurve(0.25) > 0.5);   // shrinking starts at once

    // ---- retargeting never jumps
    EasedValue v; v.reset(1.0);
    v.retarget(2.4, 0.0, kShakeGrowMs, kShakeGrowCurve, 1.4);
    CHECK(v.at(0.0) == 1.0);
    const double mid = v.at(100.0);
    CHECK(mid > 1.5 && mid < 2.4);
    v.retarget(1.0, 100.0, kShakeShrinkMs, kShakeShrinkCurve, 1.4);
    CHECK(std::fabs(v.at(100.0) - mid) < 1e-9);
    CHECK(std::fabs(v.at(100.0 + 1.0) - mid) < 0.03);               // a millisecond on: still near (no jump)
    CHECK(v.done(100.0 + kShakeShrinkMs) && v.at(1e6) == 1.0);
    double maxStep = 0, last = 1.0;                                   // per-frame change stays small
    v.reset(1.0); v.retarget(5.0, 0.0, kShakeGrowMs, kShakeGrowCurve, 4.0);
    for (double t = 1000.0 / 60; t < 400; t += 1000.0 / 60) { double x = v.at(t); maxStep = std::max(maxStep, x - last); last = x; }
    std::printf("grow 1x->5x: largest 60 Hz frame step %.2fx, %d frames\n", maxStep, (int)std::ceil(kShakeGrowMs / (1000.0 / 60)));

    // ---- resampler basics
    {
        std::vector<uint8_t> solid(16 * 16 * 4);
        for (size_t i = 0; i < solid.size(); i += 4) { solid[i] = 10; solid[i + 1] = 200; solid[i + 2] = 90; solid[i + 3] = 255; }
        for (int n : { 5, 16, 40 }) {
            auto o = pix::resample(solid.data(), 16, 16, n, n, false);
            bool ok = o.size() == (size_t)n * n * 4;
            for (size_t i = 0; ok && i < o.size(); i += 4)
                ok = std::abs(o[i] - 10) <= 1 && std::abs(o[i + 1] - 200) <= 1 && std::abs(o[i + 2] - 90) <= 1 && o[i + 3] == 255;
            CHECK(ok);
        }
        std::vector<uint8_t> clear(16 * 16 * 4, 0);
        auto o = pix::resample(clear.data(), 16, 16, 37, 37, true);
        bool zero = true; for (auto b : o) if (b) zero = false;
        CHECK(zero);
        CHECK(pix::resample(nullptr, 1, 1, 1, 1, false).empty());
    }

    // ---- quality against the truth drawn at each size
    auto truth256 = disc(256), truth64 = disc(64), truth128 = disc(128);
    {
        auto down = pix::resample(truth256.data(), 256, 256, 64, 64, false);
        const double e = rmse(down, truth64);
        std::printf("256 -> 64 (shrink): rmse %.2f / 255\n", e);
        CHECK(e < 6.0);
    }
    for (int src : { 64, 128 }) {
        auto& s = src == 64 ? truth64 : truth128;
        auto up = pix::resample(s.data(), src, src, 256, 256, false);
        const double e = rmse(up, truth256), w = edgeWidth(up, 256), tw = edgeWidth(truth256, 256);
        // What a plain smoothing bicubic gives: an edge as wide as the scale factor.
        std::printf("%d -> 256 (enlarge %.0fx): rmse %.2f, edge %.0f px (truth %.0f px; a plain bicubic smears it over ~%.0f px)\n",
                    src, 256.0 / src, e, w, tw, 256.0 / src);
        CHECK(w <= 256.0 / src * 0.75 + 1);
        CHECK(e < 14.0);
    }

    // ---- cost: what one shake frame pays on the animation thread
    auto ms = [](auto f) {
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 20; i++) f();
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 20;
    };
    std::printf("cost: 256->77 %.2f ms, 256->160 %.2f ms, 128->77 %.2f ms, 128->320 %.2f ms\n",
                ms([&] { pix::resample(truth256.data(), 256, 256, 77, 77, false); }),
                ms([&] { pix::resample(truth256.data(), 256, 256, 160, 160, false); }),
                ms([&] { pix::resample(truth128.data(), 128, 128, 77, 77, false); }),
                ms([&] { pix::resample(truth128.data(), 128, 128, 320, 320, false); }));

    if (g_fail) { std::printf("%d failed\n", g_fail); return 1; }
    std::printf("pixel: all ok\n");
    return 0;
}
