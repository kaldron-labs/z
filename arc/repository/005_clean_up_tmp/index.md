# clean up tmp


## Sessions

- [2026-10-18 09-11-49](../../../transcripts/rollout-2026-10-18T09-11-49-01a14e48-16fa-7363-b2d4-b6d0acd44a64.jsonl) — Clean up /tmp. Cleaned `/tmp` conservatively: applied the system’s 10 day cleanup policy and removed unused compiler scratch files older than 30 minutes, after checking they weren’t in use. The active build and runtime files remain. `/tmp` now uses about 6.2 GB of 31 GB. The cleanup freed roughly 230 MB; the remaining space is mostly recent build outputs and caches.
