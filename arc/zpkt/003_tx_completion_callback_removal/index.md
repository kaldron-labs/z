# tx completion callback removal


## Sessions

- **2026-11-16 19:23:15** — Fixed: restored the relevant `0cb605fc4` changes, removing `txCompleted`, its callback type, and callers. Restored caller/kernel lease bookkeeping and regression cases while preserving your existing edits. No callback references remain in `zxdp`; `git diff --check` passes. No files were added or staged. Both remaining changes are unstaged; `main` and `origin/main` are already synchronized at `c98822c6`.
