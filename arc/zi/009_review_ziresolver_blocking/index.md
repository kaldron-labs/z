# review ziresolver blocking


## Sessions

- [2026-10-18 09-34-46](../../../transcripts/rollout-2026-10-18T09-34-46-01a14e5d-1a71-71a0-b8bf-564c8b2adb87.jsonl) — Review ZiResolver blocking. Found one new deadlock and two existing hazards relevant to your concern. 1. [P1] Shutdown can deadlock after stop completion. final_() holds `m_lock` while deleting the scheduler, which joins its control thread. Repaired in ZiResolver: - Asynchronous startup/shutdown, with explicit `startSync()`/`stopSync()` waits. - Callbacks and scheduler joins execute outside the lifecycle lock. - Added regression tests and updated callers using Z conventions. Clang debug validation passed: all 15 resolver subtests and `ZiIPTest`.
