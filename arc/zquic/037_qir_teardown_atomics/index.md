# qir teardown atomics


## Sessions

- [2026-11-28 23-01-49](../../../transcripts/rollout-2026-11-28T23-01-49-01a22464-b4bc-75e0-bd2b-8e485d9623db.jsonl) — Enumerate QIR teardown atomic loads. For a QIR HQ server with qlog enabled, shutdown follows `server.stop() → ZquicLogger::close() → stopIdle() → server.final()` (QIR call site, hub teardown). Pushed `4f1bdb1b7` to `origin/main`.
