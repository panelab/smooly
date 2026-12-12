#pragma once
#include <QByteArray>

namespace smooly {
// Ed25519 check of a whole file's bytes, as Sparkle signs updates: `sigB64` and `keyB64` are
// base64 (64-byte signature, 32-byte public key). False for anything malformed.
bool ed25519Verify(const QByteArray& data, const QByteArray& sigB64, const QByteArray& keyB64);
}
