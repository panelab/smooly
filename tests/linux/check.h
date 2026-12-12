// check.h: a tiny assertion helper for the Linux engine tests (no framework needed).
#pragma once
#include <cstdio>
#include <cstdlib>

static int g_failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)
#define CHECK_EQ(a, b) do { auto _a = (a); auto _b = (b); if (!(_a == _b)) { \
    std::fprintf(stderr, "%s:%d: CHECK_EQ failed: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, (long long)_a, (long long)_b); g_failures++; } } while (0)
inline int finish(const char* name) {
    if (g_failures) { std::fprintf(stderr, "%s: %d failure(s)\n", name, g_failures); return 1; }
    std::printf("%s: all checks passed\n", name);
    return 0;
}
