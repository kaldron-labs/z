# update rebuild md zxdp zutcp


## Sessions

- [2026-11-19 16-44-35](../../../transcripts/rollout-2026-11-19T16-44-35-01a1f4b2-1d15-73b3-9d8d-2d83b0a03ade.jsonl) — Update REBUILD.md: zxdp, zutcp. Updated REBUILD.md with Linux-only Phase 19 for `zxdp` and Phase 20 for `zutcp`. The new phases document build order, concurrent scheduling, unit and integration tests, and `zutcp` interoperability testing against Linux kernel TCP. `git diff --check` passed. Committed REBUILD.md as `df513ea1f`. `zxdp` and `zutcp` now precede `zfix`, whose benchmark step compares kernel TCP, AF_XDP, and DPDK when enabled. Verified phase dependencies and document links. Benchmarks were not run.
