# fragmented rest body


## Sessions

- [2026-11-03 22-31-08](../../../transcripts/rollout-2026-11-03T22-31-08-01a1a389-a017-7332-910f-d646d42b28b6.jsonl) — Both eight-way builds passed. Protocol, database and peer tests pass. Zum integration exposed a fragmented REST-body bug. The repair passes all 351 focused checks and is queued for rebuild after the current run finishes. Memory and performance gates remain pending. Source repairs are complete: - Removed `txLease`/`TxClaim` and restored one complete FIX buffer per transmission. - Replaced the bitmap with the contended `ZmHeap`-style recycling list. - Repaired telemetry, QUIC and FIX export copy paths. - Added the SQ/CQ lifetime comment. Updated uring.md with status and remaining work.
