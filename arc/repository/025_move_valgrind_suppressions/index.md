# move valgrind suppressions


## Sessions

- [2026-11-12 20-35-00](../../../transcripts/rollout-2026-11-12T20-35-00-01a1d178-8bf6-7813-bf91-456cb7341333.jsonl) — Move Valgrind suppressions. Moved the three root-level suppression files into `.valgrind/`, updated the documentation, and added them to `EXTRA_DIST`. Verified that Memcheck and Helgrind load them successfully. Valgrind doesn’t discover that directory automatically. Committed and pushed to `main`: `44296887f` — `Move shared Valgrind suppressions into .valgrind`. Unrelated changes were left untouched.
