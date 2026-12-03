# plock valgrind include


## Sessions

- [2026-10-17 13-46-22](../../../transcripts/rollout-2026-10-17T13-46-22-01a14a1d-1541-76f3-8075-9959c95abd61.jsonl) — Explain ZmPLock.hh Valgrind include. It supplies Helgrind annotations for the custom assembly ticket lock. These tell Valgrind when the mutex is initialized, acquired, released, and destroyed so Helgrind can recognize synchronization and avoid false race reports. The include is conditional: ZmPLock.hh:38 enables it only for `ZDEBUG` builds on non-Windows x86 with GCC-compatible compilers. That does mean those debug builds require Valgrind headers installed, even when you aren’t running Valgrind. Release builds don’t include it.
