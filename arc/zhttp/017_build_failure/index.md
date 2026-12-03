# build failure


## Sessions

- [2026-10-17 16-57-30](../../../transcripts/rollout-2026-10-17T16-57-30-01a14acc-124f-7703-9e8c-37d5c7a15e6b.jsonl) — Diagnose make -C zhttp failure. Reproduced: `ZhttpServer.cc:50` fails because `ServerCore::printQUICDiag()` has no matching declaration. The cause is include order: - ZhttpServer.hh:137 guards the declaration with `Zquic_DEBUG`, which is undefined when that header is parsed. Repaired the server diagnostic declaration and forwarding methods to be unconditional, matching the client. The backend debug guard remains. Verified: - `make -C zhttp -j4` passes. - All 233 unit tests pass with local socket access enabled. - `git diff --check` passes.
