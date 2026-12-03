# container derive macros


## Sessions

- [2026-12-01 18-07-07](../../../transcripts/rollout-2026-12-01T18-07-07-01a232c9-fc45-7400-85f6-97ead7b10a4d.jsonl) — Yes. `ZmPolyCacheDerive` is the strongest next candidate, followed by `ZmCacheDerive`. Both give the cache a short name, but their public `Node` and reference types still expose the internal hash and LRU template arguments. Fixed the const-correctness error and pushed `30418c6` to `origin/main`. The test now builds a mutable certificate name and sets it as both subject and issuer through OpenSSL’s setters. OpenSSL documentation `ZtlsRawHandshakeTest` built and passed with OpenSSL 4.1. It links against `libcrypto` and has no `libssl` dependency.
