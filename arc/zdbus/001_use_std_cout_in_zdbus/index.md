# use std cout in zdbus


## Sessions

- [2026-10-18 11-40-21](../../../transcripts/rollout-2026-10-18T11-40-21-01a14ed0-1307-7010-bfea-69971bc82aed.jsonl) — Use std::cout in zdbus. Replaced all three `zdbus` stdout writes with `std::cout` and removed the `[[maybe_unused]]` declarations. The peer’s `READY` line is explicitly flushed so the test harness can read it promptly. The affected targets build, both test suites pass, and `git diff --check` is clean. The codebase audit found one remaining stdout helper in zdbusbus.cc and five direct stdout writes in zdbslbench.cc. I changed them to `std::cout` and changed the benchmark’s direct stderr diagnostic to `std::cerr`.
