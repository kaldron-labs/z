# engine lifecycle


## Recovered documents

- [zutcp_repair3.md](recovered_zutcp_repair3.md) — document snapshot from the [session](../../../transcripts/rollout-2026-11-18T14-01-01-01a1eef6-000f-7753-bc96-88b5ef8964f3.jsonl).

## Sessions

- [2026-11-18 14-01-01](../../../transcripts/rollout-2026-11-18T14-01-01-01a1eef6-000f-7753-bc96-88b5ef8964f3.jsonl) — Implemented for both instances: - `init` required before `start`; rejected while active. - Idempotent `init` and `final`. - `ZmEngine` governs start/stop transitions. - Stop completes after I/O drains. - `final` requires stopped state and runs from destructors. Both suites passed: - Ztcp/Ztls application integration: 8/8, two drivers, native/kernel IPv4/IPv6. - Independent kernel TCP interoperability: 36/36. Logs: - `/tmp/z-repair-verify/zutcp-app.tap.log` - `/tmp/z-repair-verify/zutcp-interop.tap.log` Both processes exited successfully.
