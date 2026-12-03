# commit zi zv


## Sessions

- [2026-11-24 10-38-54](../../../transcripts/rollout-2026-11-24T10-38-54-01a20d23-1aeb-7971-86bd-e71e741df72b.jsonl) — Commit zi, zv. Committed `c07fadc90`: Fix UDP TOS handling for IPv4-mapped dual-stack sockets. `zv` had no pending changes. Test validation was blocked by existing `plugin(...)` compilation errors in `ZiRxTest` and `ZiIOBufTest`. Committed `81e665f23` and pushed to `origin/main`, including the earlier UDP TOS commit. `ZiRxTest` and `ZiIOBufTest` both build and pass. Unrelated changes remain uncommitted.
