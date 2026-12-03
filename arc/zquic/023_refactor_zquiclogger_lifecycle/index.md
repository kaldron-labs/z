# refactor zquiclogger lifecycle


## Sessions

- [2026-10-18 11-32-23](../../../transcripts/rollout-2026-10-18T11-32-23-01a14ec8-c770-7581-9cd8-9e3f9cedda0e.jsonl) — Refactor ZquicLogger lifecycle. Updated `ZquicLogger` to use `ZmEngine`, removing the condition variable and blocking shutdown path. App startup/shutdown now use callbacks; pending restarts wait for the writer to drain. Added restart and overflow-drain regression tests. Validation: all 20 zquic test binaries passed (176 tests). Logger tests passed Valgrind with zero errors or lost allocations.
