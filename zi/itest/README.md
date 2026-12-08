# Test residue helpers

C++ tests use `ZiTestResidue` from `zi/test`. Node.js, Python, shell, and Go tests use
the helpers in this directory. Set `Z_LOGDIR` to choose the artifact root.
CTest and Make use the build tree's `logs` directory by default. When run
directly with `Z_LOGDIR` unset, the helpers use the current directory.
Each test creates an owned directory,
removes it on success, and prints and retains it on failure. At most eight
completed failed directories per test name are retained. Shared-memory names
registered with a helper are unlinked on either outcome.

C++ tests can call `ZiTestResidue::setLogSink()` after `init(testName)` to
set up `ZiLog`'s file sink. The sink writes to `<test-name>.log/output.log`
when `Z_LOGDIR` is set and uses stderr during direct runs with `Z_LOGDIR`
unset. The residue callback drains and closes the sink before removing
the directory on a pass. Tests can use `logPath()` to register the same
directory for a subprocess whose diagnostics need a separate capture.

Node.js drivers import `Residue` from [residue/node-residue](residue/node-residue).
Use `residue.path(name)` or `residue.dir(name)` for owned artifacts, and call
`finish(passed)` after all child processes have stopped. Use `tmpDir(tag)` or
`tmpFile(tag)` only for paths that must be in the system temporary directory.
Call `shm(name)` before starting an owner that creates a named ring.

The standalone [residue check](zi-node-residue-check) emits TAP for CTest.
The same cases run with Vitest. On Linux they use `flock`; on Windows
install the locked native binding with
`pnpm --dir zi/itest/residue install --frozen-lockfile --ignore-scripts`.

Python drivers add `zi/itest` to `PYTHONPATH`, then use
`with Residue("test-name") as residue:` from `zi_test_residue`. Create files
under `residue.directory` or use `residue.path("name")`. Call
`residue.success()` only after all checks pass and all children stop. Use
`residue.tmp_dir("tag")` only when the tested API requires `/tmp`. Use
`residue.tmp_file("tag")` when a test must deliberately place a file at a
system-temp path; it is retained as `*.failed` after failure.

Shell drivers source `zi-test-residue.sh`, call `zi_residue_init test-name`,
write beneath `$ZI_RESIDUE_DIR`, and install an EXIT trap that saves `$?`,
stops children, and calls `zi_residue_finish "$status"`.
Call `zi_residue_shm "$name"` before starting any process that creates a
named ring.

Go tests import the local `zof/zi/itest/residue` module, use
`residue.New(t, "test-name")` before registering child-process cleanup, and
write beneath `r.Directory` or `r.Path("name")`. The helper's `t.Cleanup`
observes `t.Failed()` after later cleanup callbacks have run. Consumer Go
modules use a local `replace` directive to point at this directory.

Select `zi` integration to build and run the residue, heap, and hash tests.
On Linux the suite also runs the shared-memory ring matrix and the shell and
Node.js residue checks. Go 1.22 or later enables the Go residue checks on Linux.

```sh
cmake --preset gcc-release -DZ_INTEGRATION_MODULES=zi
cmake --build --preset gcc-release --target zi-integration-tests
ctest --preset gcc-release -L '^zi-integration$' --no-tests=error --output-on-failure
```

The QIR runner `scripts/qir-run-local` publishes results below
`zhttp/interop/qir-results` by default, or at its caller's `--out` path.
Those are explicit results rather than test residue and are retained until
the caller removes them. Tests do not delete a caller-provided database path,
QIR output path, or runner-owned `/logs` mount.

## Heap tuning

Run the `zheaptune` CTest case to focus on heap tuning. The `zheapwork`
fixture is built alongside the TAP driver, which launches it as a child.
Set `Z_HEAPTUNE_CASE` to a case name (for example `cold`, `selective`, or
`cpuset`) to run that case alone. Unknown names fail the driver.
Use separate `Z_LOGDIR` roots when running multiple copies concurrently;
residue paths use the test name.

Each case runs the fixture in fresh processes: call `ZiHeapTune::load()` first
in `main`, run deterministic bursts, overwrite `Z_HEAPTUNE` with
`ZiHeapTune::save()`, and replay the resulting configuration. Explicit
headroom uses `save(headroom)`; open/write failures fail the fixture. The late
case uses `ZiHeapTune::init` for its separate input configuration. The driver
checks initial and drained telemetry, allocation counts, fallback peaks,
independent partition/class capacities, sizing arithmetic, unused arenas,
and file replacement. Size-boundary cases verify the full payload.

The fixture syntax is
`zheapwork scenario count repeat report [headroom|-] [late-config]`.
Scenarios are `fixed`, `multi`, `unusedpair`, `variable`, `shift1`,
`partitions`, `sequential`, `keys`, `late`, `shared`, `unused`, and
`boundaries`. Omitting headroom or using `-` calls `ZiHeapTune::save()` with
its default headroom.
Set `Z_HEAPTUNE` to an owned configuration file when invoking the fixture
manually: it overwrites that file. The driver supplies a child-only path
and leaves the caller's environment and configuration file alone.

The default child timeout is 30 seconds. `Z_HEAPTUNE_TIMEOUT` overrides it
(1 through 3600 seconds); it bounds execution without imposing a performance
threshold. On failure, the owned `ZiTestResidue` directory retains each
generation's input/output CSV, structured snapshots, `heapCSV()` output,
and child TAP log. Successful runs remove the directory.

Use Valgrind only when investigating observed memory corruption or crashes.
To instrument both the parent and children, for example:

```sh
Z_HEAPTUNE_TIMEOUT=120 \
Z_HEAPTUNE_CHILD='valgrind --leak-check=full --error-exitcode=99' \
  valgrind --leak-check=full --error-exitcode=99 build/gcc-release/bin/zheaptune
```

## Hash tuning

The `zhashtune` TAP driver launches `zhashwork` in fresh processes, starting
with an empty or seeded `Z_HASHTUNE` configuration. The fixture loads through
`ZiHashTune::load()` first in `main` and saves through `ZiHashTune::save()`
while its workload tables remain registered. Only `bits` changes: a resized
run exports its final bits; a run without resizing uses the retained peak
and headroom, allowing shrinkage below the default.

Run the `zhashtune` CTest case to focus on hash tuning.
Set `Z_HASHTUNE_CASE` to a named case such as `grown`,
`below-default`, `same-id-overlap`, `linear-load`, or `utility` for a focused
run. Unknown case names fail.

The fixture syntax is
`zhashwork scenario count repeat report [headroom|-] [late-config]`.
The driver supplies child-only configuration paths. It retains every input
and output generation, structured snapshot, diagnostic hash CSV, and child
TAP log on failure through `ZiTestResidue`, and removes owned residue on
success. Use separate `Z_LOGDIR` roots for concurrent driver runs.

`Z_HASHTUNE_TIMEOUT` sets the child timeout (default 30 seconds, valid range
1–3600). `Z_HASHTUNE_CHILD` supplies an optional instrumentation command
prefix. The launcher kills and reaps timed-out children using the established
heap harness process-group/job conventions. Use Valgrind only if needed to
investigate observed corruption or crashes. Pass the executable from the
configured build tree's `bin/` directory directly to Valgrind.

Build the [multiplexer examples](../example/README.md) with `zi-examples`.
The example guide gives commands for running the TCP and UDP pairs on loopback.

## Independent Tx bindings on one TCP connection

`zmultibinding` alternates differently sized A/B fixed Tx pools and oversized
ordinary backing on one connection, with nonzero payload headroom, short socket
writes and ordered byte checks. Its echo allocates output from its registered
Tx policy; Rx storage cannot be sent. Each peer owns four small Rx slots and
keeps its allocator bindings through stop, until final multiplexer destruction.
Run it through `make test` or directly. Native cases use separate Rx/Tx threads;
epoll also covers shared threads.

The included listener-binding fixture opens three ephemeral listeners sharing
two Rx policies. It checks allocator inheritance and original receive-buffer
provenance, then proves accepted connections receive after their listeners close.
It also rejects unregistered or incompatible Rx selection and exercises a failed
listen on an occupied address without disturbing the original listener.
A separate rejected-accept fixture returns a null connection, observes socket
retirement and peer closure, then receives on a new connection through the same
listener with the selected Rx policy.

Consistent `ZiMultiplex_BENCH` builds additionally check fixed sends from both
registered regions on the shared Tx owner ring, ordinary oversized sends, short
completions and matching DATA/NOTIF identities. Ordinary Release runs do not
contain those hooks.
