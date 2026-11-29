# Testing Z

See [DEPENDENCIES.md](DEPENDENCIES.md) for build requirements and optional test
peers. Module `test/`, `itest/`, `interop/`, and `bench/` directories contain
unit tests, integration tests, interoperability tooling, and benchmarks.
Their READMEs describe individual entry points and coverage.

## Build and run

Install Node.js 22.12 or later and npm, then provision the locked
zprove release before configuring test suites. Add the cached command to
`PATH` for legacy Make recipes and direct invocations.

```sh
zprove_js=$(node scripts/setup-zprove.mjs)
export PATH="$(dirname "$zprove_js")/../../.bin:$PATH"
```

Use `--cache DIRECTORY` to choose a cache and `--offline` to reuse it without
fetching. CMake finds zprove in the default cache or at the path provided in
`ZPROVE_JS`. The Windows PowerShell setup provisions both tools for selected suites.
For a global installation with npm or pnpm, use the tarball command in the
[zprove installation instructions](https://github.com/kaldron-labs/zprove#install).

From the repository root, after installing dependencies:

```sh
./zconfig -c -d -G -P /opt/z
make
make test
make itest
```

This example enables debug assertions and SQLite, and disables GTK and
PostgreSQL. Omit `-G` or `-P` to exercise those components with their dependencies
installed. `./zconfig -h` lists all switches. Plain `make` builds production
targets using the module dependency graph and an eight-job GNU Make jobserver
by default. `make test` runs the enabled modules' unit suites in order and
stops at the first failure. `make itest` runs the unit suites first and
then runs the modules' enabled integration and interoperability suites.
Top-level, module, and suite test targets set `Z_LOGDIR` automatically for
their tests and child processes.
Optional interoperability and benchmark targets have their own prerequisites;
a passing default suite does not imply that every optional peer was exercised.

Run narrower suites or individual binaries from the configured build tree:

```sh
make -C zm/test test
make -C zhttp/itest test
./zt/test/ZtArrayTest
```

Use the source-tree libtool wrappers when debugging, never `.libs` binaries:

```sh
./libtool exec gdb --args ./zt/test/ZtArrayTest
./libtool exec valgrind --leak-check=full ./zt/test/ZtArrayTest
```

Shared Valgrind suppression files live in `.valgrind/`. Valgrind does not
automatically scan this directory; select files explicitly with
`--suppressions=PATH` (relative to the working directory), or put those options
in `~/.valgrindrc`, `$VALGRIND_OPTS`, or the current directory's `.valgrindrc`.
It does not search parent directories for `.valgrindrc`. These reviewed
exceptions remain opt-in.

For TLS Memcheck runs with the dependency/tool pair documented in
`.valgrind/openssl.valgrind.supp`, enable that reviewed suppression explicitly:

```sh
./libtool exec valgrind --error-exitcode=99 --leak-check=full \
  --errors-for-leak-kinds=definite,indirect \
  --suppressions=.valgrind/openssl.valgrind.supp ./ztls/test/ZtlsBufHookTest -q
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

For the Autotools baseline, `./zconfig -c -D -G -P /opt/z` selects Clang,
debug assertions, and ASan. Rebuild before testing. See
[GUIDELINES.md](GUIDELINES.md) for acceptance criteria. Compare performance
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
  See [Secret Service interoperability](ztls/interop/README.md).
- Database fixtures need the selected backing-store module. Consult
  [Zdb integration](zdb/itest/README.md), [SQLite](zdb_sqlite/README.md), and
  [PostgreSQL](zdb_pq/README.md) for store-specific setup.
- Go-backed REST/MCP matrices require the Go version and packages declared in
  their `go.mod` files; prefetch modules if the test environment is offline.
- GUI tests use Xvfb (`xvfb-run`). `zdash` is currently excluded from the top-level
  build traversal; its [test guide](zdash/test/README.md) describes separate use.
- [HTTP interoperability](zhttp/interop/README.md) covers external H2/H3 peers
  and the Docker QUIC Interop Runner. [Autobahn](zws/interop/autobahn/README.md)
  is opt-in and uses port 9001 outside the allocations below.

## Zpkt packet tests

After a top-level `make -j8`, run `make -C zpkt/test test` for the plugin loader,
packet pools, ownership, and the enabled backend tests.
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
`make -C zutcp/test test` runs isolated TCP state, sequence, options, recovery,
flow-control and ownership checks. Native fixtures cover AF_XDP and AF_PACKET
over veth, DPDK software ports, and optional Solarflare and Mellanox hardware.
The independent Linux TCP peer matrix covers both roles over IPv4 and IPv6.
[Native fixtures](../zutcp/itest/README.md) · [Independent peer matrix](../zutcp/interop/README.md)

The [quickstart](../zutcp/util/README.md) supplies the
shipped launcher, privilege requirements and kernel/native application setup.
Ztcp and Ztls application checks are optional consumers, not Zutcp dependencies.

Use a separate consistent optimized closure for [benchmarks](../zutcp/bench/README.md):
`zconfig -L` selects Clang release (`-O3 -DNDEBUG`), and `-p` adds profiling.
Do not compare ASan timings with release timings or change build modes without
cleaning and rebuilding the closure. Veth measurements establish no physical NIC
speedup; performance tuning is separate from functional TCP acceptance.

## Logs and cleanup

Make test targets use the build tree's `logs` directory in an out-of-source
build and a build-specific directory under `${TMPDIR:-/tmp}` in an in-source
build. The test targets export that directory as both `Z_LOGDIR` and `TMPDIR`.
CTest sets `Z_LOGDIR` to the build tree's `logs` directory and gives each
TAP test a separate working and temporary directory inside it. CTest removes
that directory on success and prints its path on failure.

The packaging workflow verifies this behavior on Linux and Windows with
`node packaging/tests/tap-residue.mjs PATH_TO_ZPROVE_JS`. The check includes
relative outputs from a child process and tests both success and failure.

Set `Z_LOGDIR` to select an explicit artifact directory. Make resolves a
relative override from the directory where its first `test` target runs and
shares that absolute path with recursive tests. For direct
invocations of test executables, residue helpers use the working directory
when `Z_LOGDIR` is unset. Tests using those helpers
remove owned artifacts on success, retain and print them on failure, and keep
at most eight completed failed directories per test name. Registered shared
memory is unlinked on either outcome. Caller-owned database paths and explicit
QIR result directories are retained. See [test residue helpers](zi/itest/README.md)
for C++, shell, Python, and Go integration.

## Test port allocations

Network tests use fixed, non-overlapping 100-port blocks so that module test
suites can run concurrently.  An integration-test (`itest`) directory has its
own block.  Ports not assigned below remain reserved for future tests in that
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
