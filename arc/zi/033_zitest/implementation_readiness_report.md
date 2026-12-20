# ZiTest implementation-readiness review

Three independent reviewers read the detailed implementation section and all
14 baseline files. The implementation-readiness and codebase reviewers applied
the EGM implementation-readiness standard. The style reviewer checked whether
the instructions and acceptance criteria were clear. All three completed.
The C++ inventory matched the 111 tracked callers and shared headers.

**Disposition.** The plan was finalized after this review. The author chose
the rollout order, one batched runner invocation per suite, and a writer-side
assertion for ring backpressure. The findings below record what the panel
reviewed. Implementation and runtime verification follow the final plan.

## Blockers raised

1. **Rollout order — resolved by the author.** The reviewed draft enabled
   capture before converting the C++ tests. The old helper creates a directory
   named `ZdfTest.log` where the runner opens a regular file. The revised
   sequence upgrades the runner, migrates the callers, wires Make and CTest,
   clears the checkout's default `logs/`, then runs. It includes a second
   `ZdfTest` run to verify rotation. This finding raises no further rollout
   decision. External log directories remain caller-owned.
   Readiness-1-1, Codebase-1-1. [Updated sequence](plan.md#4-pass-the-log-directory-through-both-z-test-entry-points) · [Old helper](https://github.com/kaldron-labs/z/blob/3228d4d99aaeeaa69ff593ff82c1c18ab39a6ce1/zi/test/ZiTestResidue.cc)
2. **Several registered tests use one script basename — resolved in the plan.**
   Eight QuickFIX registrations use `run-peer-test.sh`. The Zi language
   checks also share a dispatcher. The author clarified that `zprove` should
   launch the actual test programs. The revised plan moves test selection
   into the Make or CTest invocation and exposes each case as a runnable TAP
   program. Verify two registrations across two runs to check both histories.
   Codebase-1-2. [QuickFIX registrations](../../../zfix/interop/CMakeLists.txt) · [Zi registrations](../../../zi/itest/CMakeLists.txt)

## Major findings

| Finding | Evidence and change needed | Reviewer IDs |
| --- | --- | --- |
| Preserve the ring backpressure assertion and parent TAP | The matrix searches a combined capture for a positive `ring full` count. Once stderr is inherited, give the parent the count through an explicit result channel and preserve the peer readiness descriptor. Verify zero and nonzero counts. The saga parents consume child exit status only. Specify where unused child TAP goes on Unix and Windows so it cannot enter the parent TAP stream. [Matrix assertion](../../../zi/itest/zringmatrix.cc) · [Producer](../../../zi/test/ZiRingTest.cc) · [Saga launcher](../../../zdb_sl/itest/zdbsagatest.cc) | Readiness-1-2, Codebase-1-3 |
| Preserve early errors and safe shutdown | `ZdfTest` can print a configuration error and hard-exit before its current logger setup. Initialize before fallible work, and drain normal-context diagnostics before hard exits. Its SIGINT handler and the saga post-fork, pre-exec paths need separate treatment since the logger can lock and start a worker. Verify early failure output, the nonzero status and timely exit on SIGINT. [Startup](../../../zdf_db/test/ZdfTest.cc) · [Hard exits](../../../zm/src/ZmPlatform.hh) · [Signal dispatch](../../../zm/src/ZmTrap.cc) | Readiness-1-5, Codebase-1-4 |
| Specify fixture and shared-memory ownership | Define the new test-directory API, private creation mode, copy/move rules, retry conditions and cleanup errors. Hard exits bypass scoped destructors. Distinguish generated ring names from borrowed telemetry and caller-supplied names. Test failure, collision, owner teardown and borrower detach. [File operations](../../../zi/src/ZiFile.cc) · [Directory test](../../../zi/test/ZiDirTest.cc) · [Telemetry client](../../../ztc/test/ZtcTestClient.hh) | Readiness-1-3, Codebase-1-6 |
| Preserve paths resolved relative to the system temporary directory | `ZiPIDFileTest` takes a leaf and expects the one-argument API to reconstruct the original path. Nesting it beneath a private directory loses that component. Provide the relative path including the owned directory where the production API prepends the temporary root. Check the corresponding agent fixture and retain the exact-path and removal assertions. [PID test](../../../zi/test/ZiPIDFileTest.cc) · [PID initializer](../../../zi/src/ZiPIDFile.cc) · [Agent test](../../../ztc/test/ZtcAgentTest.cc) | Readiness-1-4 |
| Define contention and cancellation during log rotation | The sibling's `src/state.js` guard exposes `tryLock()` and `close()`. Retry and timeout belong to its history writer. Specify the sidecar pathname and lifetime, waiting and error behavior, and cancellation before spawn. With one process holding the guard, interrupt a waiting invocation and verify that its emitter never starts. | Readiness-1-6, Codebase-1-5 |
| Test rotation with missing generations | Ten consecutive runs cover a full chain. Add cases with no current file but an existing `.1`, a numbered gap, and a directory at an occupied generation. Give the expected filenames and contents. On an invalid destination, identify the path and prove the emitter did not start. [Aging code](../../../zi/src/ZiFile.cc) | Readiness-1-7 |
| Make cleanup work without a selected build | The Make launcher can exit successfully from `clean` before it invokes the cleanup script. A prior external CTest run can still have created checkout-level logs. Specify the fixed-root cleanup path in this case and verify an external marker survives. [Make launcher](../../../scripts/cmake-make) | Codebase-1-7 |
| Preserve benchmark thresholds | The HTTP and WebSocket benchmarks explicitly choose error and warning levels respectively. Applying level zero mechanically can change timed workloads. Specify when to restore the benchmark-specific level and check both diagnostic volume and the result stream. [HTTP benchmark](../../../zhttp/bench/zhttpbench.cc) · [WebSocket benchmark](../../../zws/bench/zwsbench.cc) | Codebase-1-8 |
| Distinguish logger identity from event component | `ZdfTest` spells its component `zdftest` at individual event sites. The file sink prints the event's component. Fix the obsolete spelling where it identifies this test and verify one emitted event. [Event sites](../../../zdf_db/test/ZdfTest.cc) · [Formatter](../../../zi/src/ZiLog.cc) | Codebase-1-9 |
| State the cross-platform verification point | The sibling project requests child-process and state tests on Linux and Windows for launch and locking changes. Record both outcomes, including the revision. Specify whether Windows CI on the pushed commit gates pinning it in Z. | Style-1-1, Codebase-1-10 |
| Assert the helper's name and level directly | Check `ZiLog::program()` and `ZiLog::level()` just after initialization. The stderr format exposes neither property. Independently check a final tagged diagnostic on stderr, TAP on stdout and the expected exit code. [Logger accessors](../../../zi/src/ZiLog.hh) | Style-1-2 |
| Identify the file operations for each phase | The caller inventory is complete. Mark creates, modifications and deletions for the helper rename, fixture tests, packaging files, documentation and archive entry so the implementation boundary can be checked in each checkout. | Codebase-1-11 |

## Minor wording and test improvements

- **Style-1-3.** For help, version and dry run, specify that log directories,
  locks and log files must never be created or rotated. These commands can
  legitimately read package metadata and runner state.
- **Style-1-4.** Name the default destination as the runner's stderr. Check
  a known diagnostic with shell redirection as well as an interactive terminal.
- **Style-1-5.** For `make clean`, assert both that the checkout's default
  directory disappears and that an existing external marker retains its bytes.

## Disposition in the final plan

- **Ring assertion.** Only the slow-reader writer receives `--expect-full`.
  It checks `writer.full()` before closing the ring and propagates failure
  through its existing exit status. The parent removes the log grep.
  The plan specifies both the expected-full and zero-count checks.
  [C++ migration](plan.md#3-replace-the-c-helper-and-migrate-its-dependents-together)
- **Other C++ findings.** The migration specifies startup and signal paths,
  program and component spelling, fixture creation and teardown, borrowed
  ring names, PID paths, benchmark levels and direct helper assertions.
- **Runner findings.** The plan specifies guard acquisition and cancellation,
  sparse rotation cases, default stderr checks and verification of the
  pushed SHA on Linux and Windows.
- **Build and file-scope findings.** The plan covers cleanup with and without
  a selected build, the external marker check, suite registration changes and
  the implementation file inventory. Both build entry points pass the full
  selected program list to one runner per suite.
  [Detailed plan](plan.md#detailed-implementation-plan)

These are author and drafting resolutions. The independent panel reviewed
the earlier draft.
