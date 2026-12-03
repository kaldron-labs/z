# guideline audit

## Artifacts

- [findings.md](findings.md) — zhttp/src guideline audit (formerly `arc/zhttp20/findings.md`)
- [repair.md](repair.md) — Repair plan for the zhttp/src audit (formerly `arc/zhttp20/repair.md`)
- [lifecycle_consolidation_with_zmengine.md](lifecycle_consolidation_with_zmengine.md) — Lifecycle consolidation with ZmEngine (formerly `arc/zhttp20/repair2.md`)
- [repair_plan_for_the_repair_review_follow_up.md](repair_plan_for_the_repair_review_follow_up.md) — Repair plan for the repair-review follow-up (formerly `arc/zhttp20/repair3.md`)

## Sessions

- [2026-11-02 18-25-08](../../../transcripts/rollout-2026-11-02T18-25-08-01a19d82-0e57-72e2-a618-d80aa1ad9a22.jsonl) — Parallel execution is underway. TCP/TLS, QUIC, and database migrations are implemented but awaiting verification; HTTP/WebSocket work is active. Configure integration and the first zi release build passed with io_uring disabled by the sandbox probe. Found and fixed an additional HTTP teardown use-after-free: a moved drain-callback array retained a stale view. Both regression tests pass, all four WebSocket peer runs complete, and the native crash reproducer passes Memcheck. Full builds and queued HTTP/3/dependent validation continue.
- [2026-11-30 11-20-38](../../../transcripts/rollout-2026-11-30T11-20-38-01a22c2f-7a92-79e2-ae20-d925cc4ae535.jsonl) — Lowercase docs filenames. Committed as `75dd3d382`. Lowercased 12 filenames under `docs`, updated references across the repository, and kept every `README.md` filename uppercase. The commit includes `docs/zconfig.md` and the move from `REBUILD.md` to `docs/rebuilding.md`. Verified 976 Markdown link destinations, including links in 20 READMEs. Some archived links still point to old section headings. Separate installer edits remain outside the commit.
