# zquic perf tuning


## Sessions

- [2026-11-17 18-18-06](../../../transcripts/rollout-2026-11-17T18-18-06-01a1eabb-00ab-7df1-b05f-060e3070912d.jsonl) — zquic perf tuning. On `main`. The audit is not yet complete. - 24 findings documented with repair changes in zquic_findings2.md. - Normal ACK updates use shared atomic publication in both directions; cross-thread posts remain exceptional. Full QIR completed: 176 cases, 94 passed, 78 unsupported, 4 peer defects; no zquic defects identified. | Pair | Passed | Unsupported | Peer defects | |---|---:|---:|---:| | zquic server / ngtcp2 client | 13 | 9 | 0 | | ngtcp2 server / zquic client | 13 | 9 | 0 | | zquic server / quiche client | 11 | 10 | 1 | | quiche server /…
- [2026-11-17 18-18-37](../../../transcripts/rollout-2026-11-17T18-18-37-01a1eabb-7aaa-73f2-8b22-c2640e5fd2ff.jsonl) — zquic perf tuning. On `main`. The audit is not yet complete. - 24 findings documented with repair changes in zquic_findings2.md. - Normal ACK updates use shared atomic publication in both directions; cross-thread posts remain exceptional. Yes. The source pinned to the actual image revision explicitly implements silent local closure when validation timeouts remove the last path. Established: - `0x1` means `QUIC_STATUS_INVALID_STATE`, from sending on a disabled stream. - The interop app ignores canceled send completions and attempts another send.
