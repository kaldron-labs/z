# explain public allocbuf naming


## Sessions

- [2026-10-17 20-19-06](../../../transcripts/rollout-2026-10-17T20-19-06-01a14b84-a5a5-79b2-922f-eb1410c1c9ac.jsonl) — Explain public allocBuf_ naming. It’s a naming inconsistency. `Writer::allocBuf_` simply forwards to `WriterOps::alloc`; it isn’t an internal hook or a distinct on-thread entry point. `Writer` operations already run synchronously on the destination’s Tx shard, including `flush()`, `reserve()`, and `commit()`. Committed and pushed to `origin/main`: `f6f9050b` — `zhttp: rename Writer allocBuf`. Includes the existing `zhttp.md` design edits.
