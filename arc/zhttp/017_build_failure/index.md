# build failure


## Sessions

- **2026-10-17 16:57:30** — Diagnose make -C zhttp failure. Reproduced: `ZhttpServer.cc:50` fails because `ServerCore::printQUICDiag()` has no matching declaration. The cause is include order: - ZhttpServer.hh:137 guards the declaration with `Zquic_DEBUG`, which is undefined when that header is parsed. Repaired the server diagnostic declaration and forwarding methods to be unconditional, matching the client. The backend debug guard remains. Verified: - `make -C zhttp -j4` passes. - All 233 unit tests pass with local socket access enabled. - `git diff --check` passes.
