// lookupcache.h: tiny fixed-size caches for an input hook's hot path, where a lookup
// must not allocate and a miss costs a cross-process query. No OS API, so
// tests/lookupcache_test.cpp drives them anywhere.
#pragma once
#include <cstdint>
#include <cstdlib>

namespace smooly {

// Key -> value with least-recently-used replacement. N is small (a linear scan of a
// handful of slots beats any hashing at this size). Keys compare with ==.
template <class K, class V, int N>
class SmallCache {
public:
    V* find(const K& k) {
        for (Slot& s : slot_)
            if (s.on && s.key == k) { s.used = ++tick_; return &s.val; }
        return nullptr;
    }
    void put(const K& k, const V& v) {
        Slot* dst = nullptr;
        for (Slot& s : slot_) if (s.on && s.key == k) { dst = &s; break; }
        if (!dst) for (Slot& s : slot_) if (!s.on) { dst = &s; break; }
        if (!dst) { dst = &slot_[0]; for (Slot& s : slot_) if (s.used < dst->used) dst = &s; }
        dst->key = k; dst->val = v; dst->on = true; dst->used = ++tick_;
    }
    void erase(const K& k) { for (Slot& s : slot_) if (s.on && s.key == k) s.on = false; }
    void clear() { for (Slot& s : slot_) s.on = false; }
    int size() const { int n = 0; for (const Slot& s : slot_) n += s.on ? 1 : 0; return n; }

private:
    struct Slot { K key{}; V val{}; uint64_t used = 0; bool on = false; };
    Slot slot_[N];
    uint64_t tick_ = 0;
};

// "Is this the point I looked up a moment ago?" A wheel spun with a hand on the mouse
// drifts a pixel or two between notches; treating those as the same point keeps the
// hit test off nearly every notch. The anchor is where the real lookup happened, so
// drift can't walk away from it, and it expires after maxAgeMs.
struct PointMemo {
    long x = 0, y = 0;
    double atMs = -1.0;
    bool hit(long px, long py, double nowMs, long tolPx, double maxAgeMs) const {
        return atMs >= 0.0 && nowMs - atMs < maxAgeMs && nowMs >= atMs
            && std::labs(px - x) <= tolPx && std::labs(py - y) <= tolPx;
    }
    void set(long px, long py, double nowMs) { x = px; y = py; atMs = nowMs; }
    void reset() { atMs = -1.0; }
};

} // namespace smooly
