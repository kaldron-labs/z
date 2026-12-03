# clarify zutcp dependency


## Sessions

- [2026-11-21 17-42-37](../../../transcripts/rollout-2026-11-21T17-42-37-01a1ff33-f2dc-71e3-bdb6-06e7a6dfbbe6.jsonl) — Clarify zutcp dependency. Implemented four simplifications: - Removed nested socket-send dispatch by exposing ZiTx’s direct queue setup. - Replaced two packet-reservation queues with one queue and a cursor. - Removed redundant stream headroom state and allocation wrapper. Stopped Phase 7 and all 13 owned build processes; no remaining processes, network namespaces or new test residue. Completed: - Phase 5: unit, AF_XDP and DPDK checks passed. - Phase 6: 319 unit tests, 98 integration tests, 36 kernel interop cases and all four UDP fixture combinations passed.
