#include "sigcheck.h"
#include <cstdlib>
#include <vector>
extern "C" {
#include "tweetnacl.h"
// Only key generation draws random bytes; verifying never does.
void randombytes(unsigned char*, unsigned long long) { std::abort(); }
}

namespace smooly {
bool ed25519Verify(const QByteArray& data, const QByteArray& sigB64, const QByteArray& keyB64) {
    const QByteArray sig = QByteArray::fromBase64(sigB64.trimmed());
    const QByteArray key = QByteArray::fromBase64(keyB64.trimmed());
    if (sig.size() != crypto_sign_BYTES || key.size() != crypto_sign_PUBLICKEYBYTES) return false;
    // crypto_sign_open takes the signed message as signature || message.
    const size_t n = (size_t)sig.size() + (size_t)data.size();
    std::vector<unsigned char> sm(n), m(n);
    std::copy(sig.begin(), sig.end(), sm.begin());
    std::copy(data.begin(), data.end(), sm.begin() + sig.size());
    unsigned long long mlen = 0;
    return crypto_sign_open(m.data(), &mlen, sm.data(), n, reinterpret_cast<const unsigned char*>(key.constData())) == 0;
}
}
