# Initial OpenPGM implementation plan

The [implementation plan](plan.md) covers the common `zmq` API, its first
Linux backend `zmq_pgm`, and the upstream OpenPGM build.
The [implementation steps](plan.md#detailed-implementation) list the files,
build recipe, and acceptance tests.
The [design notes](notes.md) sketch the feed and topic registries, ingress
routing callbacks, and Tx batching.

## Linux implementation

The common Hub, publication batching and retained receive frames are in
[zmq](../../../zmq/README.md). The first backend and fixture are documented
in [zmq_pgm](../../../zmq_pgm/README.md) and its
[integration guide](../../../zmq_pgm/itest/README.md).

The parent pins release 5.3.128. The external build applies a
[staging patch](../../../zmq_pgm/ext/openpgm.patch) for short vector header
placement, checksum alignment and checksum offsets, and initialization of
wire option bytes and multicast request padding. Linux UDP unicast
demultiplexing otherwise made local repair intermittent when the fixture
shared an encapsulation port. The build selects OpenPGM's
`DISABLE_REUSEPORT` option so the last-bound peer receives those requests.

Verification includes the standalone common build without OpenPGM, an
incremental OpenPGM rebuild, factory startup and partial teardown, the Zi
and messaging CTest suites, live UDP multicast in both directions, and an
installed SDK consumer. The injected protocol drives queue stalls and
timeouts. The standalone OpenPGM peer drives controlled loss within and
beyond the repair window. An injected UDP `ENOBUFS` after the first
fragment exercises OpenPGM retry state.

The Linux tests passed on a veth pair in a private network namespace.
The multicast fixture passed twenty consecutive runs, including a burst
immediately before Hub shutdown. A consumer linked against the staged SDK
passed the same fixture with `LD_LIBRARY_PATH` unset. Valgrind reported no
errors or lost allocations in the fixture and peer. The existing Clang
Debug dependent build completed, and a network-disabled rebuild of the
OpenPGM target reused the staged artifacts. Native PGM and kernel-induced
would-block remain outside the executed checks.
