# Z dependencies

This inventory separates production/build dependencies from optional test and
interoperability tools. See the native capability checks in [ZDependencies.cmake](../cmake/ZDependencies.cmake)
and each module's `CMakeLists.txt`. Install headers,
libraries and pkg-config metadata, not just runtime packages. Z does not require
Boost, Folly or BDE for its production libraries.

For a fresh Linux checkout, see the [zinstall instructions](../README.md#install-z-on-linux).
Run `./zconfig.sh` directly in an existing checkout. Setup checks all scopes
for compatible dependencies. With no scope specified, it prompts in an
interactive session and defaults to `local`. With `--non-interactive` or
without a terminal on standard input, Linux configuration uses the supplied
scope or `local` and installs missing prerequisites without setup prompts.

- `--scope local` installs missing dependencies under the checkout's `deps/`.
- `--scope user` (`-u`) installs missing dependencies available in the
  distribution's package repositories under `$HOME/.local`.
- `--scope system` (`-s`) installs missing dependencies available in those
  repositories with the distribution package manager through `sudo`.

Interactive setup offers a system-wide install for each missing prerequisite
with an available distribution package when the selected scope is `local`
or `user`. The default keeps the selected scope. Accepting uses `sudo`
for that package. On Windows, the menu offers the available WinGet scopes for
each missing tool. Choose `user` for your account or `system` for all users.
With local scope, keeping the checkout-local install is the default.
A failed system install stops setup.

Setup installs dependencies outside the distribution repositories under
`deps/`. Node and Python packages use their own package managers and the
scope rules below. Linux prefix installs use pinned source recipes
or Micromamba packages. New Micromamba environments live in `deps/pkg` for
local scope and `$HOME/.local/pkg` for user scope. Setup links packaged files
into the parent prefix's standard `bin`, `include`, `lib`, and `share`
directories. Existing `.packages` environments are reused at their original
paths because installed files can contain absolute paths. Have an HTTPS-capable
`curl` available to bootstrap prefix installs.

For native Linux CMake builds, run `./scripts/setup-deps` with the component,
profile, and suite selectors you intend to pass to CMake. The command checks
requirements. Pass `--scope` to also install missing requirements and
`--compiler gcc` to check GCC. Use `CMAKE_PREFIX_PATH` for additional SDKs.

```sh
./scripts/setup-deps --scope local -DZ_COMPONENTS=http -DZ_TEST_MODULES=zhttp
```

Node packages such as zprove use pnpm when available and npm otherwise.
System and user scope both install missing packages for the current user
using `pnpm -g` or `npm -g`. Local scope installs them under the checkout's
`deps/pnpm` or `deps/npm`, respectively.

For a pinned source fallback, fetch the verified archives into a local cache
first. The build command uses those archives and installs into the prefix you
choose. The source recipes cover OpenSSL, Binutils, PCRE, DPDK, rdma-core,
Concurrency Kit, and the OpenOnload ef_vi SDK.
Use the pinned PCRE 8.45 recipe when the distribution lacks the original
`libpcre` development package.

```sh
./scripts/setup-deps fetch --cache "$HOME/.cache/z/dependencies" openssl
./scripts/setup-deps build --cache "$HOME/.cache/z/dependencies" \
  --prefix "$HOME/.local" openssl
```

Pass `pcre` in place of `openssl` to fetch and build PCRE. For a custom PCRE
prefix, add its `lib/pkgconfig` directory to `PKG_CONFIG_PATH` and make
its shared library visible to the runtime loader, for example through
`LD_LIBRARY_PATH` while building and testing.

For native Windows CMake builds, use the PowerShell setup in
[MinGW support files](../mingw/README.md#powershell-and-cmake).

To build Z and pinned dependency recipes from an offline Conan cache, see
[Conan 2 packages](../packaging/conan/README.md).

## Toolchain

- Current [GCC](https://gcc.gnu.org/) or [Clang/LLVM](https://clang.llvm.org/),
  with GNU C++23 (`-std=gnu++2b`) support. The source uses modern features such
  as explicit object parameters; an older compiler accepting the flag may still
  be insufficient.
- [CMake](https://cmake.org/) and [Ninja](https://ninja-build.org/) generate and
  execute the build. The Linux source-root Make commands use
  [GNU Make](https://www.gnu.org/software/make/) 4.4 and Ninja 1.13 or later for
  the shared jobserver.
- The GNU Global tag hook uses Node.js 22.12 or later.
- Linux x86 Debug builds that include Zm use Valgrind's `helgrind.h` client
  annotations. `zconfig.sh --build debug` and the Clang Debug ASan shortcut
  `zconfig.sh -D` check for the headers.
- A pkg-config-compatible tool for dependency discovery: either the original
  [pkg-config](https://www.freedesktop.org/wiki/Software/pkg-config/) or
  [pkgconf](https://github.com/pkgconf/pkgconf). Only one is required. The build
  searches for `pkg-config`; if pkgconf is not installed under that name, set
  `PKG_CONFIG=pkgconf` when configuring.
- [GNU Binutils](https://www.gnu.org/software/binutils/) or suitable LLVM
  tools. Linux link flags request Zstandard-compressed debug sections.
- The Windows PowerShell installer provisions a standalone MinGW-w64 UCRT
  toolchain and matching SDKs for CMake. For Linux-to-Windows CMake builds,
  supply a target toolchain file and SDK. [Linux-to-Windows build guide](build.md#linux-to-windows-cmake-configuration)

## Required libraries

| Dependency | Requirement / discovery | Used for |
| --- | --- | --- |
| [Concurrency Kit](https://concurrencykit.org/) | `ck >= 0.6` | Atomic/concurrency primitives |
| [hwloc](https://www.open-mpi.org/projects/hwloc/) | `hwloc >= 2` | Hardware topology, affinity and NUMA placement |
| [Zcomp](../zcomp/README.md) | In-tree Snappy, LZ4 and Zstandard plugins selected by `df_pq` | Zdf Parquet pages |
| [PCRE](https://www.pcre.org/) | Original `libpcre`, the `libpcre` pkg-config module and `pcre_compile2` | `ZtRegex`; PCRE2 is not a drop-in replacement for this build |
| [c-ares](https://c-ares.org/) | `libcares` | Asynchronous DNS resolution |
| [OpenSSL](https://openssl-library.org/) | `libcrypto >= 3.5`, with working ML-KEM-768 provider/API | Embedded Ztls TLS 1.3 engine and direct Z cryptographic operations |
| [BFD and libiberty](https://www.gnu.org/software/binutils/) | CMake Binutils dependency | Backtraces and symbol handling |
| [ncurses/terminfo](https://invisible-island.net/ncurses/) | Linux `-lncurses`; other Unix branch uses `-lterminfo` | Terminal capabilities for Zrl |
| [GNU libiconv](https://www.gnu.org/software/libiconv/) | MinGW `-liconv`; libc supplies iconv on Linux | Character encoding conversion |

Ztls builds its TLS 1.3 engine and Fusion backend into `libZtls`. Its transport
and standalone cryptographic operations use OpenSSL libcrypto directly.
All engine sources and headers ship under `ztls/src`; no external TLS engine
checkout, headers, or libraries are required.
When both Brotli encoder and decoder development packages are available via
pkg-config, Ztls also builds support for certificate compression.

Zquic links `libZtls` for the raw handshake and negotiated packet protection.
Its direct libcrypto calls cover functions that include Initial packet
protection and Retry integrity.

Zconfig checks libcrypto and verifies that it can create an
ML-KEM-768 key and initialize encapsulation. Cross-compilation defers the
runtime check.

Platform runtime linkage also includes the C/C++ runtimes, math and atomic
support; Linux uses pthreads, realtime and dynamic-loading facilities. Windows
uses Winsock, DNS and Advapi32 system libraries. These are supplied by the
platform/toolchain rather than separate Z packages.

Zutcp links OpenSSL libcrypto directly through `CRYPTO_LIBS` for HMAC-SHA256
initial sequence numbers and Fast Open cookies. It does not depend on Ztls or
libssl. Its framework closure is Zu, Zm, Zt, Ze, Zf, Zi and Zpkt.

Zcomp plugins build private Snappy, LZ4, and Zstandard codec sources from
the checkout. The common library requires only the Z foundation.
[Zcomp plugin components](../zcomp/README.md#build-and-install)

ZdfArrow uses the native table API in Zdf. ZdfPq also uses the stored
table API in ZdfDB. ZdfDB uses Zdb for persistence.
Compressed IPC uses the
configured in-tree LZ4 or Zstandard Zcomp module at runtime. The Apache Arrow
SDK is used by the [separately built interoperability peer](../zdf_arrow/interop/README.md).

## Linux packet I/O

Applications link the common packet interface in `libZpkt`. Each `Zpkt::Env`
loads one of five backend modules from the configured module path.
[Zpkt module configuration](../zpkt/README.md#modules-and-named-interfaces)

### Solarflare ef_vi

Solarflare support is optional. Add `pkt_sf` to `Z_COMPONENTS`. Use the headers and ciul library from the same
[AMD OpenOnload release](https://www.amd.com/en/support/downloads/solarflare-downloads.html/ethernet-adapters/solarflare/x4-series.html#software-and-downloads).
The SDK targeted by the backend is OpenOnload 9.2.1.70. Install the matching
`onload-dev` package if supplied, or build the pinned AMD archive. The source
recipe uses `unzip`, a C compiler and Make to install the ef_vi headers and
shared `ciul` library into the requested prefix.

```sh
cache="$HOME/.cache/z/dependencies"
prefix="$HOME/.local/z-onload-9.2.1.70"
./scripts/setup-deps fetch --cache "$cache" onload
./scripts/setup-deps build --cache "$cache" --prefix "$prefix" --jobs 1 onload
cmake --preset gcc-release -DZ_COMPONENTS=pkt_sf \
  "-DZ_SF_INCLUDE_DIR=$prefix/include" "-DZ_SF_LIBRARY=$prefix/lib/libciul.so"
```

For an SDK in a private prefix, include its `lib` directory in the runtime
loader search path when running applications that load the Solarflare plugin.

Zconfig links an ef_vi probe as a shared object with unresolved symbols
disallowed. It searches the compiler's system headers and shared libraries
by default. Set both `SF_CFLAGS` and `SF_LIBS` for another SDK location.
A position-independent ciul archive is usable if the same probe links.

A physical port requires the matching AMD kernel driver and access to the
ef_vi device. Size the locked-memory limit for all registered Rx and Tx
backing, including page padding. Provider-reference receive also requires
the hugepage and queue resources requested by the selected driver and
datapath. The reserved software-loop interface needs only userspace libraries
and ordinary memory.

### AF_XDP, AF_PACKET, DPDK, and Mellanox

- `libZpkt_xdp.so` builds on Linux and uses the kernel AF_XDP and BPF APIs directly.
- `libZpkt_afp.so` uses the Linux packet socket and nftables netdev ingress
  APIs directly. The headers and running kernel must support socket-owned
  nftables tables (`NFT_TABLE_F_OWNER`). Interface open requires
  `CAP_NET_RAW` and `CAP_NET_ADMIN` in the governing user namespace.
- `libZpkt_dpdk.so` additionally requires `libdpdk >= 25.11` via pkg-config.
  The pinned DPDK 25.11.3 source recipe uses Meson, Ninja, and Python
  `pyelftools`. Install the libpcap development files to build the `net_pcap`
  driver used alongside `net_ring` in the software fixtures. Use a prefix
  beneath `$HOME` for the shared SDK. DPDK's EAL rejects driver paths under
  world-writable directories such as `/tmp` and `/var/tmp`.
  Enable it with `--pkt-dpdk` in the configuration script or `pkt_dpdk` in
  `Z_COMPONENTS`.
  The selected DPDK port requires its corresponding poll-mode driver.
  Bifurcated hardware and `net_af_packet` use the same kernel nftables ingress
  support and `CAP_NET_ADMIN` as AFP. Bifurcated ports also require PMD
  flow isolation and a wildcard Ethernet flow with a queue action.
- `libZpkt_mlx.so` requires `libibverbs` and `libmlx5` via pkg-config.
  Use the `rdma-core` source recipe above to install v65.0 into a private
  prefix. Put its `lib/pkgconfig` directory on `PKG_CONFIG_PATH` when
  configuring and make its shared libraries available to the runtime loader.
  Enable it with `--pkt-mlx` in the configuration script or `pkt_mlx` in
  `Z_COMPONENTS`.
  A physical port requires the kernel mlx5 RDMA driver, access to its uverbs
  device, sufficient locked memory, `CAP_NET_RAW` for raw packet QPs, and
  `CAP_NET_ADMIN` for the ingress claim. The software `_loop` requires the
  userspace libraries and runs without a NIC or network privileges.

Linux build headers must provide AF_XDP UMEM/ring offsets and need-wakeup
flags, XDP capability queries, BPF XSK maps, expected-FD XDP attachment protection
and socket network-namespace cookies. To run the AF_XDP plugin, the kernel must enable those
facilities and permit the setup operations. Driver-supported zero-copy is queried
at runtime; veth exercises software copy mode.

The scoped packet fixtures need root privileges (normally through sudo),
`unshare`, `iproute2`, Bash, zprove and coreutils. They create anonymous
network namespaces and their own veth/dummy links. Physical tests additionally
need caller-provisioned interfaces, queue steering, addressing and static kernel
neighbors on two hosts; the helper does not reconfigure those interfaces.
See [packet setup](../zpkt/util/README.md) and
[privileged tests](../zpkt/itest/README.md). Zutcp adds standard TCP over that
packet service; see its [kernel/native quickstart](../zutcp/util/README.md).
Native and independent-kernel fixtures also require ethtool, tcpdump and Node.js.

## Required platform services

| Dependency | Requirement / purpose |
| --- | --- |
| [D-Bus](https://www.freedesktop.org/wiki/Software/dbus/) bus service | Required on Linux by the Ztls vault. Native Zdbus implements the wire protocol directly and does not link libdbus; the libdbus development package is only an interoperability testing dependency. |

## Optional modules and services

| Dependency | Selection | Used for |
| --- | --- | --- |
| [SQLite](https://sqlite.org/) | `sqlite3 >= 3.37.0`; select the CMake `sqlite` bundle for the store and inspector. The Linux integration suite also needs the `sqlite3` CLI. | Zdb SQLite backing store |
| [PostgreSQL](https://www.postgresql.org/) | `libpq >= 16`; select the CMake `postgres` bundle, use `--postgres`, or select `db_pq` in `Z_COMPONENTS` | Zdb PostgreSQL backing store and PostgreSQL integration; extension builds also need server development headers/tools |
| [GTK 3](https://www.gtk.org/) | `gtk+-3.0 >= 3.24.0`; use `--gtk` or select `gtk` in `Z_COMPONENTS` | ZGtk and GUI tooling |
| [GNOME Keyring](https://gitlab.gnome.org/GNOME/gnome-keyring) / [Secret Service](https://specifications.freedesktop.org/secret-service/latest/) | Linux Vault keyring backend/service | Desktop credential storage and isolated Vault interoperability tests |

GTK brings its normal transitive dependencies, including
[GLib/GObject/GIO](https://gitlab.gnome.org/GNOME/glib),
[Pango](https://pango.gnome.org/), [Cairo](https://www.cairographics.org/),
[GdkPixbuf](https://gitlab.gnome.org/GNOME/gdk-pixbuf),
[ATK](https://gitlab.gnome.org/Archive/atk), and platform display/font libraries.
Use the distribution's development packages so their dependency closure and
pkg-config flags agree. Similarly, OpenSSL, hwloc and database package closures
are managed by their respective builds; they are not independently vendored by Z.

### PostgreSQL server extensions

The default ZdbPQ storage format requires two extensions on the server.

- [pguint128](https://github.com/kaldron-labs/pguint128) installs the SQL
  extension `uint`. It supplies `int1`, `uint1`, `uint2`, `uint4`, `uint8`
  and the signed and unsigned 128-bit types `int16` and `uint16`.
- `zof` supplies `zdecimal`, `ztime`, and `zbitmap`. The PostgreSQL server
  must be able to load the matching `libZu` shared library.

On native Linux, select `db_pq` and enable `Z_PGXS_EXTENSIONS` to build the
server extensions. This requires the pinned `pguint128` submodule, the target
server's development headers and PGXS files, GNU Make, and Python 3. Install
the dedicated `zdb-pgxs` component, then enable `uint` followed by `zof` in
each database. [Build, installation, and SQL examples](../zdb_pq/README.md#postgresql-type-extension)

Select `--no-db-pq-use-pgxs` for a fresh database with built-in PostgreSQL
types. Both formats use libpq 16 or later. The ZdbPQ runtime package also
contains optional SQL display functions for portable storage. A schema owner
can apply the file from a client. [Portable storage and SQL inspection](../zdb_pq/README.md#storage-format)

## Test, interoperability and benchmark dependencies

`zconfig` determines prerequisites from the selected components, build profile,
and explicit suite selectors. The default `consumer` profile checks production
build requirements. Enabling a test suite adds that suite's prerequisites. For
example, a consumer build of Zhttp requires its TLS libraries. A containerized
QUIC interoperability run gets external peers such as quiche from the QIR
configuration for that run.

These are not production codec/network dependencies. Install the tools for the
suites you intend to run; [testing.md](testing.md) covers environment and ports.

| Dependency | Consumers / purpose |
| --- | --- |
| [libdbus](https://www.freedesktop.org/wiki/Software/dbus/) | `dbus-1` development package detected by configure; builds the independent `zdbuspeer` reference peer for Zdbus interoperability tests, which also require `dbus-daemon` |
| [zprove](https://github.com/kaldron-labs/zprove) and Node.js 22.12+ | TAP unit, integration, and interoperability tests |
| [Python 3](https://www.python.org/) | Upstream QUIC Interop Runner and PostgreSQL extension code generation |
| [Node.js TOML tools](../scripts/README.md#other-utilities) | Locked TOML 1.1 parser for Zv, the QUIC tooling tests, and TOML-to-JSON configuration rendering |
| [Go](https://go.dev/) | REST, Protobuf, gRPC, and MCP reference peers. Each `go.mod` declares its required Go version. |
| [FlatBuffers](https://github.com/google/flatbuffers) and `flatc` | `flatbuffers >= 24`; explicit Zfb/Zdb/Ztc interoperability and comparison targets only |
| [Protocol Buffers](https://github.com/protocolbuffers/protobuf) and `protoc` | Zpb interoperability requires `protobuf >= 25`. The Zgrpc Go interop peer uses `protoc` with the Go plugins listed in its [README](../zgrpc/interop/README.md). |
| [Apache Parquet C++](https://arrow.apache.org/install/) | The independent peer selected with `--interop-modules zdf_pq`. On Windows use the UCRT64 Arrow SDK from [MSYS2](https://packages.msys2.org/packages/mingw-w64-ucrt-x86_64-arrow). |
| [csnappy](https://github.com/zeevt/csnappy), [LZ4](https://github.com/lz4/lz4), [Zstandard](https://github.com/facebook/zstd) | Pinned reference codecs for Zcomp interoperability and benchmarks |
| [curl](https://curl.se/), [Caddy](https://caddyserver.com/), [nghttp2](https://nghttp2.org/) (`nghttp`, `nghttpd`), [h2spec](https://github.com/summerwind/h2spec), [darkhttpd](https://github.com/emikulic/darkhttpd) | HTTP reference clients, servers and conformance/compatibility fixtures; curl needs the protocol support being exercised |
| [Docker](https://www.docker.com/), [QUIC Interop Runner](https://github.com/quic-interop/quic-interop-runner) | Containerized QUIC/HTTP interoperability |
| [ngtcp2](https://github.com/ngtcp2/ngtcp2), [quiche](https://github.com/cloudflare/quiche), [quic-go](https://github.com/quic-go/quic-go), [MsQuic](https://github.com/microsoft/msquic) | External QIR peers, selected by runner configuration |
| [Autobahn Testsuite](https://github.com/crossbario/autobahn-testsuite) | Opt-in WebSocket interoperability via Docker |
| [age](https://github.com/FiloSottile/age) | Independent encrypted-file interoperability; local age vectors also originate from [C2SP CCTV](https://github.com/C2SP/CCTV) |
| [OpenSSH](https://www.openssh.com/) | SSH-key fixtures/tools for age/key-loading tests |
| [X.Org Xvfb](https://www.x.org/), `xvfb-run`, `xauth` | Headless GTK/dashboard tests |
| [GDB](https://www.gnu.org/software/gdb/), [Valgrind](https://valgrind.org/), [LLVM sanitizers](https://clang.llvm.org/docs/AddressSanitizer.html) | Debugging, allocation tracing, memory/leak checks |

The QIR image additionally installs [ethtool](https://www.kernel.org/pub/software/network/ethtool/),
[iproute2](https://wiki.linuxfoundation.org/networking/iproute2),
[net-tools](https://net-tools.sourceforge.io/) and
[OpenBSD netcat](https://www.openbsd.org/) for network setup and diagnostics;
see [Dockerfile.interop](../zhttp/interop/Dockerfile.interop).

### Pinned Go fixture packages

[zrest/interop/go/go.mod](../zrest/interop/go/go.mod) declares Go 1.22 and
[golang-jwt/jwt v5.2.1](https://github.com/golang-jwt/jwt).
[zmcp/interop/go.mod](../zmcp/interop/go.mod) declares Go 1.26.0 and
[mcp-go v1.0.0-beta.1](https://github.com/mark3labs/mcp-go), plus these recorded
indirect dependencies:

- [google/jsonschema-go v0.4.2](https://github.com/google/jsonschema-go)
- [google/uuid v1.6.0](https://github.com/google/uuid)
- [santhosh-tekuri/jsonschema/v6 v6.0.2](https://github.com/santhosh-tekuri/jsonschema)
- [spf13/cast v1.7.1](https://github.com/spf13/cast)
- [yosida95/uritemplate/v3 v3.0.2](https://github.com/yosida95/uritemplate)
- [golang.org/x/text v0.14.0](https://pkg.go.dev/golang.org/x/text)

The manifests and accompanying `go.sum` files are authoritative for fixture
versions. Z's local Go residue utility is repository code, not a third-party
package.

## BFD shared libraries

The existing Linux recipe builds a shared BFD from the
[project's Binutils fork](https://github.com/djnz00/binutils-gdb):

```sh
git clone https://github.com/djnz00/binutils-gdb.git
cd binutils-gdb
git checkout binutils-2_40
./configure --enable-shared --enable-install-libbfd --with-pic --prefix=/usr/local
make -j8 all-bfd
sudo make install-bfd
```

Provide libiberty as well, and ensure the compiler and runtime loader can find
the installed headers/libraries. Package builds may supply these without the
custom build above.

On Windows, run from an MSYS2 **MINGW64** shell:

```sh
./mingw/mingw_bfd_dll.sh
```

The script builds BFD and libsframe DLLs/import libraries from MinGW archives.
Its link dependencies include libiberty, Binutils libsframe,
[GNU gettext/libintl](https://www.gnu.org/software/gettext/),
[zlib](https://zlib.net/) and [Zstandard](https://facebook.github.io/zstd/).
Windows setup provisions Zstandard whenever the selected toolchain requires
MinGW BFD.
See [mingw/README.md](../mingw/README.md) for installation and rebuild behavior.

For a nonstandard prefix, configure `PKG_CONFIG_PATH`, compiler include/library
search paths, and the platform runtime loader consistently. See
[the CMake dependency checks](../cmake/ZDependencies.cmake).

## Zfix independent FIX peer

QuickFIX/C++ is an optional fixture dependency, separate from the Zfix libraries.
The pinned version, source/dictionary checksums and SSL build helper are in
[zfix/interop](../zfix/interop/README.md). Build prerequisites are CMake, a C++17
compiler, OpenSSL development files, curl, tar and SHA-256 tools. The helper
uses a caller-selected installation root and verifies the canonical FIX 4.4
dictionary. For CMake interoperability tests on Linux, set `quickfix_ROOT` to
the installed SDK and select `Z_INTEROP_MODULES=zfix`. Set `Z_QUICKFIX_DICTIONARY`
to use a separate copy of the pinned dictionary.

## Repository verification

Contributor setup provisions Node.js and the locked Tree-sitter runtime and
C++ grammar for source verification. The consumer profile installs the
dependencies of its selected build components and suites.

On Linux, use `scripts/zverify`. On native Windows, use
`scripts/zverify.ps1`. The launchers use the Node executable and package
selected by setup, including when you run them from outside the checkout.
Supply `--root` to check another checkout. To install only the verifier
package when the prerequisites are available, run this from the checkout root.

```sh
tools/zverify/setup --scope local
scripts/zverify --module zm
```

Pass files or directories directly after `zverify`. In a shell that expands
globs, run `scripts/zverify zm/src/*.cc` to select those source files.
Combine positional targets with `--change BASE` to limit a change review.

`zverify` uses the `zprove` formatter. A terminal gets the console display
with live progress and colors. Redirected output uses the plain file
formatter by default. Use `--timer` for per-file timing, `--verbose` for the
assertions, or `--QUIET` for the summary. Run `scripts/zverify --help` for
the full display and scheduling options.

Use `--tap` for TAP 14. Each file's plan lists the checks for its kind.
Review suggestions appear as `TODO` assertions and unavailable checks as
`SKIP` assertions.
The run emits its plan before preparation. Its `related checks` result covers
forward dependencies and findings on other related paths.
`zverify` also emits TAP when run under a harness that sets `HARNESS_ACTIVE=1`.
Use `--json` for findings, diagnostics, selected files and reached repository
headers under `files`, and parse calls, hits and misses under `cache`.

Each authored C++ file is parsed at most once per run. Tree-sitter reads
literal includes in conditional branches and follows quoted local paths,
`zof/` headers, and unique module header names. Before parsing a named
class, struct or union definition, `zverify` replaces a component export
annotation such as `ZdfAPI` with spaces of the same width. Checks still
use the original source and positions. Compiler options, general macro
expansion and external or generated headers are outside the analysis.
Review diagnostics identify unresolved project includes and syntax
recovery sites where checks can miss declarations.
Use `--jobs N` to schedule per-file checks concurrently.

Setup uses pnpm when available and npm otherwise. Local installations live
under `deps/pnpm/zverify` or `deps/npm/zverify`. User and system scopes
install the package in the user's package area.

Fresh syntax projections are reused across CLI processes. Run
`scripts/zverify --clean` (Windows: `scripts/zverify.ps1 --clean`) to
remove logs. To reset the syntax cache, remove `.zverify/tree-sitter/`
from the input checkout.

## Linux messaging

The standalone `mq` component needs only Zi. The `mq_pgm` production
module builds its private OpenPGM sources with Z's C++ toolchain.
Unit and Z-to-Z tests need no upstream checkout. For the Linux
`mq_pgm` interoperability test (`--itest-modules mq_pgm`) or standalone
peer (`--interop-modules mq_pgm`), install
Autoconf, Automake, Libtool, GNU Make, Perl, Python and pkg-config and run
`git submodule update --init -- zmq_pgm/ext/openpgm`. Those roles build
OpenPGM release-5-3-128 at `cd3456a5c437bb542d9af2a37778ec7941dc05a5` for
the standalone peer. The namespace fixture also uses iproute2 and
`setpriv`. [Peer and build instructions](../zmq_pgm/interop/README.md)
