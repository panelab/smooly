// shapes.h: reads a path drawn with a held button (Click + Drag = Shapes).
// Portable on purpose, so tests/shapes_test.cpp can drive it without Windows.
#pragma once
#include <vector>
#include <cmath>
#include <algorithm>
#include "config.h"

struct ShapePt { long x, y; };
// What was drawn: `n` strokes. One stroke reports its vector (dx, dy) so the caller can
// pick a flick slot; two or three report the kShapes index they match (-1 = none).
struct ShapeHit { int n = 0; double dx = 0.0, dy = 0.0; int shape = -1; };

// Direction of a vector in eighths: 0 right 1 down-right 2 down 3 down-left 4 left
// 5 up-left 6 up 7 up-right (screen y grows downward).
inline int shapeOctant(double dx, double dy) {
    double a = std::atan2(dy, dx) * 180.0 / 3.14159265358979;
    return ((int)std::floor((a + 22.5 + 360.0) / 45.0)) % 8;
}

inline ShapeHit readShape(const std::vector<ShapePt>& pts, double minLen) {
    ShapeHit hit;
    if (pts.size() < 2) return hit;
    struct Seg { int oct; double dx, dy; };
    std::vector<Seg> sg;
    ShapePt a = pts[0];
    for (const ShapePt& q : pts) {                     // 14 px steps, merged while the direction holds
        double dx = (double)(q.x - a.x), dy = (double)(q.y - a.y);
        if (std::hypot(dx, dy) < 14.0) continue;
        int o = shapeOctant(dx, dy);
        if (!sg.empty() && sg.back().oct == o) { sg.back().dx += dx; sg.back().dy += dy; }
        else sg.push_back({ o, dx, dy });
        a = q;
    }
    double total = 0.0;
    for (auto& g : sg) total += std::hypot(g.dx, g.dy);
    if (total < minLen) return hit;
    // Clean up a hand-drawn path: drop tiny pieces (a wobble, or the step that cuts a
    // corner, which belongs to neither stroke), and join strokes that only bend by one
    // eighth (no shape has two neighbouring directions in a row).
    for (bool changed = true; changed;) {
        changed = false;
        for (size_t i = 0; i < sg.size() && sg.size() > 1; i++)
            if (std::hypot(sg[i].dx, sg[i].dy) < std::max(20.0, total * 0.15)) {
                sg.erase(sg.begin() + (long)i); changed = true; break;
            }
        for (auto& g : sg) g.oct = shapeOctant(g.dx, g.dy);
        for (size_t i = 0; i + 1 < sg.size(); i++) {
            int d = (sg[i].oct - sg[i + 1].oct + 8) % 8;
            if (d <= 1 || d == 7) {                          // same or neighbouring direction
                sg[i].dx += sg[i + 1].dx; sg[i].dy += sg[i + 1].dy;
                sg.erase(sg.begin() + (long)i + 1); changed = true; break;
            }
        }
        for (auto& g : sg) g.oct = shapeOctant(g.dx, g.dy);
    }
    hit.n = (int)sg.size();
    if (hit.n == 1) { hit.dx = sg[0].dx; hit.dy = sg[0].dy; return hit; }
    if (hit.n > 3) return hit;
    for (int k = 0; k < kNumShapes; k++) {
        int n = kShapes[k].s[2] < 0 ? 2 : 3;
        if (n != hit.n) continue;
        bool ok = true;
        for (int i = 0; i < n && ok; i++) ok = sg[i].oct == kShapes[k].s[i];
        if (ok) { hit.shape = k; break; }
    }
    return hit;
}

// High-rate Shapes path recorder: filters micro-steps (< 4 counts), compacts collinear
// same-octant moves in O(1), and sets `overflow` past 4,000 turning points so release
// suppresses execution rather than silently running a truncated prefix.
struct ShapeRecorder {
    static const size_t kMaxPts = 4000;
    static const long long kMinStepSq = 16;
    std::vector<ShapePt> pts;
    bool overflow = false;
    void begin() { pts.clear(); overflow = false; pts.push_back({ 0, 0 }); }
    void clear() { pts.clear(); overflow = false; }
    void record(long x, long y, bool forceEndpoint = false) {
        if (overflow) return;
        if (pts.empty()) pts.push_back({ 0, 0 });
        const ShapePt cur{ x, y };
        const ShapePt& last = pts.back();
        const long long dx = cur.x - last.x, dy = cur.y - last.y;
        if (dx == 0 && dy == 0) return;
        if (!forceEndpoint && dx * dx + dy * dy < kMinStepSq) return;
        if (pts.size() >= 2) {
            const ShapePt& prev = pts[pts.size() - 2];
            const int o1 = shapeOctant((double)(last.x - prev.x), (double)(last.y - prev.y));
            const int o2 = shapeOctant((double)dx, (double)dy);
            const int oAll = shapeOctant((double)(cur.x - prev.x), (double)(cur.y - prev.y));
            if (o1 == o2 && o1 == oAll) { pts.back() = cur; return; }
        }
        if (pts.size() >= kMaxPts) { overflow = true; return; }
        pts.push_back(cur);
    }
};
