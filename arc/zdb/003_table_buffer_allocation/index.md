# table buffer allocation

## Artifacts

- [zdb_table_allocation.md](zdb_table_allocation.md) — Zdb outgoing table buffer allocation (formerly `arc/zdb_table_allocation.md`)

## Sessions

- [2026-11-18 15-16-57](../../../transcripts/rollout-2026-11-18T15-16-57-01a1ef3b-8353-7711-afd3-8195cb062c5d.jsonl) — Align with current build setup. `zdb` now requests `TxTCP` for outgoing table buffers, preserves the requested allocation geometry, and returns an empty reference when the pool is exhausted. Pushed `e17faa9c3` to `origin/main`. The commit contains the `zdb` allocator fix and regression tests.
- [2026-11-18 15-18-27](../../../transcripts/rollout-2026-11-18T15-18-27-01a1ef3c-e4a8-79b0-8443-f902979b6d63.jsonl) — Align with current build setup. Added finite transport-pool and standalone allocation coverage to `ZdbFBTest`. The tests check the `TxTCP` request, size, alignment, count, table heap, envelope reservation, exhaustion, and buffer reuse. `git diff --check` passed. The parent agent is coordinating the build and test run.
