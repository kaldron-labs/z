# zquic perf tuning


## Sessions

- **2026-11-17 18:18:06** — zquic perf tuning. On `main`. The audit is not yet complete. - 24 findings documented with repair changes in zquic_findings2.md. - Normal ACK updates use shared atomic publication in both directions; cross-thread posts remain exceptional. Full QIR completed: 176 cases, 94 passed, 78 unsupported, 4 peer defects; no zquic defects identified. | Pair | Passed | Unsupported | Peer defects | |---|---:|---:|---:| | zquic server / ngtcp2 client | 13 | 9 | 0 | | ngtcp2 server / zquic client | 13 | 9 | 0 | | zquic server / quiche client | 11 | 10 | 1 | | quiche server /…
- **2026-11-17 18:18:37** — zquic perf tuning. On `main`. The audit is not yet complete. - 24 findings documented with repair changes in zquic_findings2.md. - Normal ACK updates use shared atomic publication in both directions; cross-thread posts remain exceptional. Yes. The source pinned to the actual image revision explicitly implements silent local closure when validation timeouts remove the last path. Established: - `0x1` means `QUIC_STATUS_INVALID_STATE`, from sending on a disabled stream. - The interop app ignores canceled send completions and attempts another send.
