# clarify zquic ontx naming


## Sessions

- [2026-11-09 18-41-26](../../../transcripts/rollout-2026-11-09T18-41-26-01a1c19d-7db7-70d3-ba7b-dbbda6681596.jsonl) — Clarify zquic onTx naming. The only `onTx` is a test helper in ZquicStreamTest.cc. It posts work to the real Tx thread and blocks until it finishes, so subsequent test checks can safely inspect the results. That differs from both standard dispatch methods: - `txRun`: always queues work asynchronously. - `txInvoke`: runs inline when already on Tx; otherwise queues asynchronously. Your naming concern is fair: `onTx` hides the blocking behavior. These calls should use `ZmBlock` around the standard `txRun`, or the helper should have an explicit name such as `txRunAndWait`.
