# Test residue helpers

C++ tests call `ZiTest::init("test-name")` to log to stderr and write TAP
on stdout. The runner captures diagnostics per program. Fixture owners
delete their temporary directories and unlink their generated ring names
after child processes finish and handles close. The `zitestlog` integration
test checks stdout, stderr and exit status independently.

Node.js, Python, shell, and Go tests still use the residue helpers in this
directory. Set `Z_LOGDIR` to choose their artifact root. Make and CTest
default to the checkout's `logs` directory. In a direct invocation with
`Z_LOGDIR` unset, the residue helpers use the current directory. Each
residue helper removes owned directories on success and retains up to
eight completed failed directories. The helpers unlink registered
shared-memory names on either outcome.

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

Run an individual language check by passing its generated program to zprove.
For the Node.js check, build its staging target first.

```sh
cmake --build --preset gcc-release --target zi-node-residue
zprove --norc -l "$PWD/logs" -- \
  build/gcc-release/ZTestPrograms/zi-integration-tests/zi-node-residue
```

The QIR runner `scripts/qir-run-local` publishes results below
`zhttp/interop/qir-results` by default, or at its caller's `--out` path.
Those are explicit results rather than test residue and are retained until
the caller removes them. Tests do not delete a caller-provided database path,
QIR output path, or runner-owned `/logs` mount.

## Raw IP

`zirawip` uses a separate kernel raw socket on an isolated Linux network
to exchange protocol 253 unicast and multicast datagrams. It checks IPv4
options, synthesized IPv6 headers, truncation handling, address metadata,
retained receive storage, and membership failure. The routine integration
suite skips the live exchange unless `ZI_RAW_IP_TEST` is set.

```sh
sudo unshare -n sh -c '
  set -eu
  ip link set lo up
  ip link add zraw0 type veth peer name zraw1
  ip addr add 192.0.2.1/24 dev zraw0
  ip -6 addr add fe80::1/64 dev zraw0 nodad
  ip link set zraw0 up
  ip link set zraw1 up
  ip route add 239.192.0.0/16 dev zraw0
  ip -6 route add ff00::/8 dev zraw0
  ZI_RAW_IP_TEST=exchange exec "$1"
' sh "$PWD/build/mq/bin/zirawip"
```

Run `ZI_RAW_IP_TEST=permission build/mq/bin/zirawip` as a user without
`CAP_NET_RAW` to check the setup failure independently.

## Heap tuning

Run `zprove -- ./bin/zheaptune` from the configured build to focus on heap tuning. The `zheapwork`
fixture is built alongside the TAP driver, which launches it as a child.
Set `Z_HEAPTUNE_CASE` to a case name (for example `cold`, `selective`, or
`cpuset`) to run that case alone. Unknown names fail the driver.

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
threshold. The driver owns the input/output CSV, structured snapshots
and `heapCSV()` data and removes its workspace after the fixture finishes.
The fixture inherits the driver's stderr.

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

Run `zprove -- ./bin/zhashtune` from the configured build to focus on hash tuning.
Set `Z_HASHTUNE_CASE` to a named case such as `grown`,
`below-default`, `same-id-overlap`, `linear-load`, or `utility` for a focused
run. Unknown case names fail.

The fixture syntax is
`zhashwork scenario count repeat report [headroom|-] [late-config]`.
The driver supplies child-only configuration paths and removes the working
directory after the child processes and checks finish. The fixture inherits
the driver's stderr.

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
