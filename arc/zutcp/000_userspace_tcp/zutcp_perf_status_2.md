# Zutcp performance comparison close-out

Updated 2026-11-16. The user replaced the expanded acceptance/pilot scope with a
small reproduction of the existing kernel versus Zutcp comparison and close-out.
See zutcp_perf.md for the current scope. Earlier diagnostic campaign requirements
and future work proposals are superseded; they are not remaining obligations.

Deleted full-pilot-readiness/, next-after-frontier.md and acceptance-readiness.md,
including the archive/compression/restore tooling and expanded pilot drafts.
Production transport code remains unchanged. Historical completed results remain
available, including zutcp/bench/MILESTONE.md and its compact results JSON.

Completed: 16 runs across 1/pipeline1 and 128/pipeline32 connections, both IP
families, kernel/kernel versus Zutcp/Zutcp, two reversed-order repetitions.
All 2,064,000 measured replies passed exact delivery, with 32 clean endpoint
drains. No benchmark processes or fixture namespaces remain. No raw sample files
or packet captures were retained.

| Connections | Family | Throughput gain | Median RTT reduction |
|---:|---|---:|---:|
| 1 | IPv4 | 56.0–56.9% | 36.3–36.8% |
| 1 | IPv6 | 59.8–60.2% | 37.6–37.7% |
| 128 | IPv4 | 15.2–17.4% | 13.1–15.4% |
| 128 | IPv6 | 10.7–25.0% | 8.3–21.2% |

Ranges cover both matched repetitions. P99 RTT improved in every pair. P99.99
was lower or at most 6.7% above kernel in every pair; one-connection runs have
only 2000 samples, so this is an observed near-maximum, not a precise tail estimate.

The benchmark gained one final aggregate field, p9999_ns; measured-path and
transport code were unchanged. A reporting-only FIFO attempt failed before
producing latency metrics and is retained separately; no results were selected
or retried based on performance.

See the [report](../../../zutcp/bench/MILESTONE.md#reproduction-and-close-out--2026-11-16)
and [aggregate results](../../../zutcp/bench/results/2026-11-16-reproduction.json).
Status: complete and closed. No further campaign is required.
