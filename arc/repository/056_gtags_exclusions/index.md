# gtags exclusions


## Sessions

- **2026-12-01 15:39:41** — Updated scripts/gtags_hook.py to skip directories named exactly `build` or `review_context` at any depth. Verified that the hook skips both directories, still indexes eligible files in similarly named directories, and continues to ignore symlinks. `git diff --check` passed.
