# tx completion callback removal


## Sessions

- [2026-11-16 19-23-15](../../../transcripts/rollout-2026-11-16T19-23-15-01a1e5d0-49ab-7192-b0b2-8a402fee8bb1.jsonl) — Fixed: restored the relevant `0cb605fc4` changes, removing `txCompleted`, its callback type, and callers. Restored caller/kernel lease bookkeeping and regression cases while preserving your existing edits. No callback references remain in `zxdp`; `git diff --check` passes. No files were added or staged. Both remaining changes are unstaged; `main` and `origin/main` are already synchronized at `c98822c6`.
