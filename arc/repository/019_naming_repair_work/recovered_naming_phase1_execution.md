# Phase 1 execution

2026-11-09: REBUILD.md Phase 1 completed with existing Clang debug
configuration (`CC=clang`, `CXX=clang++`, `-g -DZDEBUG`). Existing builds reused;
no clean, reconfiguration, or source changes required.

All commands used `python3 /tmp/naming-repair/make.py -C <directory> <target>`.
The wrapper acquires an implicit-job token, passes the shared GNU Make 4.4.1
FIFO jobserver through MAKEFLAGS, and returns its token after make exits.
The jobserver contains eight tokens total across all agents and recursive makes.

Each module's `all` target passed before running its `test/test` target:

| Module | Test binaries | Assertions | Result |
| --- | ---: | ---: | --- |
| zu | 42 | 974 | PASS |
| zm | 37 | 306 | PASS |
| zt | 17 | 394 | PASS |
| ze | 1 | 1 | PASS |
| zf | 12 | 352 | PASS |
| zi | 22 | 133 | PASS |
| zv | 3 | 38 | PASS |

`zi/test` initially failed inside the sandbox in socket/resolver tests.
The complete suite was rerun outside the sandbox and passed; no source fix
was necessary. `zv/test` also ran outside the sandbox. Expected negative-case
assertion/error diagnostics in zm/zi did not fail their suites. Build logs
contained no compiler warnings or errors.

No test/crash residue found under the seven modules; `logs/` was empty.
The seven Phase 1 modules are frozen at this verified state.
