#pragma once
#include <QByteArray>
#include <QString>

namespace smooly {
// Ed25519 check of a whole file's bytes, as Sparkle signs updates: `sigB64` and `keyB64` are
// base64 (64-byte signature, 32-byte public key). False for anything malformed.
bool ed25519Verify(const QByteArray& data, const QByteArray& sigB64, const QByteArray& keyB64);
// The same for the file at `path`, read straight into the buffer the check needs: about
// twice the file in memory instead of three times. False when it can't be read.
bool ed25519VerifyFile(const QString& path, const QByteArray& sigB64, const QByteArray& keyB64);
}
