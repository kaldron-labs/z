# picotls hmac dependency


## Sessions

- [2026-11-13 23-08-12](../../../transcripts/rollout-2026-11-13T23-08-12-01a1d72b-29bb-73e2-9cac-df9504e18e53.jsonl) — Verify zpicotls HMAC dependency. Yes. HMAC-SHA256 is provided by OpenSSL’s `libcrypto` on both Linux and Windows, and OpenSSL is already a required dependency of `ztls`. The current ZtlsHMAC.hh calls `Backend::hmac_create()` and uses picotls hash contexts. Both stay. `<openssl/evp.h>` declares cryptographic APIs provided by libcrypto, including the `EVP_PKEY_*` functions used in the ML-KEM-768 probe. They don’t require libssl.
