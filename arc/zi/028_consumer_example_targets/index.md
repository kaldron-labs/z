# consumer example targets


## Sessions

- [2026-12-02 00-07-40](../../../transcripts/rollout-2026-12-02T00-07-40-01a23414-1130-7f43-90cc-8171e47c5a50.jsonl) — The `consumer` profile now enables example targets for selected components by default. Examples build on request, for example with `cmake --build build/clang-release --target zi-examples`. Built all five Zi examples on Linux and verified that `Z_EXAMPLE_MODULES` still overrides the default selection. Committed and pushed as `a9a0b6c` to `origin/main`. The existing `TODO.md` edit stayed out of the commit.
