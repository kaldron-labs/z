# matrix test failure


## Sessions

- [2026-10-17 16-19-13](../../../transcripts/rollout-2026-10-17T16-19-13-01a14aa9-076b-7b30-9b2e-b83862df9e63.jsonl) — Diagnose zhttpmatrix test failure. The failure is caused by missing test prerequisites: - `caddy` is absent from `PATH`. - `/usr/bin/curl` lacks HTTP/3 support. The test requires `HTTP3`, `ngtcp2`, and `nghttp3`. Exposed `ServerCore::printQUICDiag()` and connected its backend callback. QIR completed with `-Q` enabled: - 22 passed - 2 unsupported: msquic HTTP/3, both directions - 0 failed Ran handshake, transfer, and HTTP/3 against ngtcp2, quiche, quic-go, and msquic in both directions. Report and logs.
