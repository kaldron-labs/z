# telemetry browser

## Artifacts

- [zdash.md](zdash.md) — Restore zdash telemetry browsing (formerly `arc/zdash.md`)

## Sessions

- [2026-11-25 00-09-01](../../../transcripts/rollout-2026-11-25T00-09-01-01a21008-cb3a-7d81-b873-cbf03413a177.jsonl) — Remove CxnTelemetry from ztc. Deleted `CxnTelemetry` from the Ztc wire schema and removed socket rows from `zdash`. Multiplexers now appear as leaves. Link and pool queue telemetry remains available. Fixed `ZtcHubRxTest`. Its packet copy ran inside a debug-only assertion, so release builds skipped it. All 48 Ztc unit tests now pass, along with the interoperability, dashboard, and focused dependent-module tests. Pushed commit `0233a1d03` and the eight earlier commits to `origin/main`.
