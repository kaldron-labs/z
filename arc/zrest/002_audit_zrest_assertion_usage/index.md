# audit zrest assertion usage


## Recovered documents

- [repair2.md](recovered_repair2.md) — document snapshot from the [session](../../../transcripts/rollout-2026-10-18T10-36-01-01a14e95-2afc-7971-9507-e60b79f3d75b.jsonl).

## Sessions

- [2026-10-18 10-36-01](../../../transcripts/rollout-2026-10-18T10-36-01-01a14e95-2afc-7971-9507-e60b79f3d75b.jsonl) — Audit zrest assertion usage. I found two shutdown issues in the `zrest` diff: - High: The new `ZmAssert` calls in ZrestClient.hh and ZrestServer.hh abort debug processes on a lifecycle error and disappear in release builds. Updated repair2.md with milestone-only incremental builds, artifact reuse, dependent rebuilds deferred until implementation completion, and sparse Valgrind use with a final gate. Alternate configurations, compilers, platforms, ASan/LSan, gcc, and MinGW are explicitly out of scope. No builds or tests run.
