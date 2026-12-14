#!/bin/bash
# Make the self-signed certificate that every macOS release of smooly is signed with.
#
#   scripts/mac_signing_cert.sh [out-dir]      (default: ~/.config/smooly-signing)
#
# Why: macOS remembers the Accessibility permission by the app's code signature. An
# ad-hoc signature is a hash of the build, so every update looked like a new app and the
# "allowed" switch stopped applying. Signed with the same certificate every time, the
# signature's requirement ("com.smooly.app, signed by this certificate") stays the same
# across releases and the permission sticks. No Apple account is needed for that.
#
# Run it ONCE. Keep the output safe (a password manager): a new certificate means every
# user has to allow smooly again one more time. Then store the two values as GitHub
# Actions secrets (the release workflow picks them up on its own):
#   gh secret set MACOS_SIGNING_P12          < out-dir/smooly-signing.p12.b64
#   gh secret set MACOS_SIGNING_P12_PASSWORD < out-dir/password
set -euo pipefail
out="${1:-$HOME/.config/smooly-signing}"
[ -e "$out/smooly-signing.p12" ] && { echo "$out/smooly-signing.p12 already exists; not replacing it" >&2; exit 1; }
mkdir -p "$out" && chmod 700 "$out"
umask 077

openssl rand -hex 24 > "$out/password"
openssl req -x509 -newkey rsa:3072 -sha256 -nodes -days 7300 \
    -keyout "$out/smooly-signing.key" -out "$out/smooly-signing.pem" \
    -subj "/CN=smooly self-signed code signing" \
    -addext "basicConstraints=critical,CA:false" \
    -addext "keyUsage=critical,digitalSignature" \
    -addext "extendedKeyUsage=critical,codeSigning" 2>/dev/null
# Legacy (3DES/SHA1) PKCS#12: what macOS's `security import` reads on every version.
# OpenSSL 3+ defaults to AES/SHA-256, which it rejects ("MAC verification failed"), so
# ask for the old algorithms explicitly; LibreSSL has no -legacy and uses them anyway.
legacy=""; openssl pkcs12 -help 2>&1 | grep -q -- '-legacy' && legacy="-legacy"
openssl pkcs12 -export $legacy -certpbe PBE-SHA1-3DES -keypbe PBE-SHA1-3DES -macalg sha1 \
    -name "smooly self-signed code signing" \
    -inkey "$out/smooly-signing.key" -in "$out/smooly-signing.pem" \
    -out "$out/smooly-signing.p12" -passout "file:$out/password"
base64 < "$out/smooly-signing.p12" | tr -d '\n' > "$out/smooly-signing.p12.b64"

echo "certificate SHA-1: $(openssl x509 -in "$out/smooly-signing.pem" -noout -fingerprint -sha1 | cut -d= -f2 | tr -d :)"
echo "written to $out (back it up)"
