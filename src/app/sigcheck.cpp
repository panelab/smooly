#include "sigcheck.h"
#include <QFile>
#include <cstdlib>
#include <algorithm>
#include <memory>
#include <new>
extern "C" {
#include "tweetnacl.h"
// Only key generation draws random bytes; verifying never does.
void randombytes(unsigned char*, unsigned long long) { std::abort(); }
}

namespace smooly {
namespace {
// crypto_sign_open takes the signed message as signature || message, and needs a second
// buffer that size. `fill` writes the message after the signature.
template <class Fill>
bool open(const QByteArray& sigB64, const QByteArray& keyB64, qint64 size, Fill fill) {
    const QByteArray sig = QByteArray::fromBase64(sigB64.trimmed());
    const QByteArray key = QByteArray::fromBase64(keyB64.trimmed());
    if (sig.size() != crypto_sign_BYTES || key.size() != crypto_sign_PUBLICKEYBYTES || size < 0) return false;
    const size_t n = (size_t)sig.size() + (size_t)size;
    std::unique_ptr<unsigned char[]> sm(new (std::nothrow) unsigned char[n]), m(new (std::nothrow) unsigned char[n]);
    if (!sm || !m) return false;
    std::copy(sig.begin(), sig.end(), sm.get());
    if (!fill(sm.get() + sig.size())) return false;
    unsigned long long mlen = 0;
    return crypto_sign_open(m.get(), &mlen, sm.get(), n, reinterpret_cast<const unsigned char*>(key.constData())) == 0;
}
}  // namespace

bool ed25519Verify(const QByteArray& data, const QByteArray& sigB64, const QByteArray& keyB64) {
    return open(sigB64, keyB64, data.size(), [&](unsigned char* to) { std::copy(data.begin(), data.end(), to); return true; });
}

bool ed25519VerifyFile(const QString& path, const QByteArray& sigB64, const QByteArray& keyB64) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const qint64 size = f.size();
    return open(sigB64, keyB64, size, [&](unsigned char* to) {
        for (qint64 got = 0; got < size;) {
            const qint64 r = f.read(reinterpret_cast<char*>(to) + got, size - got);
            if (r <= 0) return false;
            got += r;
        }
        return f.read(1).isEmpty();   // nothing appended since size() was read
    });
}
}
