# fix anonymous heap strings


## Sessions

- [2026-11-19 14-11-08](../../../transcripts/rollout-2026-11-19T14-11-08-01a1f425-9dc0-7440-82a3-7505f8e2ff6a.jsonl) — Fix anonymous heap strings. Fixed all 31 occurrences in `fixstrings.tsv` across 14 source files. String uses now reference named `ZuDerive` types, reusing existing definitions where applicable. Removed the DNS parser’s unused string output. Committed 30 of the 31 fixes in `06f3ecc42` (`Use named heaps for owned strings`). The final fix remains in Zxdp.hh because it modifies a struct introduced by the uncommitted DPDK work. The commit passed `git show --check`. No rebuild or tests were run.
