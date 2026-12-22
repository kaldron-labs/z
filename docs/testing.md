# Testing Z

See [dependencies.md](dependencies.md) for build requirements and optional test
peers. Both `zconfig.sh` and `zconfig.ps1` use the same selectors.

| Directory | Purpose | Selector | CMake variable |
| --- | --- | --- | --- |
| `test/` | Unit tests and Z-to-Z integration tests | `--test-modules` | `Z_TEST_MODULES` |
| `itest/` | Interoperability tests against independent implementations | `--itest-modules` | `Z_ITEST_MODULES` |
| `interop/` | External peer tooling used by `itest/` | `--interop-modules` | `Z_INTEROP_MODULES` |
| `bench/` | Benchmarks | `--benchmark-modules` | `Z_BENCHMARK_MODULES` |

Keep Z-to-Z tests in `test/` even when they use multiple processes or real
network traffic. Reserve `itest/` for interoperability. Declare required
peer tooling as a dependency of the interoperability test. CMake uses the
`unit` label suffix for all of `test/`, including Z-to-Z tests.

Run `pnpm --dir tools/zverify test` for the Node.js Vitest suites. See the
[Node.js guide](node.md#tests-and-lint) for installing dependencies and linting.

## Build and run

Test suites need Node.js 22.12 or later and zprove. Configuration reuses a
working installation of zprove. With local scope, configuration can install
it under `deps/pnpm` or `deps/npm`. System and user scope use the current
user's global package prefix. See the
[zprove installation instructions](https://github.com/kaldron-labs/zprove#install)
to install the command yourself.

For a build environment that pins the runner, provision Z's locked release:

```sh
export ZPROVE_JS=$(scripts/install-zprove)
```

Use `--cache DIRECTORY` to choose an archive staging directory and `--offline`
to reuse the pinned release without fetching. `ZPROVE_JS` selects an exact CLI
for CMake and CTest.

From the repository root, after installing dependencies:

```sh
./zconfig.sh --components foundation
make
make test
make itest
```

Select components such as SQLite or GTK explicitly when their dependencies
are available. `./zconfig.sh -h` lists all switches. Plain `make` builds production
targets using the module dependency graph and an eight-job GNU Make jobserver
by default. `make test` runs the enabled modules' unit suites in order and
stops at the first failing suite. Make and CTest each invoke zprove once per
suite with all selected test programs. zprove schedules them, reads TAP from
stdout, and captures stderr in a separate log for each program.
`make itest` runs the same unit and Z-to-Z tests first, followed by the
enabled interoperability suites.
Run `make test` or `make itest` in a module directory to select that module.
Run `make test` in a module's `test`, `itest`, or `interop` directory to
select that suite alone.
Optional interoperability and benchmark targets have their own prerequisites;
a passing default suite does not imply that every optional peer was exercised.

Build and run specific suites with native CMake and CTest.

```sh
cmake --preset gcc-release -DZ_TEST_MODULES=zm -DZ_ITEST_MODULES=zhttp
cmake --build --preset gcc-release --target zm-unit-tests zhttp-itest-tests
ctest --preset gcc-release -L '^(zm-unit|zhttp-itest)$' --output-on-failure
```

Run an individual test with zprove. Use the generated entry point shown by
`ctest -V` for tests with fixture-specific settings.

```sh
zprove -- build/gcc-release/bin/ZmCacheTest
zprove -l "$PWD/logs" -- build/gcc-release/bin/ZmCacheTest
```

Run test executables from the configured build tree when debugging.

```sh
gdb --args build/gcc-release/bin/ZtArrayTest
valgrind --leak-check=full build/gcc-release/bin/ZtArrayTest
```

Shared Valgrind suppression files live in `.valgrind/`. Valgrind does not
automatically scan this directory; select files explicitly with
`--suppressions=PATH` (relative to the working directory), or put those options
in `~/.valgrindrc`, `$VALGRIND_OPTS`, or the current directory's `.valgrindrc`.
It does not search parent directories for `.valgrindrc`. These reviewed
exceptions remain opt-in.

The Zu suppression applies to the intentional uninitialized read in
`ZuCmpTest` on glibc/libstdc++. Use it for that executable.

```sh
valgrind --vgdb=no --track-origins=yes --error-exitcode=99 --leak-check=full \
  --suppressions=.valgrind/zu.valgrind.supp build/clang-debug/bin/ZuCmpTest
```

Run the `ZuBoxTest`, `ZuDecimalTest`, and `ZuFPTest` precision assertions
natively on x86-64. Valgrind represents x87 extended-precision values in
binary64 and can change those results even with `--tool=none`. Suppression
files apply to Valgrind diagnostics. The numerical failures are emitted by
the tests themselves.
[Zu Memcheck findings](../arc/zu/019_memcheck_diagnosis/index.md)

For TLS Memcheck runs with the dependency/tool pair documented in
`.valgrind/openssl.valgrind.supp`, enable that reviewed suppression explicitly:

```sh
valgrind --error-exitcode=99 --leak-check=full \
  --errors-for-leak-kinds=definite,indirect \
  --suppressions=.valgrind/openssl.valgrind.supp build/gcc-release/bin/ZtlsBufHookTest -q
```

The rule suppresses `Memcheck:Cond` on the reviewed libcrypto tag-verification
stack; invalid accesses, allocation errors and leaks remain checked. Revalidate the
rule when OpenSSL or Valgrind changes. Keep accelerated crypto enabled.

Use the `clang-asan` CMake preset for AddressSanitizer and leak detection.
It keeps the instrumented build separate from GCC release builds.

```sh
cmake --preset clang-asan -DZ_COMPONENTS=http -DZ_TEST_MODULES=zhttp
cmake --build --preset clang-asan --parallel 1 --target zhttp-unit-tests
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 \
  ctest --preset clang-asan -L '^zhttp-unit$' --output-on-failure
```

See [guidelines.md](guidelines.md) for acceptance criteria. Compare performance
with matching release builds. Record compiler, CPU, affinity and heap tuning.

## Environment and fixtures

- Network tests need permission to bind loopback TCP/UDP sockets and the ports
  below available. Do not run two copies of a fixture on the same fixed ports.
  Some integration fixtures allocate ephemeral ports; consult their local README.
- TLS fixtures use the OpenSSL command-line tool and local test certificates.
  Keep fixture trust and keys separate from deployment credentials.
- Shared-memory tests need writable system temporary/shared-memory storage.
  `ZiRing` uses `/dev/shm` on Linux and named mappings on Windows.
- Linux D-Bus integration uses a private `dbus-daemon`; Vault interoperability
  additionally uses `gnome-keyring-daemon` with disposable HOME/XDG directories.
  See [Secret Service interoperability](../ztls/interop/README.md).
- Database fixtures need the selected backing-store module. Consult
  [Zdb integration](../zdb/itest/README.md), [SQLite](../zdb_sl/README.md), and
  [PostgreSQL](../zdb_pq/README.md) for store-specific setup.
- Go-backed REST/MCP matrices require the Go version and packages declared in
  their `go.mod` files; prefetch modules if the test environment is offline.
- GUI tests use Xvfb (`xvfb-run`). Select `dash` for the dashboard and its
  applicable suites. [Dashboard tests](../zdash/test/README.md)
- [HTTP interoperability](../zhttp/interop/README.md) covers external H2/H3 peers
  and the Docker QUIC Interop Runner. [Autobahn](../zws/interop/autobahn/README.md)
  is opt-in and uses port 9001 outside the allocations below.

## Zcomp codec tests

Select `--test-modules zcomp` for codec and buffer checks and
`--itest-modules zcomp` for loading the plugins from the build tree.
Both selections bring in the three plugins. Add `--interop-modules zcomp`
for bidirectional byte exchange with pinned upstream codecs. CMake
fetches those sources when the interoperability or benchmark role
is selected. The suite selectors work with either `zconfig` frontend.

```sh
cmake --build "$Z_BUILD_DIR" --target zcomp-unit-tests zcomp-itest-tests
ctest --test-dir "$Z_BUILD_DIR" -R '^zcomp-(unit|itest)$' --no-tests=error --output-on-failure
```

Build `zcomp-interop-tests` and run the `zcomp-interop` CTest suite when
interoperability is selected. Use `--benchmark-modules zcomp` in a Release
build for comparisons with the same upstream revisions.
[Zcomp plugin and format guide](../zcomp/README.md) ·
[Benchmark commands](../zcomp/bench/README.md)

## ZdfArrow IPC tests

The round trip with a stored table runs in the `zdf_db` unit suite.
The Arrow suite exercises IPC without a store.

Select `--test-modules zdf_arrow` for batches, conversions, dictionaries and
IPC framing. Select `--itest-modules zdf_arrow` for codec loading,
ownership and shared-memory tests. The codec test receives the build-tree
modules through `ZDF_ARROW_LZ4_MODULE` and `ZDF_ARROW_ZSTD_MODULE`. Select
`--interop-modules zdf_arrow` and set `ZDF_ARROW_PEER` to the absolute path of
the separately built Arrow peer to run the full IPC matrix.

```sh
cmake --build "$Z_BUILD_DIR" --target zdf_arrow-unit-tests zdf_arrow-itest-tests zdf_arrow-interop-tests
ctest --test-dir "$Z_BUILD_DIR" -L '^zdf_arrow-(unit|itest|interop)$' --no-tests=error --output-on-failure
```

[Peer setup and invocation](../zdf_arrow/interop/README.md)

## Zpkt packet tests

Build `zpkt-unit-tests` and run the `zpkt-unit` CTest label for the plugin
loader, packet pools, ownership, and the enabled backend tests.
[Zpkt unit tests](../zpkt/test/README.md)

- **AF_PACKET** integration tests use a private veth pair to exercise burst
  I/O, ingress ownership, and restart. [AF_PACKET fixtures](../zpkt/itest/README.md#af_packet)
- **AF_XDP** kernel tests need a private veth fixture and the interface indices
  it creates. The active plugin redirects all ingress on the selected interface.
  `ZPKT_RUN_FIXTURE=1` enables the separate-process loop test. Check TAP for
  skipped cases when fixture variables or privileges are missing. [AF_XDP fixtures](../zpkt/itest/README.md#af_xdp)
- **DPDK** integration tests run with root and iproute2 to create private dummy
  Linux interfaces. The `net_ring` and `net_pcap` software drivers exercise
  mbuf ownership, packet bytes, wakeups and restart without a physical NIC or
  hugepages. [DPDK fixture commands](../zpkt/itest/README.md#dpdk-software-drivers)
- **Solarflare** unit tests use a software loop and injected ef_vi results.
  The wire fixtures require a provisioned physical port and peer.
  [Zpkt wire fixture](../zpkt/itest/README.md#solarflare) · [Zutcp wire fixture](../zutcp/itest/README.md#solarflare-tcp-and-udp)
- **Mellanox** unit tests use a software loop and injected verbs results.
  The wire fixtures require a provisioned mlx5 RDMA port and peer.
  [Zpkt wire fixture](../zpkt/itest/README.md#mellanox-physical-wire) · [Zutcp wire fixture](../zutcp/itest/README.md#mellanox-tcp-and-udp)

The independently usable [packet helper](../zpkt/util/README.md) runs veth
request/reply with `sudo -n ./zpkt/util/zpktfixture.sh`. Its `wait`, `spin` and
`ll` modes cover indefinite waits, finite spin/wait and low-latency polling.
Use `--count 10000 --timer-ms 1` for timer progress during sustained traffic.
Logs and configuration remain in the printed artifact directory on either result.

Run these suites in configured release and Clang `-D` builds with
`ASAN_OPTIONS=detect_leaks=1:abort_on_error=1`; change build modes with a top-level
clean rebuild. Run Memcheck under a non-ASan build. Veth exercises copy mode.
For physical NIC comparisons, use matching Clang release builds and record the
interfaces, peers, affinity and actual copy mode.

## Zutcp TCP tests

Build its dependency closure before `zutcp/src`, then the affected `test`, `util`,
`itest`, `example`, `interop` and `bench` targets, using `-j8` in each directory.
The `zutcp-unit` CTest suite runs isolated TCP state, sequence, options, recovery,
flow-control and ownership checks. Native fixtures cover AF_XDP and AF_PACKET
over veth, DPDK software ports, and optional Solarflare and Mellanox hardware.
The independent Linux TCP peer matrix covers both roles over IPv4 and IPv6.
[Native fixtures](../zutcp/itest/README.md) · [Independent peer matrix](../zutcp/interop/README.md)

The [quickstart](../zutcp/util/README.md) supplies the
shipped launcher, privilege requirements and kernel/native application setup.
Ztcp and Ztls application checks are optional consumers, not Zutcp dependencies.

Use a separate consistent optimized closure for [benchmarks](../zutcp/bench/README.md):
Select a separate Clang release directory using `zconfig.sh --compiler clang`.
Compare timings from matching release builds. Veth measurements describe
the software fixture. Use physical NICs for hardware comparisons.

## OpenPGM multicast tests

Select `--test-modules mq_pgm` for a UDP multicast exchange between two
Z hubs. This uses the production module and needs no upstream checkout.
Select `--itest-modules mq_pgm` for the independent peer. The Linux
interoperability fixture uses native PGM and UDP-encapsulated multicast
with a standalone canonical OpenPGM peer. It checks interoperability,
repair, interruption and the fragmentation setting. The fixture helper
supports distinct namespace addresses, a shared-port UDP regression and
a Zutcp/AF_PACKET provider fixture.
[OpenPGM interoperability fixture](../zmq_pgm/itest/README.md)

## Logs and cleanup

Make and CTest default `Z_LOGDIR` to the checkout's top-level `logs/`
directory. Both resolve relative overrides against the source root before
launching tests. Set `Z_LOGDIR` to a writable directory outside the checkout
for read-only-source verification. `make clean` removes the default directory.
External log directories are caller-owned.

The suite runner passes `-l` to zprove, which writes stderr to
`<program>.log` and retains eight numbered backups. A direct zprove
invocation forwards diagnostics to stderr unless you pass `-l` or
`--logdir`. C++ tests use `ZiTest::init` to configure stderr logging.
Tests that allocate temporary fixtures or shared memory own their cleanup.
Caller-owned database paths and explicit QIR result directories are retained.
See the Zi integration guide for language-specific residue tests. [Zi integration tests](../zi/itest/README.md)

## Test port allocations

Network tests use fixed, non-overlapping 100-port blocks so that module test
suites can run concurrently. An interoperability test directory (`itest`) has its
own block. Ports not assigned below remain reserved for future tests in that
directory; tests which do not open a listening socket do not consume a port.

| Directory | Allocated ports |
| --- | --- |
| `zi/test` | 20000-20099 |
| `ztcp/test` | 20100-20199 |
| `ztls/test` | 20200-20299 |
| `zquic/test` | 20300-20399 |
| `zhttp/test` | 20400-20499 |
| `zhttp/itest` | 20500-20599 |
| `zrest/test` | 20600-20699 |
| `zrest/itest` | 20700-20799 |
| `zws/test` | 20800-20899 |
| `zhttp/itest` | 20900-20999 |
| `zmcp/itest` | 21000-21099 |
| `zmq_pgm/test` | 21100-21199 |
| `zmq_pgm/itest` | 21200-21299 |

Subsidiary allocations within those blocks are:

| Directory | Test | Ports |
| --- | --- | --- |
| `zi/test` | `ZiIPTest` | 20000 |
| `zi/test` | `ZiResolverTest` | 20010 |
| `zi/test` | `ZiEventLoopTest` | 20020 |
| `zi/test` | `ZiMxLoopTest` | 20030-20033 |
| `ztcp/test` | `ZtcpLoopTest` | 20100-20101 |
| `ztls/test` | `ZtlsBufHookTest` | 20200-20299 |
| `zquic/test` | `ZquicSockTest` | 20300-20301 |
| `zquic/test` | `ZquicRuntimeTest` | 20310 |
| `zquic/test` | interoperability fixtures | 20320-20329 |
| `zhttp/test` | `ZhttpH1HubTest` | 20400-20411 |
| `zhttp/test` | `ZhttpH3HubTest` | 20412-20416 |
| `zhttp/test` | `ZhttpH2HubTest` | 20417-20422 |
| `zhttp/test` | `ZhttpMessageH1TCPTest` | 20423 |
| `zhttp/test` | `ZhttpMessageH1TLSTest` | 20424 |
| `zhttp/test` | `ZhttpMessageH2Test` | 20425 |
| `zhttp/test` | `ZhttpMessageH3Test` | 20426 |
| `zhttp/test` | `ZhttpServerIdleTest` | 20427-20436 |
| `zhttp/test` | `ZhttpClientCancelTest` | 20437-20448 |
| `zhttp/test` | `ZhttpClientPoolTest` | 20449-20482 |
| `zhttp/itest` | `zhttpmatrix` | 20500 |
| `zhttp/itest` | `zhttpapptest` | 20510-20516 |
| `zhttp/itest` | `zhttpmultirequesttest` | 20520 |
| `zhttp/itest` | `zhttplifecycletest` | 20530-20532 |
| `zhttp/itest` | `zhttpclientfallbacktest` | 20540 |
| `zhttp/itest` | `zhttpserverstreamtest` | 20550-20569 |
| `zrest/itest` | `zrestmatrix` | 20700-20709 |
| `zws/test` | `ZwsH1HubTest` | 20800-20809 |
| `zws/test` | `ZwsH2HubTest` | 20810-20819 |
| `zws/test` | `ZwsH3HubTest` | 20820-20829 |
| `zws/bench` | `zwsbench` | 20830 |
| `zhttp/itest` | QIR smoke tests | 20900-20903 |
| `zhttp/itest` | HTTP/3 interoperability | 20910-20914 |
| `zhttp/itest` | darkhttpd compatibility | 20920-20921 |
| `zmcp/itest` | plain and legacy HTTP | 21000-21002 |
| `zmcp/itest` | secure H1/H2/H3 | 21010-21012 |
| `zmq_pgm/test` | `ZmqPGMTest` | 21100-21101 |
| `zmq_pgm/itest` | `zmqpgmitest` and `openpgmpeer` | 21200-21201 |
