# picotls hmac dependency


## Sessions

- **2026-11-13 23:08:12** — Verify zpicotls HMAC dependency. Yes. HMAC-SHA256 is provided by OpenSSL’s `libcrypto` on both Linux and Windows, and OpenSSL is already a required dependency of `ztls`. The current ZtlsHMAC.hh calls `Backend::hmac_create()` and uses picotls hash contexts. Both stay. `<openssl/evp.h>` declares cryptographic APIs provided by libcrypto, including the `EVP_PKEY_*` functions used in the ML-KEM-768 probe. They don’t require libssl.
