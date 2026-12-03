# Goal

Execute Phases 1-5 (see below), exploiting concurrency (see below).

IMPORTANT use clang release build only; asan, lsan, gcc, mingw, arm are all out of scope

IMPORTANT re-use builds, don't `make clean` unnecessarily

IMPORTANT batch rebuilds, they are expensive

IMPORTANT use subagents

IMPORTANT use a make jobserver with concurrency: 8 across all subagents

IMPORTANT keep `/tmp` clean, remove residue once each phase is complete

IMPORTANT keep worktree clean, remove test and crash residue once each phase is complete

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

IMPORTANT: Phase 1 is frozen once it has completed
- subsequent phases should NOT modify `zu`, `zm`, `zt`, `ze`, `zf`, `zi`, `zv`

# Phase 2 - depends on Phase 1

1. build and run test suites for `ztcp` (`make -C .../test test`)
  - root cause diagnose and repair any defects

IMPORTANT: Phase 2 is frozen once it has completed
- subsequent phases should NOT modify `ztcp`

# Phase 3 - depends on Phase 1

1. build and run test suites for `zdbus` (`make -C .../test test`)
  - root cause diagnose and repair any defects

2. build and run test suites for `ztls` (`make -C .../test test`)
  - root cause diagnose and repair any defects

IMPORTANT: Phase 3 is frozen once it has completed
- subsequent phases should NOT modify `zdbus`, `ztls`

# Phase 4 - depends on Phases 2, 3

1. build and run test suites for `zpkt`, `zutcp` (`make -C .../test test`)
  - root cause diagnose and repair any defects

# Phase 5 - depends on Phases 2, 3, 4

1. build and run test suites for `zfix` (`make -C .../test test`)
  - root cause diagnose and repair any defects

2. build and run test suites for `zfix`, but using `zutcp`/`zpkt` instead of kernel TCP stack
  - root cause diagnose and repair any defects

3. build and run `zfix` interoperability and benchmarks
  - compare all four Zfix/QuickFIX client/server pairings under kernel TCP and
    Zutcp/Zpkt selections, using matched private veth settings for both stacks
  - use the existing separate-process order/ack/fill workload with one and 128
    connections; report order-to-ack and order-to-fill latency and throughput
  - retain repeated runs and their raw evidence

# Phase Concurrency

- Phases 2, 3 can be concurrent
- Phases 4, 5 can be concurrent
