# ziiocontext improvement plan

## Artifacts

- [iocontext.md](iocontext.md) — ZiIOContext improvement plan (formerly `arc/iocontext.md`)

## Sessions

- [2026-11-04 15-40-15](../../../transcripts/rollout-2026-11-04T15-40-15-01a1a737-d1de-7810-a3d6-d8071a034079.jsonl) — Evaluate ZiIOContext split. Yes. I would split it into `ZiRxContext` and `ZiTxContext`, with corresponding `ZiRxFn` and `ZiTxFn` callback types. The current code has sufficiently different contracts to justify that split. This is more than a naming preference. Reviewed and corrected iocontext.md. Clarified backend-specific Rx behavior, send-result semantics, packed-state resets, move behavior, and repository requirements for migration and testing. Reconfirmed the 72-byte Rx / 80-byte Tx candidate layouts. No remaining inconsistencies identified.
