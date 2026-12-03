# Goal

Execute Phases 1-12 (see below), exploiting concurrency (see below).

IMPORTANT use clang debug only; asan, lsan, gcc, mingw, arm are all out of scope

IMPORTANT re-use builds, don't `make clean` unnecessarily

IMPORTANT batch rebuilds, they are expensive

IMPORTANT use subagents

IMPORTANT use a make jobserver with concurrency: 8 across all subagents

IMPORTANT you have authorization for full access to network and system outside sandbox
- run listeners and other code outside sandbox
- run debugging and ptrace outside sandbox
- work autonomously, do **not** prompt interactively

IMPORTANT use valgrind for debugging memory corruption
- if valgrind is needed, run it outside the sandbox

# Phase 1

1. build `zu`, `zm`, `zt`, `ze`, `zf`, `zi`, `zv`

2. run test suites for `zu`, `zm`, `zt`, `ze`, `zf`, `zi`, `zv` (`make -C .../test test`)
  - root cause diagnose and repair any defects

IMPORTANT: Phase 1 is frozen once Phase 1 has completed
- subsequent phases should NOT modify `zu`, `zm`, `zt`, `ze`, `zf`, `zi`, `zv`

# Phase 2 - depends on Phase 1

1. build and run test suites for `ztcp` (`make -C .../test test`)
  - root cause diagnose and repair any defects

IMPORTANT: Phase 2 is frozen once Phase 1 has completed
- subsequent phases should NOT modify `ztcp`

# Phase 3 - depends on Phase 1

1. build and run test suites for `zdbus` (`make -C .../test test`)
  - root cause diagnose and repair any defects

2. build and run test suites for `ztls` (`make -C .../test test`)
  - root cause diagnose and repair any defects

IMPORTANT: Phase 3 is frozen once Phase 1 has completed
- subsequent phases should NOT modify `zdbus`, `ztls`

# Phase 4 - depends on Phases 2, 3

1. build and run test suites for `zquic` (`make -C .../test test`)
  - root cause diagnose and repair any defects

# Phase 5 - depends on Phases 2, 3

1. build and run test suites for `zfix` (`make -C .../test test`)
  - root cause diagnose and repair any defects

# Phase 6 - depends on Phase 4

1. build and run test suites for `zhttp` (`make -C .../test test`)
  - root cause diagnose and repair any defects

2. build and run the QIR interoperability suite
  - root cause diagnose and repair any defects

# Phase 7 - depends on Phase 6

1. build and run test suites for `zws` (`make -C .../test test`)
  - root cause diagnose and repair any defects

# Phase 8 - depends on Phase 6

1. build and run test suites for `zfb` (`make -C .../test test`)
  - root cause diagnose and repair any defects

# Phase 9 - depends on Phase 6

1. build and run test suites for `zpb` (`make -C .../test test`)
  - root cause diagnose and repair any defects

2. build and run test suites for `zgrpc` (`make -C .../test test`)
  - root cause diagnose and repair any defects

# Phase 10 - depends on Phase 7

1. build and run test suites for `zrest` (`make -C .../test test`)
  - root cause diagnose and repair any defects

# Phase 11 - depends on Phase 7

1. build and run test suites for `zjrpc` (`make -C .../test test`)
  - root cause diagnose and repair any defects

2. build and run test suites for `zmcp` (`make -C .../test test`)
  - root cause diagnose and repair any defects

# Phase 12 - depends on Phases 2, 3

1. build and run test suites for `zdb` (`make -C .../test test`)
  - root cause diagnose and repair any defects

# Phase Concurrency

- Phases 2, 3 can be concurrent
- Phases 4, 5 can be concurrent
- Phases 7, 8, 9 can be concurrent
- Phases 10, 11 can be concurrent
- Phase 12 can be concurrent with any phases that follow 2 and 3
