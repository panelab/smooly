// The Linux updater's EdDSA check (src/app/sigcheck.cpp) against a signature made with
// Python's `cryptography` (the same library scripts/appcast.py signs releases with).
#include "sigcheck.h"
#include <cstdio>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main() {
    const QByteArray key = "A6EHv/POEL4dcN0Y50vAmWfk1jCbpQ1fHdyGZBJVMbg=";
    const QByteArray sig = "9OXlBK7i824tSQyNjsGSUGws41Tsp7+Harapicu1fnB8aFZGH03AcNIDHx99MYPbIhRJWfUj3KFZe5LWnC04Cw==";
    const QByteArray msg = "smooly update payload";
    CHECK(smooly::ed25519Verify(msg, sig, key));
    CHECK(!smooly::ed25519Verify(msg + "!", sig, key));                 // changed payload
    QByteArray bad = sig; bad[5] = bad[5] == 'A' ? 'B' : 'A';
    CHECK(!smooly::ed25519Verify(msg, bad, key));                        // changed signature
    CHECK(!smooly::ed25519Verify(msg, sig, "pKvayPnpOjVsZ1mBt344cCP/VFX12i5uVffi+lIKW6I="));   // other key
    CHECK(!smooly::ed25519Verify(msg, "short", key));                    // malformed
    std::printf("sigcheck: %s\n", fails ? "FAILED" : "all checks passed");
    return fails ? 1 : 0;
}
