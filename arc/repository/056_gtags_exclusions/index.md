# gtags exclusions


## Sessions

- [2026-12-01 15-39-41](../../../transcripts/rollout-2026-12-01T15-39-41-01a23243-00dd-74b3-874f-be7fd818796d.jsonl) — Updated scripts/gtags_hook.py to skip directories named exactly `build` or `review_context` at any depth. Verified that the hook skips both directories, still indexes eligible files in similarly named directories, and continues to ignore symlinks. `git diff --check` passed.
