# clean up tmp


## Sessions

- **2026-10-18 09:11:49** — Clean up /tmp. Cleaned `/tmp` conservatively: applied the system’s 10 day cleanup policy and removed unused compiler scratch files older than 30 minutes, after checking they weren’t in use. The active build and runtime files remain. `/tmp` now uses about 6.2 GB of 31 GB. The cleanup freed roughly 230 MB; the remaining space is mostly recent build outputs and caches.
