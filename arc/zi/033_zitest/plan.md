# ZiTest and test log capture

**Author** hrogers-kaldron · **Status** Finalized for implementation · **Date** 2026-12-10

## Overview

Every unit test in `test/` and every integration test in `itest/` follows
the same execution contract, across all modules and test languages.

1. Make or CMake (through CTest) collects the selected test programs for a
   suite and passes them as separate arguments to one runner invocation,
   e.g. `zprove -l "$Z_LOGDIR" -- ZmAllocatorTest ZmCacheTest ZmCodecTest`.
   The build entry point resolves the directory to an absolute path, defaulting
   to `logs/` at the top level of the Z source checkout.
2. `zprove` schedules the programs using its own job limit and scheduling
   rules, launches each program, and evaluates its live TAP and exit status.
3. Each test program emits TAP on stdout and diagnostics on stderr. A C++
   test using the Zi helper configures logging with one call, such as
   `ZiTest::init("ZdfTest")`.
4. With `-l`, `zprove` redirects each program's stderr to its own
   `<program>.log` in the supplied directory and ages previous runs.
   A direct shell invocation without `-l` forwards diagnostics to the
   runner's stderr. [Phase goal](goal.md)

## The Problem

`ZdfTest` currently gives the helper the name `ZdfTest`, gives the logger
the name `zdftest`, sets the log level, and asks the helper to install a sink.
The two names can drift because the caller configures the same test twice.
[ZdfTest startup](../../../zdf_db/test/ZdfTest.cc)

A shell redirection on `zprove x y z` sends diagnostics from all three tests
to one destination. To keep a separate log for each program while running
the suite in one invocation, the redirection belongs at the point where
`zprove` launches each test.

`ZiTestResidue` also chooses paths under `Z_LOGDIR`, ages directories, and
decides what to delete when a test finishes. This couples a test's logging
setup to the build scripts' rules for keeping diagnostics. Some dependents also use
the helper for fixture files and named shared memory. Removing the helper's
cleanup requires accounting for those resources in the affected tests.
[Helper implementation](https://github.com/kaldron-labs/z/blob/3228d4d99aaeeaa69ff593ff82c1c18ab39a6ce1/zi/test/ZiTestResidue.cc) ·
[Previous cleanup behavior](https://github.com/kaldron-labs/z/blob/3228d4d99aaeeaa69ff593ff82c1c18ab39a6ce1/docs/testing.md#logs-and-cleanup)

## Goals

- Rename `ZiTestResidue.hh` and `ZiTestResidue.cc` to `ZiTest.hh` and
  `ZiTest.cc`. Migrate every dependent to the new API.
- Make `ZiTest::init(const char *program)` pass that name to `ZiLog::init`, set
  level zero, and install the stderr file sink. One call replaces the four
  setup calls in `ZdfTest`.
- The author's revised signature supersedes the span signature in `goal.md`.
  Keep the existing `ZiLog::init` overloads. Its program and facility arguments
  are NUL-terminated C strings. The Unix implementation passes the program
  identity to `openlog`, which can retain that pointer. Use a string literal
  or storage that remains valid while the platform logger uses it.
- Audit every test program using `ZiTestResidue`, including integration tests
  and child processes. Route diagnostic messages through `ZiLog` to stderr
  and emit TAP on stdout. Remove explicit opening, naming, rotation, and
  deletion of diagnostic log files from those programs. Verify both streams
  independently on direct runs and verify the same verdict under `zprove`.
- Remove residue clearance, temporary log directory management, and log aging
  from the C++ helper. The caller controls stderr redirection.
- By default, `zprove x y z` and `zprove *` forward test diagnostics to
  `zprove`'s stderr, even when the caller has set `Z_LOGDIR`.
- Make and CTest pass the actual test programs to `zprove`. Each program
  exposes its own TAP entry point. `zprove` launches it, reads its live TAP,
  and captures its stderr when the caller supplies `-l`.
- `zprove -l ../logs x y z` and `zprove --logdir ../logs x y z` write each
  program's stderr to its own file (`../logs/x.log`, `../logs/y.log`, and
  `../logs/z.log`). Each file must contain only its program's diagnostics,
  including when tests run in parallel. Preserve TAP output and test verdicts.
- Before opening a fresh `x.log`, age the existing log as `ZiLog` does.
  The previous run becomes `x.log.1`, older runs move through `x.log.8`,
  and the oldest expires. Age each program's log independently.
  [ZiLog retention count](../../../zi/src/ZiLog.hh) ·
  [File aging](../../../zi/src/ZiFile.cc)
- Implement and test the option in `../zprove`, package the tested revision,
  and upgrade this machine's global installation with
  `pnpm i -g <path-to-tested-tarball>`. From outside the sibling checkout,
  invoke the installed `zprove` by name and verify capture and rotation with
  two emitters.
- After the local upgrade passes verification, commit the tested changes in
  `../zprove` and push `main` to its configured upstream, `origin/main`.
  Verify that the remote branch contains the commit. Use that pushed commit
  SHA in Z's pinned dependency and regenerate its lockfiles so a fresh
  installation gets the tested runner. Verify the runner selected by CMake
  as well as the command on the shell's PATH.
  [Z's pinned runner](../../../packaging/dependencies/zprove/package.json)
- Pass `-l "$Z_LOGDIR"` and the full list of selected test programs for
  each unit or integration suite through both Make and native CTest.
  Resolve the directory before changing to a binary or fixture
  working directory. With the default, `make -C zm test` must pass the
  absolute path of the checkout's `logs/` directory and produce
  `logs/ZmCacheTest.log`. Repeat with an explicit directory containing spaces
  and verify that the output follows the override.
  [Make launcher](../../../scripts/cmake-make) ·
  [CTest registration](../../../cmake/ZTests.cmake)
- Exercise native CMake directly. Build configured suite targets such as
  `zm-unit-tests` and `zhttp-integration-tests` with `cmake --build`, then
  run `ctest --test-dir <build> -L '^(zm-unit|zhttp-integration)$'`.
  Check per-program logs in the same checkout-level directory for both roles
  and exercise an enabled interop suite through its CTest label.
  [Native test commands](../../../docs/testing.md#build-and-run)
- Update `make clean` to remove the checkout's default `logs/` directory.
  Preserve caller-owned directories selected through an external `Z_LOGDIR`.

## Non-Goals

- A compatibility API under the old `ZiTestResidue` name.
- Changes to production logging policy or the TAP format.
- Cleanup of caller-owned data, such as an explicitly supplied database path.

## Detailed Implementation Plan

Paths below are relative to the Z checkout unless prefixed with `../zprove/`.
Complete the runner change first. An older runner rejects the new switch before
it starts any tests. The C++ migration can then use the same tests and runner to
compare TAP and stderr before and after the change.

### 1. Capture stderr at child launch in zprove

- In `../zprove/src/cli.js`, register string option `logdir` with short name
  `l` in the existing option table. Resolve a supplied directory against
  the invocation's working directory. Read it only from parsed options.
  In `../zprove/src/help.js` and `../zprove/docs/zprove.md`, describe the
  default, both spellings, per-program filenames, and eight numbered backups.
  Record the feature in `../zprove/CHANGELOG.md`.
- In `../zprove/src/run.js`, pass the selected emitter name to the launch
  path. In `../zprove/src/process.js`, derive the log filename from that
  name's basename plus `.log`. For an interpreted script, use the script's
  name. A saved TAP file takes the existing replay path and opens no log.
  Help, version, and dry runs must create no log directories, logs or locks.
- For an executable with capture enabled, create the destination directory
  recursively. Before launch, move the previous current file to generation 1,
  shifting occupied generations through 8 and expiring the oldest. Match
  `ZiFile::age` at gaps by shifting only the contiguous occupied prefix.
  Reject a directory where a log file belongs. Report open or rotation errors
  with the destination path and a failing verdict. Never start the emitter with
  an unintended stderr destination. [Aging implementation](../../../zi/src/ZiFile.cc)
- Test sparse histories by checking file contents. With only `.1 = A` before
  launch, expect `.2 = A`, no `.1`, and the new current log. With current
  `B`, `.1 = A` and `.3 = C`, expect `.1 = B`, `.2 = A`, and `.3 = C`.
  Check the entries that will move before mutating them. A directory in that
  chain must give a path-specific error and leave the emitter unstarted.
- Open the fresh file once and pass its descriptor as the child's stderr in
  the existing spawn path. Close the parent's copy immediately after spawn,
  including synchronous error paths. The child writes bytes directly, including
  output from subprocesses inheriting fd 2. Keep stdout connected to the TAP
  parser and archive spool. With capture disabled retain the existing
  `display.diagnostic` path and live terminal display.
- Reject `--merge` with `--logdir`
  during argument parsing because both claim fd 2. Reject simultaneous targets
  with the same output basename in one selection before opening logs. Compare
  names using the host filesystem's case rules. Different runner invocations
  sharing a directory must not rotate a log while another invocation is opening
  it. Reuse the OS-backed guard exported by `../zprove/src/state.js` around
  rotation and opening for the same destination. Use a persistent
  `<program>.log.lock` sidecar. Acquire with `openStateGuard` and `tryLock`
  in the async launch path, following the history writer's 25 ms retry and
  three-second limit. Honor the run's abort signal while waiting and check
  it again before opening or spawning. Report a timeout as a failed launch.
  Close the guard in a finally path after the descriptor is opened and passed
  to spawn. Leave the sidecar in place so contenders lock the same object.
  Independent destinations can proceed in parallel. Exercise two processes
  with distinguishable payloads and check both the current and aged logs.
- Extend `../zprove/test/cli.test.js`, `../zprove/test/run.test.js`, and
  `../zprove/test/fixtures/emitter.js`. Run two named emitters under `-j 2`
  with distinct diagnostics and TAP verdicts. Test each alias, an override
  containing spaces, ten successive runs with numbered messages, zero-byte
  stderr, a failing emitter, launch failure, replay, archive, and the option
  conflicts. Hold the guard from another process, interrupt a waiting run
  and assert the waiting child never starts. Without the option, set
  `Z_LOGDIR`, redirect the runner's stderr to a file and verify the marker
  appears there and the configured directory stays empty. Verify the TAP
  and exit status in both modes.
- In `../zprove/test/install.test.js`, replace the Unix installation check
  that runs `cat` as an emitter with one that uses Node as the interpreter
  for `emit.cjs`. Move creation of that fixture into the setup shared by
  Unix and Windows. Keep the existing direct
  saved-TAP test for the runner's file-reading feature.

### 2. Upgrade the runner, push it, and pin it in Z

- In the sibling checkout run `pnpm test` locally, including child-process
  and state-locking tests. Pack the tested tree with `pnpm pack` to a
  temporary directory outside the checkout. Install that exact tarball with
  `pnpm i -g <absolute-tarball-path>`. From another directory use the command
  on PATH to run the two-emitter and repeat-run checks. A version string
  alone cannot distinguish builds with different option support.
- Commit the tested changes in `../zprove`, push to `origin/main`, and confirm
  the commit is reachable on the remote. Record its full SHA. This sequence
  uses a local package and the pushed revision and requires no registry release.
  Check the existing Linux and Windows CI results for that SHA, including
  child-process and state tests, before pinning it in Z. Record the two
  outcomes separately. If either fails, fix it, repeat the local upgrade,
  and pin the verified follow-up commit.
- In both `packaging/dependencies/zprove/` and `tools/zverify/`, update
  `package.json` to that SHA and regenerate `pnpm-lock.yaml` and
  `package-lock.json` with their existing package managers. The latter
  package supplies the runner for the strict release-wrapper tests.
  Confirm frozen installs and inspect the diffs for unrelated upgrades.
- Update discovery in `scripts/install-zprove` and selection in
  `cmake/ZTests.cmake` to verify the required option for a discovered runner
  or an explicit `ZPROVE_JS`. Use a side-effect-free invocation such as
  `--norc -l DIR --version`. Make `packaging/release-zprove` pass this
  version probe through without starting its archive verdict check. Extend
  `packaging/tests/release-zprove-test` for the probe and capture plus archive.
  An older explicit runner must produce an actionable configuration error.

### 3. Replace the C++ helper and migrate its dependents together

- Rename `zi/test/ZiTestResidue.hh` and `zi/test/ZiTestResidue.cc` to
  `zi/test/ZiTest.hh` and `zi/test/ZiTest.cc`. Point the existing
  `ZiTest` CMake target in `cmake/ZTests.cmake` at the renamed source.
  Its logging API is **`ZiTest::init(const char *program)`**. Call the
  existing `ZiLog::init(program)`, set level 0, and install the file sink
  with the existing stderr sentinel `"&2"`. Preserve the existing C-string
  program and facility interfaces of `ZiLog`. Use stable program identity
  strings for syslog. [Existing logger](../../../zi/src/ZiLog.cc)
- Remove old per-process registries, directory scans, log-path selection,
  rotation, TAP finalization callback, exit handler and signal registrations
  for residue clearance. Keep logger setup separate from starting a logging
  thread. Preserve explicit start/stop around fork-sensitive paths and
  drain pending diagnostics on ordinary fatal paths before `Zm::exit`.
  In post-fork, pre-exec failure branches keep only async-signal-safe
  operations. In both database saga drivers, inherit stderr and direct
  unused child TAP to the null device before exec or at Windows process
  creation. The parent consumes the child exit status.
- In `zdf/test/ZdfTest.cc`, initialize logging before fallible configuration.
  Use `ZdfTest` for the program identity, event components and usage text.
  On SIGINT use the existing wakeup and emit any diagnostic in normal
  execution context. Verify delivery of a startup failure and a non-debug
  event bearing `[ZdfTest]`, and verify timely termination on SIGINT.
- Apply the migration to **each** file in the inventory below. Replace helper
  includes and startup sequences, and audit all diagnostic writers, including
  conditional debug paths. Put test messages through `ZiLog` and leave TAP
  assertions, plans, directives and protocol-required output on stdout. Keep
  benchmark result streams and non-TAP child protocols consumed by their parent.
  For a parent that currently redirects both child streams to a file, inherit
  stderr and capture only the child's stdout when the parent needs its payload.
  Check `zi/itest/zheaptune.cc`, `zi/itest/zhashtune.cc`,
  `zi/itest/zringmatrix.cc`, and both database saga drivers in particular.
- **Slow-reader backpressure.** In `zi/test/ZiRingTest.cc`, add a writer
  option `--expect-full`, off by default. In `App::writer()`, immediately
  before closing the writer, call the existing `fail()` path if this option
  is set and `writer.full() == 0`. The writer thread records the error.
  After joining it, the owning thread reports `ZuCheck(ok)` and the failed
  TAP scope gives the child a nonzero exit status.
- In `zi/itest/zringmatrix.cc`, pass `--expect-full` only to the writer in
  **slow reader backpressure**. Remove the grep, its combined `case.log`,
  and the verbosity override used to expose that message. Preserve the
  existing readiness descriptor, timeout, peer cleanup, foreground exit
  check and reader wait. Give the readiness file its own path, inherit
  peer stderr, and keep unused child TAP out of the matrix's stdout.
  The matrix emits one verdict for the case. Verify the slow-reader run
  passes. For the failure check, run a ready reader and a writer with one
  message in an otherwise empty ring large enough for it: the writer must
  fail with `--expect-full` and pass with the option omitted. The test
  verdict must remain the same when diagnostic output is redirected away.
- Where callers need fixture data, make the test that creates it own its
  lifetime. Add a small shared scoped test-directory type in
  `zi/test/ZiTestDir.hh` for repeated cases. Atomically create a private
  directory under `ZiFile::tmpDir()` with a unique per-process suffix,
  retry an existing name, and remove only that owned tree after children
  and file handles close. Replace `path/file/dir/tmpFile/tmpDir` with
  paths beneath this owner or the caller's existing fixture workspace.
  Preserve the distinction between reserving a pathname and creating a
  directory. For instance, a negative test may need the path to be absent.
  Reuse `ZiGlob` for assertions about generated files and scope any
  deletions to the fixture. Never adopt explicit database or QIR output paths.
- Make `ZiTestDir` noncopyable and nonmovable. Give it `init(tag)`, a
  read-only `path()` accessor and idempotent `close()` returning an I/O
  result. Retain ownership only after successful creation with
  `ZiFile::mkdir(candidate, 0700, &error)`. Retry a name collision only.
  Check cleanup within the test scope and use the destructor as a fallback.
  Replace fixture-local hard exits in `ZiDirTest` and `ZiFileAgeTest`
  with failure returns to the owner. Exercise failed setup and teardown
  in a child and verify cleanup from the parent. For `ZiPIDFileTest`'s
  one-argument initializer, pass the owned directory leaf plus the PID
  filename relative to the system temp root. Pass the owned directory's
  leaf to `ZtcAgentTest`'s analogous registry configuration.
- Replace `uniqueName/addShm` with a name owned by the existing ring or
  telemetry fixture. Use the test name, PID and per-instance counter when a
  unique name is required. Pass the same name to all peers, join them and
  release mappings before unlinking owned names on success and failure.
  Preserve the existing platform-specific handling of named shared memory.
  A matrix that allocates a name owns its unlink. Peers given that name
  close their own handles. In `ZtcTestClient.hh`, treat names supplied by
  the publisher, caller or environment as borrowed. Let the test that set
  up a private publisher own its cleanup. Test a generated name on failure
  and verify a borrowed name remains attachable after client teardown.
- Keep artifacts that are the *subject* of an assertion. `ZiLogTest` must
  still exercise its file and CSV sinks and rotation. QUIC tests must still
  parse their qlog files. Give those files fixture-owned paths. Route the
  tests' own diagnostics through stderr. Retain existing benchmark and
  interoperability output contracts.
  In `zhttpbench` and `zwsbench`, restore their existing error and warning
  thresholds respectively after helper initialization and before timing.
- Replace the C++ residue-lifecycle executable `zi/itest/zitestresidue.cc`
  with `zi/itest/zitestlog.cc`, registered in `zi/itest/CMakeLists.txt`.
  Assert `ZiLog::program()` and `ZiLog::level()` in the child immediately
  after initialization. The parent checks a final tagged diagnostic on
  stderr, TAP on stdout and the expected exit code for passing and failing
  cases. Keep the language-specific
  residue tests registered. Shared memory and file-lifetime regressions
  belong in the ring and fixture consumers that own them after migration.
- Update `zi/test/README.md`, `zi/itest/README.md`, `zfb/itest/README.md`,
  `zpb/itest/README.md`, `zfix/itest/README.md`, `zquic/GUIDELINES.md`
  and `zws/bench/EGM.md` to describe the new owners. Remove the obsolete
  standalone residue-source entry in `zfix/itest/.gitignore`.

**C++ caller inventory.** Each filename is relative to its directory in the
left column. These are the tracked callers and shared test headers that
reference the old API, apart from the helper and its lifecycle test named
above. Use the migration rules in this step for their respective operations.

| Directory | Sources and headers |
| --- | --- |
| `zdb/itest/` | `zdbreptest.cc`, `zdbreptest2.cc`, `zdbsagareptest.cc`, `zdbsmoketest.cc` |
| `zdb/test/` | `ZdbSagaRepeatTest.cc`, `ZdbSagaTest.cc`, `ZdbTelTest.cc` |
| `zdb_pq/itest/` | `zdbpqtest.cc`, `zdbsagatest.cc` |
| `zdb_sl/itest/` | `zdbsagatest.cc`, `zdbslrepltest.cc`, `zdbsltest.cc` |
| `zdf/itest/` | `zdffptest.cc` |
| `zdf/test/` | `ZdfSeriesTest.cc`, `ZdfStoreTest.cc`, `ZdfTest.cc` |
| `zfb/itest/` | `zflatctest.cc` |
| `zfb/test/` | `ZfbFlatcTest.cc` |
| `zfix/interop/` | `quickfixloadtest.cc` |
| `zfix/itest/` | `recovery_io_test.cc` |
| `zgrpc/itest/` | `zgrpcclienttest.cc`, `zgrpcdeadlinetest.cc`, `zgrpcflowtest.cc`, `zgrpcservertest.cc`, `zgrpcwiretest.cc` |
| `zhttp/bench/` | `zhttpbench.cc` |
| `zhttp/itest/` | `zhttp3interoptest.cc`, `zhttpapptest.cc`, `zhttpclientfallbacktest.cc`, `zhttpclientstreamtest.cc`, `zhttpdarkhttpdcompattest.cc`, `zhttpdtest.cc`, `zhttpfallbacktest.cc`, `zhttplifecycletest.cc`, `zhttpmatrix.cc`, `zhttpmultirequesttest.cc`, `zhttpqirsmoketest.cc`, `zhttpqirtest.cc`, `zhttpserverstreamtest.cc` |
| `zhttp/test/` | `ZhttpClientCancelTest.cc`, `ZhttpH1HubTest.cc`, `ZhttpH2HubTest.cc`, `ZhttpH3HubTest.cc`, `ZhttpMessageHubTest.cc`, `ZhttpParserTest.cc`, `ZhttpQPackDynamicTest.cc`, `ZhttpServerIdleTest.cc`, `ZhttpTransportContractTest.cc` |
| `zi/itest/` | `zhashtune.cc`, `zheaptune.cc`, `zringmatrix.cc` |
| `zi/test/` | `ZiCSVTest.cc`, `ZiDaemonTest.cc`, `ZiDirTest.cc`, `ZiFileAgeTest.cc`, `ZiFileTest.cc`, `ZiGlobTest.cc`, `ZiLogTest.cc`, `ZiMxLoopTest.cc`, `ZiPIDFileTest.cc`, `ZiRingTest.cc`, `ZiRingTest2.cc`, `ZiRxTest.cc` |
| `zjrpc/itest/` | `jrpcwstest.cc` |
| `zmcp/itest/` | `zmcphttptest.cc`, `zmcpwstest.cc` |
| `zpb/itest/` | `zpbgotest.cc`, `zprotoctest.cc` |
| `zpkt/test/` | `ZpktDpdkInstanceTest.cc` |
| `zquic/test/` | `ZquicAPITest.cc`, `ZquicHandshakeTest.cc`, `ZquicInteropTest.hh`, `ZquicLogTest.cc`, `ZquicRuntimeTest.cc`, `ZquicStreamTest.cc` |
| `zrest/itest/` | `zrestendpoint.cc`, `zrestmatrix.cc` |
| `ztc/itest/` | `ztcagenttest.cc` |
| `ztc/test/` | `ZtcAgentTest.cc`, `ZtcAlertTest.cc`, `ZtcAppTest.cc`, `ZtcHubRxTest.cc`, `ZtcTestClient.hh` |
| `ztcp/test/` | `ZtcpInitTest.cc`, `ZtcpLoopTest.cc` |
| `ztls/interop/` | `ztlsvaultinterop.cc` |
| `ztls/itest/` | `ztlsvaultdbustest.cc` |
| `ztls/test/` | `ZtlsAgeTest.cc`, `ZtlsAsyncTest.cc`, `ZtlsBufferTest.cc`, `ZtlsPKTest.cc`, `ZtlsVaultTest.cc` |
| `zum/itest/` | `zumoidchttptest.cc`, `zumrestarttest.cc`, `zumvaulttest.cc` |
| `zum/test/` | `ZumOIDCHTTPTest.cc` |
| `zutcp/interop/` | `zutcpkerneltest.cc` |
| `zutcp/itest/` | `zutcpafptest.cc`, `zutcpapptest.cc`, `zutcpiptest.cc`, `zutcpmxtest.cc`, `zutcppairtest.cc`, `zutcpstacktest.cc` |
| `zutcp/test/` | `ZutcpAPITest.cc`, `ZutcpRuntimeTest.cc` |
| `zv/test/` | `ZvCfTest.cc`, `ZvTOMLTest.cc`, `ZvXMLTest.cc`, `ZvYAMLTest.cc` |
| `zws/bench/` | `zwsbench.cc` |
| `zws/test/` | `ZwsH1HubTest.cc` |

### 4. Pass the log directory through both Z test entry points

- In `scripts/cmake-make`, resolve an unset or empty `Z_LOGDIR` to
  `$source_root/logs`. Resolve a relative override against the source root,
  export the absolute value, and have `run_suite` invoke the shared batch
  command with the suite manifest. Remove the fallback that runs
  programs through individual CTest invocations when a suite has fixtures.
- In `cmake/ZTests.cmake`, change the generated CTest environment default
  to `PROJECT_SOURCE_DIR/logs`. Resolve relative overrides against the
  same source root at **test execution time**. Generate the suite manifest
  for native CTest as well as Make. Collect the selected emitters during
  registration and register one runnable CTest command per module and suite
  role, retaining its existing selection label. The suite command reads the
  manifest once and invokes the configured Node and `zprove` with `-l`, the
  resolved directory, `--`, and one argument per test program. Preserve
  suite failure status. An explicitly selected single program naturally gives
  `zprove` one argument.
- Generate the manifest after all subdirectories for a module and role have
  registered their programs. Move program properties off individual CTest
  registration objects before removing those objects. Expose the digest
  checks, schema compilation checks and source-boundary check
  in `zfb/itest`, `zfix/test` and `zws/test` as named TAP programs,
  preserving each digest, expected compiler error and source-boundary
  assertion. Fixture staging alone is a build prerequisite.
- Generate one CMake batch command for both front ends. It resolves the
  runtime directory, passes `-l "$Z_LOGDIR"` and the rules before `--`, and
  passes each emitter path as a separate argument, including paths with spaces.
  It inherits output and returns failure if the runner fails. Make supplies
  this command with the same manifest as the CTest suite. Keep ordinary
  compiled emitters directly executable. For script tests, stage each
  owning entry point with its interpreter and imports available on the
  current platform. Set suite-wide environment variables once at launch and
  give each fixture its own working paths and required peer arguments.
- Stage required fixture files before the suite starts. Carry program-specific
  working directories, environments, interpreters and timeouts into the
  corresponding runnable test entry points. Omit disabled tests from the
  selection. Carry serial constraints into `zprove` scheduling rules and let
  independent programs share its job pool. Keep per-program pass, fail and
  skip decisions in the runner, including the strict release checks that
  currently inspect CTest results. Update documented CTest examples that
  select individual registration names to select suite labels, and show the
  direct `zprove` command for an individual program.
- Express `RUN_SERIAL` programs as sequential entries outside any parallel
  group in the existing zprove rules. Keep CTest suites containing exclusive
  resources from overlapping other suites that could claim them. Exercise
  mixed pass and skip, all skipped, a malformed plan, and a nonzero exit
  after passing TAP. Apply suite-wide skip only for the all-skipped outcome.
  The strict release wrapper continues to inspect each emitter's TAP archive.
- In `zfix/interop/CMakeLists.txt`, make each QuickFIX registration name
  identify a runnable TAP test. The same `zprove` invocation receives
  `zfix-quickfix-codec-test`, `zfix-quickfix-dependency-test` and the other
  selected QuickFIX tests as separate arguments. Move the existing
  codec and dependency test logic into their respective named entry points.
  Apply the same rule to the process, fault, security, duplicate, lifecycle
  and probe cases. Remove the `run-peer-test.sh` dispatcher and its
  `Z_FIX_FIXTURE` switch from the test path. Renaming copies of that dispatcher
  would still leave it in charge of selecting and running the test.
- A test may start the peers it exercises. Keep fixture setup, frame checks,
  and JSON assertions in the owning test. In `zfix/interop/codec-test.sh` and
  `zfix/interop/dependency-test`, remove the nested `zprove --exec cat`
  replay. Send each test's TAP to the outer runner as it runs, including
  failures from setup and post-checks. Keep peer diagnostics on stderr.
  In `zi/itest/CMakeLists.txt`, likewise register individual TAP programs for
  the shell, Node and Go residue checks and retire `run-residue-test.sh` as
  their dispatcher. Preserve interpreter, tool, and fixture dependencies.
- Remove the remaining uses of `zprove --exec cat` in Z. The current
  checkout has one in `zutcp/itest/zutcpappfixture.sh` for the client and
  server and eleven in `zutcp/itest/zutcpmxlossfixture.sh` for native and
  mapped runs. Have the outer runner evaluate the live test. Preserve each
  peer's exit status, readiness signal, TAP assertions, and any subsequent
  fixture checks. When two peers contribute verdicts, report them under a
  single valid parent TAP plan. Verify that a failing peer assertion reaches
  the outer runner even if the peer exits zero. A second runner reading a
  captured transcript would lose the connection to the original process.
- Verify the actual emitter arguments in verbose CTest output. Run the codec
  and dependency tests together twice. Each must report its own TAP and produce its
  own current and aged log named after the program. Force a failing fixture
  check and verify that its verdict reaches the outer `zprove`.
- In `scripts/clean-build`, after validating the selected build, remove the
  fixed `logs` entry beneath the Z source root as well as previously supported
  build outputs. Never derive a recursive cleanup target from `Z_LOGDIR`.
  When no build is selected or discoverable, have `scripts/cmake-make`
  invoke the same fixed-root log cleanup before returning from `clean`.
  In both cases verify that the default directory disappears and that an
  external override's preexisting marker retains its contents.
  In `packaging/verify-source-archive`, which makes the source checkout
  read-only, supply a writable log directory inside the verification workspace.
  Update `docs/build.md` and `docs/testing.md` for checkout-root logs, native
  CTest, overrides, cleaning, and read-only-source verification.
- After the runner upgrade, caller migration, and Make and CTest changes are in
  place, clear the checkout's default `logs/` once. Use the fixed source-root
  path and leave explicit external `Z_LOGDIR` destinations alone. This removes
  any old `<program>.log/` directories before the first integrated run.
- With the existing configuration, build the migrated programs and run
  `ZdfTest` twice through CTest. Verify `logs/ZdfTest.log` and
  `logs/ZdfTest.log.1` are regular files containing their respective runs.
  Run `make -C zm test` twice,
  verify `logs/ZmCacheTest.log` and its first backup, then run a native
  `ctest --test-dir <build> -L '^zm-unit$'` with an override containing
  spaces. Inspect CTest's verbose output and the resulting files. Exercise
  a staged script, the release wrapper, and a labeled integration suite.
  Check cleanup in a disposable checkout with an external sentinel directory.

### 5. Verify the complete migration

- Check the complete unit and integration registration list, including
  tests that never used `ZiTestResidue`. Trace each runnable test through
  the shared suite manifest to the actual program passed to `zprove -l`.
  For a unit suite and a multi-program integration suite, use both Make and
  native CTest. Inspect the runner arguments and verify a single invocation
  receives all selected programs exactly once. With two independent emitters
  and the runner configured for two jobs, verify that both can start before
  either completes. Check that required serial cases still run in isolation.
  In each run, check the live TAP
  verdict, the test process's exit status, and its log in the same
  checkout-level `logs/` directory. An empty stderr stream produces an
  empty current log.
- Search active scripts and tests in both checkouts for `--exec cat`,
  its short-option spelling, and split argument arrays. Acceptance requires
  zero such invocations, including in the sibling package's installation tests.
- Run `git grep -n ZiTestResidue` across active code, build registrations and
  current guidance. Historical archive records may retain the name. Check
  former callers for explicit diagnostic sinks, child stderr redirection and
  signal hooks even when the old identifier has disappeared.
- Batch C++ edits and reuse the current build configuration. At the final
  milestone rebuild affected dependents, including selected benchmark and
  interop targets. Run `make test`, then `make itest`, then native labeled
  CTest as described above. Compare direct and harness runs of `ZdfTest`,
  `ZiLogTest`, the new helper test and a multiprocess ring case. Exercise
  a controlled failure, a repeat run and parallel different emitters. Check
  stable TAP verdicts, per-program stderr bytes, file generations and cleanup
  of owned non-log fixtures. Record skipped suites and their prerequisites.
- Run the focused Valgrind check on helper/fixture lifetime, the Z Node lint
  and test commands, and `scripts/zverify` on the changed paths. Review the
  final diffs against the module rules. Record the installed runner, pushed
  SHA, commands, verdicts and any unavailable platform checks in this phase's
  `index.md`. [Build and test constraints](../../../skills/build-and-test/SKILL.md)

### File operations and handoff

Paths in the five steps and the C++ caller inventory denote modifications
unless listed here as creates, renames or deletions.

- **Runner checkout.** Modify `src/cli.js`, `src/help.js`, `src/run.js`,
  `src/process.js`, `docs/zprove.md`, `CHANGELOG.md`, `test/cli.test.js`,
  `test/run.test.js`, `test/install.test.js` and `test/fixtures/emitter.js`.
  Reuse the guard exported by `src/state.js`. The local tarball is a build
  artifact. Commit only the source, documentation and test changes.
- **Z test support.** Rename the two helper files to `zi/test/ZiTest.{hh,cc}`
  and replace `zi/itest/zitestresidue.cc` with `zi/itest/zitestlog.cc`.
  Create `zi/test/ZiTestDir.hh` for fixture-owned temporary data.
  Modify every source and header in the caller inventory in step 3.
- **Suite execution.** Create `cmake/RunZprove.cmake` for the shared batch
  command. Modify `cmake/ZTests.cmake`, the Make launcher, and the module
  registrations below to carry their existing test settings into suite
  execution. The inventory lists source files, not generated CTest files.
  Generate program lists, rules and staged entry points in the build tree.

| Registration file beneath each module | Modules |
| --- | --- |
| `itest/CMakeLists.txt` | `zdash`, `zdb`, `zdb_pq`, `zdb_sl`, `zdf`, `zfb`, `zfix`, `zgrpc`, `zgtk`, `zhttp`, `zi`, `zjrpc`, `zmcp`, `zrest`, `ztc`, `ztls`, `zum`, `zutcp` |
| `test/CMakeLists.txt` | `zdash`, `zdf`, `zfix`, `zhttp`, `zi`, `ztc`, `ztls`, `zum`, `zws` |
| `interop/CMakeLists.txt` | `zfix`, `zgrpc`, `zhttp`, `zmcp`, `zrest`, `zum`, `zutcp`, `zv`, `zws` |
| `interop/sbe/CMakeLists.txt` | `zfix` |

- **Named fixture programs.** Retire `zfix/interop/run-peer-test.sh` and
  `zi/itest/run-residue-test.sh` once their named programs pass independently.
  In `zfix/interop/`, use the existing `codec-test.sh`, `dependency-test`,
  `duplicate-test`, `security-test`, `lifecycle-test`, `probe-test`,
  `matrix` and `fixture-config` as the sources for the named programs.
  Share the matrix code between the process and fault entry points, with
  each selecting its own profile. Preserve standalone uses and imports.
  For Zi, use the existing `zi-test-residue-test.sh`, `zi-node-residue-check`
  and Go residue tests as the basis for the three TAP entry points.
- **Other test entry points.** Modify the two Zutcp fixtures identified in
  step 4. Adapt the build-generated invocations of `zfix/test/compile-schema.cmake`,
  `zfb/itest/check-digests.cmake` and `zws/test/check-boundary.cmake` to emit
  a TAP verdict for each existing named check and send tool output to stderr.
- **Delivery and documentation.** Update the two dependency manifests and
  four locks in step 2, discovery, release checks, cleanup, and the current
  guides identified in steps 2–4. Record implementation results in this
  phase's `index.md`. Keep historic phase records as written.
