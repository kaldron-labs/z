# fix libck bug in zmspinlock


## Sessions

- [2026-10-17 13-58-48](../../../transcripts/rollout-2026-10-17T13-58-48-01a14a28-76ae-77e1-823b-5f14b8668229.jsonl) — Fix libck bug in ZmSpinLock. Reproduced with `make -C zm`, using installed libck `0.7.2-5ubuntu2`. Compilation of `ZmRingTest3.cc` fails in four places: - `spinlock/clh.h:81` - `spinlock/hclh.h:91,110` - `spinlock/mcs.h:100` Each assigns `ck_pr_fas_ptr()`’s `void *` result to a typed pointer without a… Changed zmlockbench.cc to include `<spinlock/ticket.h>` directly. `make -C zm -j4` now succeeds. The benchmark smoke run and `git diff --check` also passed.
