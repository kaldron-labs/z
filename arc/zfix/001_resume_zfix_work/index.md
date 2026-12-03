# resume zfix work


## Recovered documents

- [zfix_plan.md](recovered_zfix_plan.md)

## Sessions

- **2026-10-28 16:23:27** — Resume zfix work. Updated only assigned files: - `zfix_plan.md`: aligned queue prerequisites and transport/cancellation policy; retained Stage 8–9 gates. Configured SDK uses Clang ASan, RelWithDebInfo, shared SSL library, and the existing `sdk-asan/install` prefix. Update the cumulative patch/hash, apply an exact verified delta to configured sources, then build `quickfix` and install using the existing cache. Do not rerun the provisioning script—it reconfigures Release.
- **2026-10-28 16:23:37** — Resume zfix work. Implemented generic queue repairs in the four assigned source/test files. Normal queue tests pass 72 scopes; Valgrind and focused sanitizer checks pass. All four negative controls fail at their intended assertions. Restored the original ProbeState and ProbeApp exactly. Removed logout masks, post-stop assertions, and stop-order alternation. The eight forced/graceful TCP rounds remain, using the original establishment checks and ASAN shutdown diagnostics. Source frozen; no builds or tests run.
- **2026-10-28 16:23:44** — Resume zfix work. Implemented Rx Observe/watermark refactor and expanded sequence tests. - Rx: 17 scopes pass; three negative controls fail at intended assertions. - Rx footprint: 208→232 bytes; queue/node sizes unchanged; restoration allocates no nodes. SDK fix is sound: the atomic processing flag safely publishes worker cleanup, preserves polling behavior, and adds no state or ABI layout change. Patch hash matches the lock. The new probe’s callback oracle needs correction: forced stop does not guarantee every `onLogout`, and server-first stop can permit relogon.
