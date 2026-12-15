// Headless checks for the Shapes recognizer (shapes.h).
//   g++ -std=c++17 -O2 tests/shapes_test.cpp -o shapes_test && ./shapes_test
#include <cstdio>
#include <cstdlib>
#include <random>
#include "../src/core/shapes.h"

static int g_fail = 0;
static void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL  %s\n", what); g_fail++; }
}

// A path through the corners, sampled every `step` px with hand jitter.
static std::vector<ShapePt> draw(const std::vector<std::pair<double, double>>& corners, double step, double jitter, unsigned seed) {
    std::mt19937 rng(seed);
    std::normal_distribution<double> n(0.0, jitter);
    std::vector<ShapePt> out;
    for (size_t i = 0; i + 1 < corners.size(); i++) {
        double x0 = corners[i].first, y0 = corners[i].second, x1 = corners[i + 1].first, y1 = corners[i + 1].second;
        double len = std::hypot(x1 - x0, y1 - y0);
        int k = (int)(len / step); if (k < 1) k = 1;
        for (int j = 0; j < k; j++) {
            double t = (double)j / k;
            out.push_back({ (long)std::lround(x0 + (x1 - x0) * t + n(rng)), (long)std::lround(y0 + (y1 - y0) * t + n(rng)) });
        }
    }
    out.push_back({ (long)corners.back().first, (long)corners.back().second });
    return out;
}

int main() {
    const double dir[8][2] = { { 1, 0 }, { 0.7071, 0.7071 }, { 0, 1 }, { -0.7071, 0.7071 }, { -1, 0 }, { -0.7071, -0.7071 }, { 0, -1 }, { 0.7071, -0.7071 } };
    char msg[160];
    int tried = 0;
    // Every catalogue shape, at three sizes, three sample spacings and several jitter seeds.
    for (int k = 0; k < kNumShapes; k++)
        for (double size : { 60.0, 120.0, 260.0 })
            for (double step : { 3.0, 8.0, 20.0 })
                for (unsigned seed = 1; seed <= 6; seed++) {
                    std::vector<std::pair<double, double>> c = { { 500, 500 } };
                    int n = kShapes[k].s[2] < 0 ? 2 : 3;
                    for (int i = 0; i < n; i++) {
                        const double* d = dir[kShapes[k].s[i]];
                        double len = (n == 3 && i == 1) ? size * 1.4 : size;   // Z / N: the diagonal is longer
                        c.push_back({ c.back().first + d[0] * len, c.back().second + d[1] * len });
                    }
                    ShapeHit h = readShape(draw(c, step, 1.5, seed), 24.0);
                    std::snprintf(msg, sizeof msg, "shape %d (%ls) size %.0f step %.0f seed %u -> n=%d shape=%d",
                                  k, kShapes[k].name, size, step, seed, h.n, h.shape);
                    check(h.shape == k, msg); tried++;
                }
    // Straight lines in all eight directions read as one stroke along that direction.
    for (int o = 0; o < 8; o++)
        for (unsigned seed = 1; seed <= 6; seed++) {
            std::vector<std::pair<double, double>> c = { { 500, 500 }, { 500 + dir[o][0] * 150, 500 + dir[o][1] * 150 } };
            ShapeHit h = readShape(draw(c, 4.0, 2.0, seed), 24.0);
            std::snprintf(msg, sizeof msg, "line %d seed %u -> n=%d oct=%d", o, seed, h.n, h.n == 1 ? shapeOctant(h.dx, h.dy) : -1);
            check(h.n == 1 && shapeOctant(h.dx, h.dy) == o, msg); tried++;
        }
    // A line drawn right on the boundary between two directions must stay one stroke.
    for (double deg = 15.0; deg <= 30.0; deg += 2.5) {
        double r = deg * 3.14159265358979 / 180.0;
        std::vector<std::pair<double, double>> c = { { 0, 0 }, { 200 * std::cos(r), 200 * std::sin(r) } };
        ShapeHit h = readShape(draw(c, 4.0, 2.0, 7), 24.0);
        std::snprintf(msg, sizeof msg, "boundary line %.1f deg -> n=%d", deg, h.n);
        check(h.n == 1, msg); tried++;
    }
    // Too short: nothing.
    {
        std::vector<std::pair<double, double>> c = { { 0, 0 }, { 10, 0 }, { 10, 8 } };
        ShapeHit h = readShape(draw(c, 2.0, 0.5, 3), 24.0);
        check(h.n == 0 && h.shape < 0, "tiny path is ignored"); tried++;
    }
    // A scribble with many turns is not a shape.
    {
        std::vector<std::pair<double, double>> c = { { 0, 0 } };
        for (int i = 0; i < 6; i++) c.push_back({ c.back().first + (i % 2 ? -120 : 120), c.back().second + 60 });
        ShapeHit h = readShape(draw(c, 4.0, 1.0, 9), 24.0);
        check(h.shape < 0, "zig-zag scribble matches nothing"); tried++;
    }
    // ShapeRecorder: high-rate 8 kHz L-shape compacts well under the cap and still recognizes.
    {
        ShapeRecorder rec;
        rec.begin();
        long x = 0, y = 0;
        for (int i = 0; i < 4000; i++) { y += 1; rec.record(x, y); }
        for (int i = 0; i < 4000; i++) { x += 1; rec.record(x, y); }
        rec.record(x, y, true);
        check(!rec.overflow, "ShapeRecorder: 8k-sample L-shape must not overflow"); tried++;
        check(rec.pts.size() < 20, "ShapeRecorder: 8k-sample L-shape compacts to few points"); tried++;
        ShapeHit h = readShape(rec.pts, 24.0);
        check(h.shape == 0, "ShapeRecorder: compacted L-shape still matches L"); tried++;
    }
    // ShapeRecorder: exceeding kMaxPts sets overflow and refuses prefix truncation.
    {
        ShapeRecorder rec;
        rec.begin();
        long x = 0, y = 0;
        for (int i = 0; i < ShapeRecorder::kMaxPts + 10; i++) {
            if (i % 2 == 0) x += 10; else y += 10;
            rec.record(x, y);
        }
        check(rec.overflow, "ShapeRecorder: >4000 turning points sets overflow"); tried++;
    }
    // ShapeRecorder: reaching exact cap on a final sub-threshold forced endpoint sets overflow.
    {
        ShapeRecorder rec;
        rec.begin();
        long x = 0, y = 0;
        for (int i = 0; i < ShapeRecorder::kMaxPts - 1; i++) {
            if (i % 2 == 0) x += 10; else y += 10;
            rec.record(x, y);
        }
        check(!rec.overflow && rec.pts.size() == ShapeRecorder::kMaxPts, "ShapeRecorder: right at cap is not overflow"); tried++;
        rec.record(x + 1, y, true);   // same octant extends last segment without overflowing
        check(!rec.overflow && rec.pts.size() == ShapeRecorder::kMaxPts, "ShapeRecorder: collinear forced endpoint stays at cap"); tried++;
        rec.record(x + 1, y + 1, true);   // perpendicular sub-threshold final endpoint forces a point past kMaxPts
        check(rec.overflow, "ShapeRecorder: forced turning endpoint past cap sets overflow"); tried++;
    }
    std::printf("%d checks, %d failed\n", tried, g_fail);
    if (!g_fail) std::printf("all checks passed\n");
    return g_fail ? 1 : 0;
}
