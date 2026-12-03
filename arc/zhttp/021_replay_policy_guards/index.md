# replay policy guards


## Sessions

- **2026-10-17 20:33:02** — Implemented replay-policy snapshotting and guards for redirects, retries, TLS unprocessed attempts, and H3 fallback. Added regression tests and documentation. The top-level build is still running; tests remain unverified. Completed `zhttp.md`, including native error mapping, H3 peer-abort lifetimes and deadline status delivery. `final()` remains nonblocking; `stop` owns draining. Full build, 146/146 h2spec tests, peer interoperability, ASan/LSan and focused Valgrind checks pass. One initial matrix failure did not reproduce.
