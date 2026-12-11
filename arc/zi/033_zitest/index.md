# ZiTest and test log capture

The [implementation plan](plan.md) covers the sibling `zprove` change,
its local pnpm upgrade, and the [ZiTest migration](goal.md). Make and CTest
invoke `zprove -l` with the checkout's top-level `logs/` directory by
default. Both entry points pass all selected programs in a suite as separate
arguments to one `zprove` invocation. The runner schedules them, reads TAP
on stdout, and captures each program's stderr.

The [plan is finalized for implementation](plan.md#detailed-implementation-plan).
The [implementation-readiness review](implementation_readiness_report.md)
records the findings and their disposition. The slow-reader writer checks its
own full-ring count, and the matrix uses the writer's exit status for its TAP
verdict. The rollout clears the default log directory after migrating the
callers and before the first integrated run.

## Runner delivery

The tested revision is `3204df522ae4692232384a27b49a74a2ee3e8d14` on
`origin/main` in the sibling zprove checkout. Both Z dependency manifests
and all four lockfiles pin this commit. The lockfile changes update only
the runner URL and integrity.

- Local `pnpm test` passed 84 tests. Two Windows-only cases were skipped.
- Ubuntu CI passed `pnpm test`, including child-launch and state-lock tests.
  [Ubuntu job](https://github.com/kaldron-labs/zprove/actions/runs/48666206085/job/149579907064)
- Windows CI passed `pnpm test`, including child-launch and state-lock tests.
  [Windows job](https://github.com/kaldron-labs/zprove/actions/runs/48666206085/job/149579907461)
- Alpine and macOS CI passed. An earlier macOS run found a fixture path
  assertion that assumed the temporary directory alias matched its canonical
  path. The pinned revision compares canonical paths.
  [CI run](https://github.com/kaldron-labs/zprove/actions/runs/48666206085)
- `pnpm pack` and `pnpm i -g` installed the tested package. From outside the
  sibling checkout, the PATH command passed parallel two-emitter capture,
  repeat-run rotation, both option spellings, archive capture, and wildcard
  forwarding with no log option. The side-effect-free version probe passed
  for the installed and locked runners.
- Frozen pnpm installs and npm clean installs succeeded with both sets of
  locked dependencies. The verifier's pnpm 12 install used
  `--ignore-scripts --config.strict-dep-builds=false` for its two existing
  tree-sitter dependencies.
- CMake rejected an explicit older `ZPROVE_JS` with an actionable error
  and no probe directory. A native configure discovered the installed
  pnpm CLI and recorded its path in each suite manifest.

## Suite verification

- A native CTest fixture with two independent emitters and one serial
  emitter verified that both independent emitters can start together,
  the serial emitter runs separately, and each log contains only its
  own stderr. CTest skipped the all-skipped suite and passed the mixed
  pass/skip suite. A malformed plan and a nonzero exit after passing TAP
  each failed the suite.
- `make clean` removed the checkout's default logs in a disposable
  worktree with and without a configured Ninja build. An external
  `Z_LOGDIR` marker retained its contents in both cases.
- `pnpm --dir tools/zverify lint` passed. `pnpm --dir tools/zverify test`
  passed 126 tests, with one platform-specific skip. The release-wrapper
  probe and strict archive verdict tests passed. A separate batch run
  through the strict wrapper verified that it also writes per-program logs.
- Native CTest passed the Zm suite with a spaced external log directory.
  The invocation took 41 emitters, reported 335 TAP assertions, and
  produced a zero-byte `ZmCacheTest.log`. The generated QIR script entry
  point also passed under the installed runner.
- The HTTP and WebSocket benchmarks compiled and linked with the existing
  Clang debug build flags. All seven HTTP masks and the WebSocket TCP, TLS,
  and ping/pong runs passed. Benchmark measurements remained on stdout and
  fixture directories were empty after the runs.
- Valgrind was dropped from this phase at the user's direction.
- The native registration audit checked 69 CTest suite commands and their
  manifests. They select 426 unit, 114 integration, 33 interoperability,
  and 12 separately labeled AF_XDP programs in the configured build.
  Each manifest has unique emitter basenames and a rule for every serial
  program.
- The default checkout log directory was cleared before the integrated
  runs. CTest ran Zdf twice and moved the previous `ZdfTest.log` to
  `ZdfTest.log.1`. The backup matched the first run's inode and bytes.
  Direct invalid arguments produced tagged usage on stderr and exit 1.
  After correcting an early interrupt race, the focused Debug build passed
  75 SIGINT runs spanning trap installation, DB activation, and active
  dataframe work. Each emitted the tagged SIGINT diagnostic and a failing
  TAP verdict, then exited promptly.
- Native CTest passed zhttp integration and the enabled zv TOML interop
  suite. The real QuickFIX codec and dependency programs passed together
  twice, with 13 assertions per run. Their current and aged logs contained
  separate frame and TLS diagnostics. A removed peer frame reached the
  outer runner as a failed post-check assertion.
- The staged Zi shell, Node.js, and Go programs passed together. The
  migrated C++ logger and ring programs passed directly and through
  zprove. The ring writer's `--expect-full` check reached TAP even with
  stderr discarded. Native and kernel Zutcp application tests and the
  IPv4 mapped-loss fixture passed in private network namespaces. A peer
  that reported `not ok` and exited zero still failed the outer runner.
- `scripts/zverify --json --change HEAD` ran on the changed paths. It
  reported 92 findings on untouched lines and no findings on edited lines
  or new files. `git diff --check` passed.

## Upstream integration

The rebase onto `f68a67fdb26e5f57d04c2574cbd1e5357c6984ae` incorporated
Zdf's shared backend configuration and its move of the floating-point
fixture into the unit suite as `ZdfFloatTest`. The suite keeps the default
memory backend and supports the paired persistent-backend override.
The earlier registration counts above describe the configuration before
that consolidation. [Zdf test backends](../../zdf/000_test_backends/index.md)

All four store-backed executables passed in memory and against a fresh
and reused SQLite fixture. Each rejected either unpaired backend override
with failing TAP. The installed runner received all four executables in
one invocation and produced four separate nonempty logs. After the rebase,
`ZdfTest` passed another 45 SIGINT checks across the same three phases.

The first broad unit run exposed a telemetry fixture identity mismatch.
`ZtcAppTest` now validates replies against its generated publisher ID and
checks the telemetry tag before reading its payload. Three direct runs and
a captured run passed, including both borrowed-ring reattachment checks.

After the rebase, `make -C zm test` passed twice with the default directory
and once with a relative override containing spaces. Each invocation
received 41 emitter paths exactly once and passed 335 TAP assertions.
The default `ZmCacheTest.log` was empty and rotation preserved the original
file as `ZmCacheTest.log.1`. `make -C zhttp/itest test` passed one invocation
containing all seven HTTP integration programs.

Full `make test` passed all 31 configured unit suites, covering
427 programs and 4477 TAP assertions.

After the rebase, the native audit covered 68 CTest suite commands and
427 unit, 113 integration, 34 interoperability, and 12 separately labeled
AF_XDP programs. Native CTest passed `zm-unit`, `zhttp-integration`, and
`zv-interop`. Two native `zdf-unit` runs passed and the first
`ZdfTest.log` moved intact to `ZdfTest.log.1`. CTest resolved a relative
override with spaces against the checkout root and wrote the empty
`ZmCacheTest.log` in that directory.

The full `make itest` run stopped in `zfix-integration` after 38 passing
suites and three fully skipped privileged suites. Direct execution of
both FIX session tests in their original working directories reproduced
the failures with the runner absent. The unchanged setup assertions expect
failure callbacks from canceled connections, which commit `b95e16c3b`
suppresses. The TLS preauthentication cases also expect a terminal
`Down` state where the existing failed-handshake path reports `Failed`.

Native CTest continued with the 24 suites that Make had not reached and
that the focused native run had not already covered. Twenty passed,
including FIX interoperability with 201 assertions. PostgreSQL
integration skipped because `ZDB_CONNECT` was unset. Binance interop
skipped because `ZWS_BINANCE=1` was unset. The Aeron codec and fix2 cases
skipped within the passing FIX suite because the Java toolchain and
pinned `fixpecho` peer were absent. The earlier Make run skipped the Zpkt
integration and Zutcp integration and interop suites because their
privileged namespace and physical wire fixtures were unavailable.
CMake excluded the darkhttpd case at configure time.

The initial supplemental failures were the SQLite repeat-run fixture and
the canonical Protobuf build. The SQLite test now creates a fresh owned
directory for each default run. Two isolated captures verified cleanup
and rotation. An explicit database override preserved both SQLite files
and a caller marker. The Protobuf linker failure came from the installed
GCC 15 SDK and Clang 21 disagreeing on an Abseil symbol. A scratch build
recompiled the one affected translation unit with
`-fclang-abi-compat=17`. Direct execution and the native CTest batch
launcher passed all 27 Protobuf TAP assertions with that binary.

After the SQLite fix, two complete native `zdb_sl-integration` runs
passed. The second rotated the first run's `zdbslrepltest.log` intact.
Final source verification on the SQLite follow-up returned success.
