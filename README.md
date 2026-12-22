# Z — Zero Overhead Framework

[![Build and unit tests](https://github.com/kaldron-labs/z/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/kaldron-labs/z/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue)](LICENSE)
[![zmq_pgm: LGPL-2.1-or-later](https://img.shields.io/badge/zmq__pgm-LGPL--2.1--or--later-blue)](zmq_pgm/README.md)
[![C++23](https://img.shields.io/badge/C%2B%2B-23-00599C?logo=cplusplus)](docs/cpp.md)
[![Platforms: Linux and Windows](https://img.shields.io/badge/Platforms-Linux%20%7C%20Windows-4c1)](docs/build.md)

Z is a vertically integrated C++ framework for latency-sensitive applications
and services: from vocabulary types, intrusive containers and NUMA-aware memory
management to sharded I/O, modern network protocols, replicated databases,
identity services and telemetry. Its layers share the same object model,
reflection metadata, buffers, scheduling and resource tuning, so applications
can carry data between a NIC, application logic and data storage through
multiple protocol layers without transiting external libraries or frameworks.

## Agentic accelerated development with Z

**Z has a comprehensive verification layer to enable trust in coding agents.**

The [verification guide](docs/verification.md) shows how to run `zverify`,
interpret its findings, and choose tests for a change. The
[development skills](skills/README.md) guide agents through planning,
implementation, and review.

## [STL? Boost? Folly? BDE? Rust?](docs/z_stl_boost_folly_bde_rust.md)

See [Z vs STL vs Boost vs Folly vs BDE/NTF vs Rust](docs/z_stl_boost_folly_bde_rust.md)

## [Install Z](#installation)

## Platforms and developer resources

Z targets current GCC and Clang in GNU C++23 mode on Linux and Windows
(MinGW-w64), with x64 and ARM as target architectures. It combines templates
and headers with versioned shared libraries/DLLs. Development is active;
individual module documentation describes supported protocol profiles and
limitations.

[Build dependencies](docs/dependencies.md) · [Testing and environment setup](docs/testing.md) ·
[Repository guidance map](AGENTS.md)

Find equivalents for familiar APIs and compare their tradeoffs in
[Z vs STL vs Boost vs Folly vs BDE/NTF vs Rust](docs/z_stl_boost_folly_bde_rust.md).

Agentic software engineering is a game changer: Z reinvents multiple wheels, intentionally, for efficient vertical integration. Built with Codex, Elephant/Goldfish Model and Devlayer.

Development guidance is split by task; start with the map and read the relevant
documents:

- [Development skills](skills/README.md) for planning, implementation, and review.
- [Engineering principles](docs/guidelines.md): performance priorities and target systems.
- [Build and development](docs/build.md): module layout, commands, verification and PR conventions.
- [C++ rules](docs/cpp.md): language idioms, constraints and portability.
- [Code style](docs/style.md): header layout, indentation, class shape and naming.
- [Framework facilities](docs/framework.md): Z types, storage, concurrency and other APIs.
- [Format adapter conventions](docs/adapter_patterns.md) for field mappings, presence, and load/save lifetimes.
- [I/O ownership](docs/io.md): Rx/Tx sharding, handoffs, lifetime and teardown.
- [Verification](skills/audit/SKILL.md): audit scope, repair procedure and review criteria.

Individual modules may also provide a `GUIDELINES.md` with library-specific rules.

## Design goals

- **Latency and predictable resource use.** Minimize copies, allocations and
  contention; expose heap sizing, hash sizing, queue capacity, CPU affinity and
  NUMA placement to the application. Allocation is explicit and tunable, not
  forbidden.
- **Sharding and message passing.** Bind mutable state to a thread and post work
  to its owner. Ring buffers and continuations connect stages; applications
  control thread creation and placement.
- **Intrusive ownership and containers.** Reference counts and container hooks
  live with the objects they describe, avoiding separate shared-pointer control
  blocks and allowing nodes to participate in multiple indices.
- **Compile-time specialization.** CRTP, traits, SFINAE, ADL and named template
  policies select behavior; reflection drives dispatch and serialization.
- **Symbol bloat mitigation.** Z's `...Derive` macros give template-heavy
  types short, concrete type IDs that carry through to linker symbols and
  debugger output. [Type mechanics](docs/framework.md#type-mechanics)
- **Direct access to data.** Borrow spans, decode mutable input in place, and
  serialize into destination buffers when lifetimes permit. Pooled I/O buffers
  pass by reference through asynchronous operations.
- **One coherent C++ stack.** Minimal STL use with deliberate interoperability;
  no production dependency on Boost, Folly or BDE. C interfaces and platform
  facilities remain accessible. Short component prefixes ([`Zu`](https://github.com/kaldron-labs/z/blob/main/zu/src/ZuIOResult.hh), [`Zm`](https://github.com/kaldron-labs/z/blob/main/zu/src/ZuDateTime.hh), [`Zi`](https://github.com/kaldron-labs/z/blob/main/zi/src/ZiProgram.hh),
  etc.) work consistently with both C++ and the preprocessor.

## Non-goals

- **Conformance policing.** Z explicitly advocates Postel's Law, disdaining
  conformance policing. Z is intentionally not fit for negative conformance testing.

## Core highlights

### Containers, ownership and memory

[`ZmHash`](https://github.com/kaldron-labs/z/blob/main/zm/src/ZmHash.hh) is a policy-based, separately chained hash table
with configurable node ownership, optional locking and lock striping. Its
heap and bucket configuration can be tuned centrally through [`ZmHashMgr`](https://github.com/kaldron-labs/z/blob/main/zm/src/ZmHashMgr.hh),
and its statistics feed telemetry. [`ZmList`](https://github.com/kaldron-labs/z/blob/main/zm/src/ZmList.hh) and [`ZmRBTree`](https://github.com/kaldron-labs/z/blob/main/zm/src/ZmRBTree.hh) provide the same
framework approach to linked lists and ordered indices (red/black trees).

[`ZmRef`](https://github.com/kaldron-labs/z/blob/main/zm/src/ZmRef.hh) supplies intrusive reference counting; [`ZmFn`](https://github.com/kaldron-labs/z/blob/main/zm/src/ZmFn_.hh) stores a function and
small context directly, allocating only for larger captures. [`ZmHeap`](https://github.com/kaldron-labs/z/blob/main/zm/src/ZmHeap.hh) and
[`ZmVHeap`](https://github.com/kaldron-labs/z/blob/main/zm/src/ZmVHeap.hh) provide named fixed- and variable-size allocation pools with partition
and NUMA-aware tuning. [`ZiHeapTune`](https://github.com/kaldron-labs/z/blob/main/zi/src/ZiHeapTune.hh) connects runtime allocation measurements
to configuration. See [heap sizing](zm/README.md) for the precise capacity model.

### Rings, scheduling and I/O

[`ZmRing`](https://github.com/kaldron-labs/z/blob/main/zm/src/ZmRing.hh) carries fixed- or variable-size messages with
single or multiple writers and readers. Multiple-reader mode is **broadcast**:
every reader receives every message. Shard writes across rings for unicast
work distribution. [`ZmRingFn`](https://github.com/kaldron-labs/z/blob/main/zm/src/ZmRingFn.hh) carries captured functions through the ring;
[`ZmScheduler`](https://github.com/kaldron-labs/z/blob/main/zm/src/ZmScheduler.hh) adds controlled worker threads, timers and destination-specific
execution. `run()` queues work; `invoke()` can execute immediately when already
on the destination thread.

[`ZiRing`](https://github.com/kaldron-labs/z/blob/main/zi/src/ZiRing.hh) extends this design across processes using shared
memory, with broadcast readers. [`ZiMultiplex`](https://github.com/kaldron-labs/z/blob/main/zi/src/ZiMultiplex.hh) integrates
socket I/O with scheduling using Linux epoll or Windows I/O completion ports.
Explicit Rx and Tx ownership, pooled [`ZiIOBuf`](https://github.com/kaldron-labs/z/blob/main/zi/src/ZiIOBuf.hh) buffers and configurable thread
placement carry through the transport and application layers. [Zi](https://github.com/kaldron-labs/z/blob/main/zi/src/ZiProgram.hh) also supplies
file I/O, asynchronous DNS resolution, logging integration and allocation tuning.

`ZiMultiplex` also accepts the user-mode TCP/IP and UDP provider described under
[user-mode networking](#user-mode-networking-from-ethernet-to-tcp-and-quic).

### Compile-time strings, matching and reflection

[`ZuString`](https://github.com/kaldron-labs/z/blob/main/zu/src/ZuString.hh) is a structural compile-time string usable
directly as a template argument: `template <`[`ZuString`](https://github.com/kaldron-labs/z/blob/main/zu/src/ZuString.hh)` Name> struct Field;`
permits `Field<"price">`. It is distinct from the runtime owning [`ZtString`](https://github.com/kaldron-labs/z/blob/main/zt/src/ZtString.hh)
and borrowed [`ZuSpan`](https://github.com/kaldron-labs/z/blob/main/zu/src/ZuSpan.hh)/[`ZuCSpan`](https://github.com/kaldron-labs/z/blob/main/zu/src/ZuSpan.hh) types. Compile-time strings are not unique to Z
([Boost.Hana](https://www.boost.org/doc/libs/latest/libs/hana/doc/html/index.html) has one), but Z uses them throughout field metadata and dispatch.

[`ZuMatcher`](https://github.com/kaldron-labs/z/blob/main/zu/src/ZuMatcher.hh#L447) constructs an Aho–Corasick finite-state
machine at compile time for a declared set of strings. It supports prefix,
exact and search matching, useful for field names, protocol tokens and headers.
This is a specialized multi-string matcher, rather than a regular-expression
engine. Its compile-time construction and integration with Z metadata are
notable features; large instantiations also have a compile-time cost.

[`ZuStruct`](https://github.com/kaldron-labs/z/blob/main/zu/src/ZuStruct.hh#L460) and [`ZfStruct`](https://github.com/kaldron-labs/z/blob/main/zf/src/ZfStruct.hh#L3438) describe existing C++ objects, including members,
accessors, defaults, bounds, keys and format-specific field views (facets).
[`ZfSchema` and `ZfFactory`](docs/framework.md#native-schemas-and-writable-tuples)
expose native records and runtime tuples through the same `ZfVSchema` interface.
The same metadata supports JSON, URI, CLI, CSV, FIX, ASN.1 and D-Bus adapters,
plus native FlatBuffers and protobuf codecs. Borrowed views, typed dispatch and
direct buffer construction avoid unnecessary intermediate object trees.
`zflatc` and `zprotoc` supply schema tooling; normal codec use does not require
the canonical FlatBuffers or protobuf C++ runtimes.

### Network services, state and operations

Z supplies TCP, TLS and QUIC transports, HTTP/1.1, HTTP/2 and HTTP/3 clients
and servers, WebSockets, typed REST endpoints, JSON-RPC and MCP. The HTTP layer
owns connection pools, request streams, framing and protocol selection; higher
layers reuse its lifetimes and Rx/Tx scheduling. See each module's documentation
for protocol support rather than assuming every extension is implemented.

[`Zdb`](https://github.com/kaldron-labs/z/blob/main/zdb/src/Zdb.hh) combines typed tables and indices, asynchronous backing stores, row
caches, sharding, replication, leader election/failover and recoverable sagas.
Its replication is asynchronous and its election is RAFT-like; it is not a claim
of synchronous Raft consensus. SQLite and PostgreSQL backing stores are supplied.
[ZdfDB](zdf_db/README.md) is a low-latency, real-time embedded time-series database
built on Zdb. Each column holds a one-dimensional sequence of values. A
table aligns named columns by row. Applications can
read selected columns for analysis or replay history and follow live updates on the same subscription.

[`Zum`](https://github.com/kaldron-labs/z/blob/main/zum/src/zumd_saga.hh) adds an embeddable authentication library and an OAuth 2.0/OIDC identity
server with persistent authorization state. [`Ztc`](https://github.com/kaldron-labs/z/blob/main/zm/src/ZtcTypes.hh) publishes runtime telemetry
through shared-memory rings, collects it with an agent and serves it through
a hub. Heap, hash, thread and I/O statistics make the framework's resource model
observable. Terminal editing and GTK integration support operational tools.

## User-mode networking from Ethernet to TCP and QUIC

On Linux, Z integrates raw Ethernet I/O, user-mode transports, and application
protocols through the same I/O runtime. **Zpkt** supports AF_PACKET, AF_XDP,
DPDK, direct AMD Solarflare `ef_vi`, and direct NVIDIA Mellanox `mlx5` verbs
as loadable backends. Applications select an adapter through
`Zpkt::Env` and keep the same `ZiMultiplex` interfaces. [Zpkt backend guide](zpkt/README.md)

**Zutcp** runs TCP/IP and UDP over Zpkt. **Zquic** can run over Zutcp's UDP
provider on the same packet path, bringing user-mode QUIC streams and recovery
to applications such as Zhttp's HTTP/3 stack. Zquic also supports kernel UDP
through `ZiMultiplex`. [Zutcp integration](zutcp/README.md) · [Zquic transport](zquic/README.md)

The integrated path shares Rx and Tx scheduling, typed packet allocators,
batched queue service, and explicit buffer ownership across layers. On
supported datapaths, registered packet backing can pass between the NIC and
the transport without a packet-data copy. Copy modes and checksum offloads
depend on the selected adapter, driver, and device. [Packet I/O contract](zpkt/INTERFACE.md)

## Installation

Run the installer from the directory where you want the source checkout. Both
installers clone into `./z` by default. CMake uses `build/` inside the chosen
checkout. For example, `--directory ./z-dev` puts the build under
`./z-dev/build/`.

Run the installer again with the same destination to pull updates from the
checkout's configured upstream and rerun configuration. The pull requires a
fast-forward. If the branches diverge or local changes block the update, the
installer reports the Git error and stops.

### Install Z on Linux

```sh
curl -fsSL https://raw.githubusercontent.com/kaldron-labs/z/main/zinstall.sh | sh
```

The installer reuses compatible tools and libraries from the checkout, your
user environment, and the system. The default dependency scope is `local`,
which installs missing dependencies under `z/deps`. Setup prompts for the
scope in an interactive session. Download the script to set the checkout
directory, clone depth, compiler, or dependency scope.
[Download zinstall.sh](https://raw.githubusercontent.com/kaldron-labs/z/main/zinstall.sh)

```sh
sh ./zinstall.sh --directory ./z-dev --depth 10 --scope user
```

With the default checkout and Clang configuration, build and install from the
source root. Add the dependency prefixes to your shell's `PATH` if you need
tools such as CMake or Make there. Plain `make` builds the configuration
selected during setup. The default Z install prefix is `$HOME/.local`.

```sh
cd z
export PATH="$PWD/deps/bin:$HOME/.local/bin:$PATH"
make install
```

### Install Z on Windows

Run from PowerShell.

```powershell
irm https://raw.githubusercontent.com/kaldron-labs/z/main/zinstall.ps1 | iex
```

Setup reuses compatible installations and prompts for a dependency scope,
with `local` as the default. The `system` and `user` scopes use WinGet for
standard packages such as Git, Kitware CMake, Ninja, and the selected
WinLibs toolchain. The `system` scope needs an Administrator PowerShell
session if a machine-wide install is required. Clang is the default on
Linux and Windows. Use `--compiler gcc` to select GCC. Both Windows
compilers target x64 MinGW-w64 with the Universal C Runtime (UCRT).
[Download zinstall.ps1](https://raw.githubusercontent.com/kaldron-labs/z/main/zinstall.ps1)

```powershell
.\zinstall.ps1 --directory .\z-dev --depth 10 --scope user
```

With the default checkout and Clang release configuration, build and install in
the same PowerShell session. The default install prefix is `$env:LOCALAPPDATA/Z`.

```powershell
Set-Location .\z
cmake --build build\clang-release
cmake --install build\clang-release
```

### Configure an existing checkout

From the checkout, run `./zconfig.sh` on Linux or `.\zconfig.ps1` in PowerShell.
In interactive menus, use Up/Down or Tab/Shift+Tab to move, Enter to select
the highlighted choice, or a number to select immediately. The Components
menu highlights `all` by default. It selects every library and application
supported on the target platform, including `zdash`. Choose `custom` to
enter a comma-separated list. Command-line options skip the corresponding
prompts. Unattended configuration also defaults to `all`.
The Profile menu defaults to `consumer`, which enables production libraries,
applications, and example targets for the selected components. Choose
`contributor` to also enable unit, Z-to-Z integration and interoperability tests,
and benchmarks. See [test suite selection](docs/testing.md).
Both installers and configuration scripts accept `--scope system` (`-s`),
`--scope user` (`-u`), and `--scope local`. Use `--non-interactive` to
skip the configuration prompts. Setup still installs missing dependencies
using the supplied scope, defaulting to `local` on both platforms.
For a missing dependency, interactive setup on Linux offers system-wide
installation when a distro package is available. On Windows, setup offers the
WinGet scopes that have a matching installer, `system` or `user`. If you chose
`local`, the checkout-local install remains the default.

| Scope | Linux | Windows |
| --- | --- | --- |
| `local` | Checkout's `deps/` directory | Checkout's `deps/` directory |
| `user` | `$HOME/.local` | `winget install --scope user` |
| `system` | Distribution package manager through `sudo` | `winget install --scope machine` |

Dependencies unavailable through the distribution package manager or WinGet
go under the checkout's `deps/` when a local recipe is available. An
installation or permission failure stops setup with a nonzero exit status.
Node packages such as zprove use pnpm when available and npm otherwise.
For `system` and `user`, they install for the
current user with the package manager's global mode. For `local`, they go
under `deps/pnpm` or `deps/npm`.

Python packages use a user virtual environment on `PATH` for `system` and
`user` when one is available. Setup uses `deps/python` for local scope and
when no user virtual environment is found.
[Build guide](docs/build.md) · [Dependency inventory](docs/dependencies.md)

### Use an SDK or contributor image

Install the SDK for your platform to build an external application with CMake
or pkg-config. The package examples show both ways to link. [SDK packages and examples](packaging/README.md)
On Linux, run `make pkg` to build packages for the configured components.
It detects Debian, Arch, or Red Hat derivatives and writes the packages to
`packages/` in the checkout.

Use the contributor images to build Z and run selected suites with the toolchain
and test dependencies already installed. [Contributor images](packaging/images/README.md)

## Module map

| Module | Scope |
| --- | --- |
| [zu](zu/README.md) | Framework underlying foundation: traits, metaprogramming, strings, spans, tuples, unions, reflection, formatting, fixed/decimal arithmetic, time, UTF and C APIs |
| [zm](zm/README.md) | Multithreading foundation: threads, synchronization, intrusive containers, reference counting, delegates, rings, scheduler, heaps, topology and backtraces |
| [zt](zt/README.md) | Framework types: owning arrays/strings, scratch storage, regex, time zones, bitmaps and formatting utilities |
| [ze](ze/README.md) | Framework error handling: platform errors, event and log vocabulary; Zi supplies asynchronous log sinks |
| [zf](zf/README.md) | Structured metadata and format adapters |
| [zi](zi/README.md) | Framework I/O: files, sockets, DNS, multiplexing, pooled buffers, shared-memory rings and heap tuning |
| [zcomp](zcomp/README.md) | Loadable byte compression codecs for raw Snappy blocks and complete LZ4 and Zstandard frames |
| [zdf_arrow](zdf_arrow/README.md) | Native record batches and Apache Arrow IPC streams and files |
| [zpkt](zpkt/README.md) | Linux Ethernet packet I/O through AF_PACKET, AF_XDP, DPDK, Solarflare ef_vi and Mellanox mlx5 |
| [zutcp](zutcp/README.md) | Linux user-mode TCP/IP and UDP over Zpkt through ZiMultiplex |
| [zv](zv/README.md) | Framework server-side utilities: configuration trees, TOML/YAML and runtime parameter binding |
| [zpb](zpb/README.md) | Protobuf implementation: native codec and schema compiler |
| [zfb](zfb/README.md) | Flatbuffers: native codec and schema compiler |
| [zdbus](zdbus/README.md) | D-Bus clients, servers and typed message routing: Linux-only |
| [ztcp](ztcp/README.md) | Asynchronous TCP links |
| [ztls](ztls/README.md) | TLS transport, cryptography and credential storage |
| [zquic](zquic/README.md) | QUIC over kernel UDP or Zutcp UDP, with streams, recovery, flow control, migration and qlog |
| [zhttp](zhttp/README.md) | HTTP/1.1, HTTP/2 and HTTP/3: applications, pools and streams |
| [zws](zws/README.md) | Websockets over H1/H2/H3 |
| [zrest](zrest/README.md) | REST APIs: typed request/response catalogs, clients/servers and SSE |
| [zgrpc](zgrpc/README.md) | GRPC over HTTP/2 and HTTP/3 |
| [zjrpc](zjrpc/README.md) | JSON RPC: envelopes, correlation and dispatch |
| [zmcp](zmcp/README.md) | Model Context Protocol endpoints |
| [zdb](zdb/README.md) | Typed, sharded, replicated database: recoverable sagas |
| [zdb_pq](zdb_pq/README.md) | PostgreSQL backing store and native types |
| [zdb_sl](zdb_sl/README.md) | SQLite backing store |
| [zdf](zdf/README.md) | Native tables and typed columns |
| [zdf_db](zdf_db/README.md) | Embedded time-series database with compressed columns and live subscriptions |
| [zdf_pq](zdf_pq/README.md) | Parquet import and export for Z tables |
| [zum](zum/README.md) | Authentication, authorization, OAuth 2.0/OIDC server and management tools |
| [ztc](ztc/README.md) | Telemetry publishers, collector agent and hub |
| [zrl](zrl/README.md), [zgtk](zgtk/README.md) | Terminal line editing/CLI and GTK application/model integration |
| [zdash](zdash/README.md) | GTK telemetry dashboard, included in the `all` bundle |

## Using the installed libraries

Installed headers use `<zof/Component.hh>` and applications link the owning
module libraries. Start with the [reflection examples](zf/README.md),
[HTTP applications](zhttp/README.md), [REST examples](zrest/example/), or
[database lifecycle](zdb/README.md). Module `example/` directories contain
runnable programs. Test commands, fixture services, logs and port assignments
are in [testing.md](docs/testing.md).
