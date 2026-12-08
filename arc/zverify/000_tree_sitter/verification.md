# Tree-sitter migration results

## What changed

The contributor verifier uses `web-tree-sitter@0.27.2` and the WASM grammar
from `tree-sitter-cpp@0.23.4`. Its 48 rule IDs include 23 formerly backed by
Clang. Rules inspect authored C++ and recognize local patterns and
declarations in reachable project headers. An ordinary callback argument
with unknown retention produces no finding. The verifier and maintained C++
sources have dropped the `@z{nr}` annotation.
[Rule migration](plan.md#rule-migration) · [Rule implementations](../../../tools/zverify/syntax-rules)

Each invocation shares a single parser and caches syntax for each canonical
path. Freshness depends on file bytes, the projection builder, the binding
and both WASM artifacts. Each process recomputes findings and include
resolution. A recovered tree can have an `ERROR` root. Full-module testing
caught four such files in Zm being reparsed on a warm run. The cache reader
now accepts valid projections with either root kind.
[Cache implementation](../../../tools/zverify/tree-sitter) · [Regression fixture](../../../tools/zverify/test/tree-sitter-test)

## Benchmark procedure

The Linux host had an AMD Ryzen 9 5900HS with 16 logical CPUs, Linux
7.3.6-arch1-1, Node.js 26.13.1 and Git 2.56.1. The historical verifier
used Clang 23.1.5, GNU Global 6.7 and Universal Ctags 6.2.1. Both verifiers
ran outside the input checkouts. The installed Tree-sitter package was
`pnpm-7be206d02b79fc0c330f`. The input and historical verifier were
pinned to `4a4c83eef7eb8287135e5d58ce49385c681ef3de`.

For each pair, create a detached worktree at the pin. Time
`node "$cli" --root "$checkout" --norc --jobs 1 --json` with the selection
below, using a monotonic wall clock. Run the same command in a new process
with the cache intact, then remove the worktree. Repeat five times per
selection and verifier. Exit 1 denotes a completed audit with proven
findings. Exit 2 invalidates the run.

- Zi used `--change 8157904fcbaf4bf956b82ab85f2d4b549c258c4f zi/test`.
- Zm used `--module zm`. A standalone Clang run exited 2 on
  `zm/test/ZmHeapTest.cc` and was excluded. The corrected Clang command
  also took `--compile-commands` pointing to an external one-entry database.
  Its working directory was the input checkout and its arguments were
  `clang++ -std=gnu++23 -fconstexpr-steps=10000000 -Wno-unknown-warning-option
  -D_REENTRANT -D_GNU_SOURCE -I $view -I $view/zof -DZM_EXPORTS
  -DZmHeap_TEST -I zm/test -c zm/test/ZmHeapTest.cc`, where
  `$view` was the checkout's `.zverify/include/62bff808ecf02909e575bf06`.
  The historical CLI added its syntax-only flags and used its standalone
  defaults for every other translation unit. [ZmHeapTest build flags](https://github.com/kaldron-labs/z/blob/4a4c83eef7eb8287135e5d58ce49385c681ef3de/zm/test/CMakeLists.txt#L16-L18)

## Timing and syntax reuse

Median wall-clock seconds over five independent cold/warm pairs follow.

| Selection | Cache | Clang (s) | Tree-sitter (s) | Speedup | Tree-sitter calls |
| --- | --- | ---: | ---: | ---: | ---: |
| Zi change | cold | 150.81 | 18.14 | 8.31× | 176 |
| Zi change | warm | 51.34 | 18.01 | 2.85× | 0 |
| Zm module | cold | 551.87 | 18.05 | 30.58× | 207 |
| Zm module | warm | 98.80 | 17.17 | 5.75× | 0 |

All ten Tree-sitter pairs returned identical file lists, findings, related
locations and diagnostics between processes. Cold runs parsed 176 files
for Zi and 207 for Zm. Warm runs loaded each one from the syntax cache.
Warm timings include rule evaluation, dependency resolution and JSON output.

## Changes in findings

On Zi, both verifiers flagged the single captures on lines 983, 984 and
989 of `zi/test/ZiMxLoopTest.cc`. Clang also flagged the single capture
behind the `ZiRxFn` spelling in `zi/src/ZiRx.hh` on line 184. Tree-sitter
missed that case and produced two review findings for `friend_member_access`
in `zm/src/ZmAtomic.hh`. Both selected eight files. Tree-sitter reached all
167 dependencies found by Clang, plus `zm/src/ZmObjectDebug.hh` and
`zm/src/ZmBackTracer.hh` through authored conditionals.
[ZiRx at the input revision](https://github.com/kaldron-labs/z/blob/4a4c83eef7eb8287135e5d58ce49385c681ef3de/zi/src/ZiRx.hh#L184)

On Zm, Tree-sitter selected 153 files and reached 59 dependencies. Its
eight `friend_member_access` review findings comprise two in
`zm/src/ZmAtomic.hh` and six in `zm/src/ZmTime.cc`. The corrected
Clang run reached the same 59 dependencies and reported no findings.
Review findings
appear as TAP TODOs. Neither uncertain access nor grammar recovery blocks
the audit. The JSON diagnostics retain source locations for inspection.

## Developer and provisioning checks

- `pnpm --dir tools/zverify lint` passed. The package suite passed 87 tests
  on Linux and 86 on native Windows, with one platform-specific skip in
  each run. The installed Windows launcher audited Zm with zero execution
  errors, parsed 207 files cold and reused all 207 warm. Findings,
  inspected files, diagnostics and exit status matched between runs.
- The shared-header fixture intercepts the binding's actual `parse` call.
  A cold CLI process parsed four distinct files once each, including a
  repaired header. A second process parsed zero. Editing the nested header
  made a third process parse just that header. The fixture also exercises
  overlapping selections, a cycle, an alias on Linux, and a damaged cache
  entry. [Cache fixtures](../../../tools/zverify/test/tree-sitter-test)
- Linux and native Windows each configured the `consumer` and `contributor`
  profiles for component `u` through their respective `zconfig` launchers.
  The contributor path provisioned the grammar. The consumer path completed
  without installing the verifier. On native Windows a pnpm installation
  parsed two files and a subsequent npm installation reused both.
- The packaged grammar loaded with install scripts disabled through pnpm
  and npm on both platforms. Linux also passed offline installs with both
  package managers and a grammar probe under Node.js 22.12.0, the runtime
  floor.
- On the pinned Zi change, the installed CLI ran in a checkout with no
  build products and a `PATH` containing only Node.js and Git. Cold and
  warm TAP were byte-identical. Both the verifier and the independent
  `zprove --norc` consumer returned 1 for the proven Zi findings.
- A static audit of the migration worktree against `9b895a58` completed
  without execution errors. It reported three proven findings on lines
  unchanged by the migration. One concerns the single capture in
  `zi/src/ZiTx.hh` and two concern function-template defaults in
  `zpkt/xdp/ZpktRing.hh`.
- A separate audit of the entire working checkout selected 2,671 files.
  The second process reused all 1,637 C++ syntax entries and made zero
  parser calls. The JSON reports matched after removing cache counters.
