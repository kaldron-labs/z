# zxdp mac and close


## Sessions

- [2026-11-16 19-07-10](../../../transcripts/rollout-2026-11-16T19-07-10-01a1e5c1-9145-73e3-b158-b4318e503f86.jsonl) — Fixed both FIXMEs and updated all dependent callers and documentation: - `mac()` returns `ZuBSpan`. - `close()` returns `ZuUnion<void, ZeException>`, preserving retry behavior. Diff checks pass. No rebuilds or tests run, as requested.
