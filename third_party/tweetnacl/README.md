TweetNaCl 20140427 (https://tweetnacl.cr.yp.to), public domain, unmodified.
smooly uses only crypto_sign_open, to check the EdDSA (Ed25519) signature of a Linux update
before installing it (src/app/sigcheck.cpp). randombytes is never called; sigcheck.cpp
provides a stub so the file links.
