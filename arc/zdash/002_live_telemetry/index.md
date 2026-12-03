# live telemetry


## Sessions

- [2026-12-02 22-16-12](../../../transcripts/rollout-2026-12-02T22-16-12-01a238d4-62c8-7192-9216-9ee7f2424489.jsonl) — `zdash` is open on the desktop, and `zumd`, `ztcagent`, and `ztchub` are running. I verified that the hub accepted the agent and that the dashboard displays live `zumd-local` telemetry, including heaps, threads, and databases. Only part of the accounting exists. `Ztcp` counts buffers and bytes submitted to the Tx queue and publishes them as `inCount` and `inBytes`. Those counters measure queue submissions, so a buffer counts before the socket accepts its bytes.
