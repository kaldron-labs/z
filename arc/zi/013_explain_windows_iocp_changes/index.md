# explain windows iocp changes


## Sessions

- [2026-11-03 10-13-25](../../../transcripts/rollout-2026-11-03T10-13-25-01a1a0e6-3bad-73f2-ac90-a28d0164296d.jsonl) — Explain Windows IOCP changes. The io_uring/buffer-ownership work spilled into IOCP in two ways: - Receive lifetime repairs: retain the submitted buffer until completion, prevent duplicate receives, and wait for receive/DisconnectEx completions before removing the connection. Implemented the split: - `ZiMultiplex_DEBUG` controls buffer provenance and copy/merge hooks. - `ZiMultiplex_BENCH` replaces `_DIAG` and uses ordinary buffer types. - Both flags enable combined observations. Updated callers and documentation. Verified all four flag combinations; the release build and 59 focused tests pass.
