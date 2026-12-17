// lookupcache_test.cpp: headless checks for lookupcache.h, the caches the Windows mouse
// hook keeps for the window under the cursor. No OS API, so it builds anywhere:
//   g++ -std=c++17 tests/lookupcache_test.cpp -o lookupcache_test && ./lookupcache_test
#include "../src/core/lookupcache.h"
#include <cstdio>

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { std::printf("FAIL %s:%d  ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); g_fail++; } } while (0)

int main() {
    // SmallCache: hits, replacement of the least recently used, erase, clear.
    {
        smooly::SmallCache<int, int, 4> c;
        CHECK(c.find(1) == nullptr, "empty cache misses");
        for (int k = 1; k <= 4; k++) c.put(k, k * 10);
        CHECK(c.size() == 4, "four entries, got %d", c.size());
        CHECK(c.find(1) && *c.find(1) == 10, "hit returns the value");
        c.find(2); c.find(3); c.find(4); c.find(1);   // 2 is now the least recently used
        c.put(5, 50);
        CHECK(c.find(2) == nullptr, "least recently used entry replaced");
        CHECK(c.find(1) && c.find(3) && c.find(4) && c.find(5), "the others stay");
        c.put(3, 33);
        CHECK(*c.find(3) == 33 && c.size() == 4, "put on an existing key updates it in place");
        c.erase(3);
        CHECK(c.find(3) == nullptr && c.size() == 3, "erase");
        c.put(6, 60);
        CHECK(c.find(6) && c.find(1) && c.find(4) && c.find(5), "an erased slot is reused before evicting");
        c.clear();
        CHECK(c.size() == 0 && c.find(1) == nullptr, "clear");
    }
    // Pointer-sized keys, as the hook uses them (HWND).
    {
        smooly::SmallCache<const void*, int, 16> c;
        int a, b;
        c.put(&a, 1); c.put(&b, 2);
        CHECK(*c.find(&a) == 1 && *c.find(&b) == 2, "pointer keys");
    }

    // PointMemo: a couple of pixels of drift and a short expiry.
    {
        smooly::PointMemo m;
        CHECK(!m.hit(10, 10, 0.0, 2, 200.0), "nothing remembered yet");
        m.set(100, 200, 1000.0);
        CHECK(m.hit(100, 200, 1000.0, 2, 200.0), "same point");
        CHECK(m.hit(102, 198, 1100.0, 2, 200.0), "within 2 px");
        CHECK(!m.hit(103, 200, 1100.0, 2, 200.0), "3 px away is another point");
        CHECK(!m.hit(100, 203, 1100.0, 2, 200.0), "3 px away vertically");
        CHECK(!m.hit(100, 200, 1200.0, 2, 200.0), "expires after 200 ms");
        CHECK(!m.hit(100, 200, 999.0, 2, 200.0), "a clock that went backwards misses");
        m.reset();
        CHECK(!m.hit(100, 200, 1000.0, 2, 200.0), "reset forgets");
    }

    if (g_fail) { std::printf("\n%d check(s) failed\n", g_fail); return 1; }
    std::printf("all checks passed\n");
    return 0;
}
