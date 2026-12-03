# resume zfix work


## Recovered documents

- [zfix_plan.md](recovered_zfix_plan.md) — document snapshot from the [session](../../../transcripts/rollout-2026-10-28T16-23-27-01a18352-db51-70e3-82b3-988197f12c79.jsonl).

## Sessions

- [2026-10-28 16-23-27](../../../transcripts/rollout-2026-10-28T16-23-27-01a18352-db51-70e3-82b3-988197f12c79.jsonl) — Resume zfix work. Updated only assigned files: - `zfix_plan.md`: aligned queue prerequisites and transport/cancellation policy; retained Stage 8–9 gates. Configured SDK uses Clang ASan, RelWithDebInfo, shared SSL library, and the existing `sdk-asan/install` prefix. Update the cumulative patch/hash, apply an exact verified delta to configured sources, then build `quickfix` and install using the existing cache. Do not rerun the provisioning script—it reconfigures Release.
- [2026-10-28 16-23-37](../../../transcripts/rollout-2026-10-28T16-23-37-01a18353-01b0-70c3-aff9-b344ac20668e.jsonl) — Resume zfix work. Implemented generic queue repairs in the four assigned source/test files. Normal queue tests pass 72 scopes; Valgrind and focused sanitizer checks pass. All four negative controls fail at their intended assertions. Restored the original ProbeState and ProbeApp exactly. Removed logout masks, post-stop assertions, and stop-order alternation. The eight forced/graceful TCP rounds remain, using the original establishment checks and ASAN shutdown diagnostics. Source frozen; no builds or tests run.
- [2026-10-28 16-23-44](../../../transcripts/rollout-2026-10-28T16-23-44-01a18353-1b9b-7f30-893e-6bff15e3efcb.jsonl) — Resume zfix work. Implemented Rx Observe/watermark refactor and expanded sequence tests. - Rx: 17 scopes pass; three negative controls fail at intended assertions. - Rx footprint: 208→232 bytes; queue/node sizes unchanged; restoration allocates no nodes. SDK fix is sound: the atomic processing flag safely publishes worker cleanup, preserves polling behavior, and adds no state or ABI layout change. Patch hash matches the lock. The new probe’s callback oracle needs correction: forced stop does not guarantee every `onLogout`, and server-first stop can permit relogon.
