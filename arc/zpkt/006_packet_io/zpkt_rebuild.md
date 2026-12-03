# Goal

Build and test `zutcp`, `zfix` and their prerequisites in the current configuration. Phase numbers follow [REBUILD.md](REBUILD.md).

IMPORTANT use current build configuration only; other build configurations are out of scope
- skip modules that would be skipped by top-level `Makefile.am`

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

# Phase 5 - depends on Phase 1 (Linux only)

1. build `zpkt` and run its unit tests (`make -C zpkt/test test`)
2. run the [Zpkt integration tests](zpkt/itest/README.md) with the documented
   private network fixtures and include DPDK coverage when enabled
   - root cause diagnose and repair any defects

IMPORTANT: Phase 5 is frozen once it has completed
- subsequent phases should NOT modify `zpkt`

# Phase 6 - depends on Phases 2, 3, 5 (Linux only)

1. build `zutcp` and run its unit tests (`make -C zutcp/test test`)
2. run the [Zutcp integration tests](zutcp/itest/README.md) with the documented
   private network fixtures, including the Ztcp and Ztls application drivers
   and DPDK coverage when enabled
3. run the [independent kernel TCP interoperability suite](zutcp/interop/README.md)
   - root cause diagnose and repair any defects

# Phase 7 - depends on Phases 2, 3, and Phase 6 when enabled

1. build and run test suites for `zfix` (`make -C .../test test`)
  - root cause diagnose and repair any defects

2. on Linux, build `zfixbench` (`make -C zfix/bench zfixbench`) and compare
   kernel TCP and AF_XDP, plus DPDK when enabled in the current build
   configuration. Use the [Zfix benchmark instructions](zfix/bench/README.md#managed-plain-fix-over-tcp).

# Phase Concurrency

- Phases 2, 3, and 5 can run concurrently after Phase 1
