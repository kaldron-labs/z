# zxdp mac and close


## Sessions

- **2026-11-16 19:07:10** — Fixed both FIXMEs and updated all dependent callers and documentation: - `mac()` returns `ZuBSpan`. - `close()` returns `ZuUnion<void, ZeException>`, preserving retry behavior. Diff checks pass. No rebuilds or tests run, as requested.
