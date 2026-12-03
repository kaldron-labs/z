# clarify io uring lock usage


## Sessions

- [2026-11-03 09-29-43](../../../transcripts/rollout-2026-11-03T09-29-43-01a1a0be-38f9-76c1-9e28-c0391b58ca4c.jsonl) — Clarify io_uring lock usage. Added `URingLock = ZmLock` and `URingGuard = ZmGuard<URingLock>` in ZiMultiplex.cc, and updated all five callers. The lock protects the allocator-to-loop lifetime association. Allocator destruction can occur off-shard while the loop is stopping. Implemented asynchronous allocator unbinding in ZiMultiplex.cc. - Removed the global association lock and destructor-time waiting. - Added shard-owned binding lists and terminal-CQE drain before detach. - Ordered global shutdown through Rx, then Tx. - Updated TLS/QUIC teardown callers and added detach/rebind tests.
