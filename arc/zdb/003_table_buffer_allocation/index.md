# table buffer allocation

## Artifacts

- [zdb_table_allocation.md](zdb_table_allocation.md) — Zdb outgoing table buffer allocation (formerly `arc/zdb_table_allocation.md`)

## Sessions

- **2026-11-18 15:16:57** — Align with current build setup. `zdb` now requests `TxTCP` for outgoing table buffers, preserves the requested allocation geometry, and returns an empty reference when the pool is exhausted. Pushed `e17faa9c3` to `origin/main`. The commit contains the `zdb` allocator fix and regression tests.
- **2026-11-18 15:18:27** — Align with current build setup. Added finite transport-pool and standalone allocation coverage to `ZdbFBTest`. The tests check the `TxTCP` request, size, alignment, count, table heap, envelope reservation, exhaustion, and buffer reuse. `git diff --check` passed. The parent agent is coordinating the build and test run.
