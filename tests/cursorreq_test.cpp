// cursorreq_test.cpp: headless checks for cursorreq.h, the packed pointer target the
// Windows hook hands to its cursor thread. No OS API, so it builds anywhere:
//   g++ -std=c++17 tests/cursorreq_test.cpp -o cursorreq_test && ./cursorreq_test
#include "../src/core/cursorreq.h"
#include <cstdio>

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { std::printf("FAIL %s:%d  ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); g_fail++; } } while (0)

int main() {
    // Round trips, including negative coordinates (monitors left of / above the primary).
    const int xs[] = { 0, 1, -1, 1919, -2560, 7679, -7680, 32767, -32768, 524287, -524288 };
    for (int x : xs)
        for (int y : xs) {
            smooly::CursorReq r; r.seq = 0xABCDEF; r.x = x; r.y = y;
            smooly::CursorReq b = smooly::unpackCursorReq(smooly::packCursorReq(r));
            CHECK(b.seq == r.seq && b.x == x && b.y == y, "round trip (%d, %d) -> (%d, %d) seq %u", x, y, b.x, b.y, (unsigned)b.seq);
        }
    // Fields never bleed into each other.
    {
        smooly::CursorReq r; r.seq = 1; r.x = -1; r.y = -1;
        smooly::CursorReq b = smooly::unpackCursorReq(smooly::packCursorReq(r));
        CHECK(b.seq == 1, "all-ones coordinates leave seq alone (%u)", (unsigned)b.seq);
    }
    // An all-zero word is "nothing asked for yet".
    CHECK(smooly::unpackCursorReq(0).seq == 0, "zero word is seq 0");
    // Sequence numbers skip 0 when they wrap.
    CHECK(smooly::nextCursorSeq(0) == 1, "first seq is 1");
    CHECK(smooly::nextCursorSeq(41) == 42, "increments");
    CHECK(smooly::nextCursorSeq(0xFFFFFF) == 1, "wraps past 0 to 1");

    if (g_fail) { std::printf("\n%d check(s) failed\n", g_fail); return 1; }
    std::printf("all checks passed\n");
    return 0;
}
