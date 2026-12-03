# audit zrest assertion usage


## Recovered documents

- [repair2.md](recovered_repair2.md)

## Sessions

- **2026-10-18 10:36:01** — Audit zrest assertion usage. I found two shutdown issues in the `zrest` diff: - High: The new `ZmAssert` calls in ZrestClient.hh and ZrestServer.hh abort debug processes on a lifecycle error and disappear in release builds. Updated repair2.md with milestone-only incremental builds, artifact reuse, dependent rebuilds deferred until implementation completion, and sparse Valgrind use with a final gate. Alternate configurations, compilers, platforms, ASan/LSan, gcc, and MinGW are explicitly out of scope. No builds or tests run.
