# repair build guidance


## Recovered documents

- [repair3.md](recovered_repair3.md)

## Sessions

- **2026-10-18 10:49:08** — Update repair.md build guidance. Updated repair.md to retain the current build configuration and artifacts, batch changes before infrequent incremental builds and tests at major milestones, and defer dependent rebuilding until implementation ends. There is one change in Zfb.hh: a template deduction guide. ```cpp template <typename Storage> Builder(Storage &, unsigned = Wire::Align) -> Builder<Storage>; ``` It lets callers write: ```cpp Zfb::Builder builder{storage}; Zfb::Builder builder{storage, alignment}; ``` instead of explicitly spelling `Builder<decltype(storage)>`.
- **2026-10-18 14:44:47** — Update repair.md build guidance. Approximately 75% complete, estimated—not validated. Provider and daemon lifecycle changes are implemented; `Ztc::App` is in progress. Remaining work includes Agent/Hubd, the engine callback issue, final audits, then the deferred incremental build, tests, and Valgrind gate. Reviewed all9 intentional assertion-abort child logs. Their60 contexts total48,120 possible-loss bytes; every context is accounted for, with no invalid-access diagnostics. Normal parent1996582 reports0 errors and0 lost bytes.
- **2026-10-18 14:44:52** — Update repair.md build guidance. Approximately 75% complete, estimated—not validated. Provider and daemon lifecycle changes are implemented; `Ztc::App` is in progress. Remaining work includes Agent/Hubd, the engine callback issue, final audits, then the deferred incremental build, tests, and Valgrind gate. All six drain reposts now use plain lambdas. No remaining direct `ReadyFn` scheduler posts found in changed code. Corrected the earlier scheduler assumption in `/tmp/repair3-r6.md`; no builds or tests run.
- **2026-10-18 14:44:58** — Update repair.md build guidance. Approximately 75% complete, estimated—not validated. Provider and daemon lifecycle changes are implemented; `Ztc::App` is in progress. Remaining work includes Agent/Hubd, the engine callback issue, final audits, then the deferred incremental build, tests, and Valgrind gate. Final daemon memory gate passes: 11 executables, 33 TAP checks. All 11 parent logs show zero unsuppressed errors and zero definite/indirect/possible leaks. One named, reviewed OpenSSL conditional context was suppressed; no auxiliary logs. Evidence: `/tmp/repair3-daemon-memory-results.md`. No additional runs or source changes.
