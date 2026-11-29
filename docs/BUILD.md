# Build, test, and development

Part of the repository guidance mapped in [AGENTS.md](AGENTS.md).

## Build system

### CMake migration

Use a separate Ninja build directory and select the libraries with
`Z_COMPONENTS`. Configure each compiler, build type, or sanitizer in its own
directory. The CMake targets available during the migration can be selected
independently of the legacy Make targets.

| Profile (`Z_BUILD_PROFILE`) | Roles enabled by default for selected components |
| --- | --- |
| `consumer` | Production libraries and tools |
| `contributor` | Unit tests and examples |
| `integration` | Integration fixtures |
| `interoperability` | External peer suites |
| `benchmark` | Performance harnesses |

The profile exposes migrated targets. Build the target or suite you want
explicitly. A nonempty role selector replaces that role's profile selection.
`Z_TEST_MODULES`, `Z_INTEGRATION_MODULES`, `Z_INTEROP_MODULES`,
`Z_EXAMPLE_MODULES`, and `Z_BENCHMARK_MODULES` are semicolon-separated.
Selecting a suite enables its module and required libraries. You select the
dependency modules' suites separately. A selection that requires a component
listed in `Z_DISABLED_COMPONENTS` fails configuration.

On Linux, the `packet` bundle includes Zpkt, AF_PACKET, and AF_XDP.
Add `pkt_dpdk`, `pkt_sf`, or `pkt_mlx` explicitly to build those plugins.
Select `utcp` for the native TCP/UDP library. Install the chosen plugins with
the matching Zpkt release and pass the appropriate driver path to the Env.
[Packet I/O dependencies](DEPENDENCIES.md#linux-packet-io)

The `telemetry` bundle includes the telemetry libraries and the `ztcagent`
and `ztchub` programs. The `identity` bundle includes the identity client and
daemon. Select `tc`, `tc_app`, or `um` to build the corresponding SDK
library and its dependencies.

See [Packaging Z](../packaging/README.md) for the SDK package recipes by
platform or distribution family.

### Source archive verification

Create the archive from the release commit, then verify it as a regular
user in the prepared offline Linux build environment. Run a consumer job and a
contributor job with explicit suites.

```sh
archive=$(packaging/source-archive /tmp/z-release)
packaging/verify-source-archive "$archive"
packaging/verify-source-archive "$archive" --suite unit:zu
```

The verifier uses read-only sources, a separate build directory, and a
staged install. It runs each selected SDK consumer through CMake and
pkg-config after relocating the install. Use `--components` and `--consumer`
to qualify another selection, such as `--components http --consumer http`.
The verifier removes its scratch directory after a successful run and keeps
it on failure.

Use `--components u --consumer u` for the standalone Zu SDK, or
`--components mcp --consumer mcp` to verify the MCP and JSON-RPC consumers.
Use `--components 'tcp;quic' --consumer network` for TCP, TLS, QUIC, and D-Bus.
Use `--components gtk --consumer gtk` for GTK or
`--components db_sqlite_inspect --consumer sqlite-inspect` for the SQLite
inspection extension. On Linux, `--components 'packet;utcp' --consumer packet`
checks the installed AF_PACKET and AF_XDP plugins and the Zutcp API.
On Linux, SDKs installed with `CMAKE_INSTALL_LIBDIR=lib64` place their CMake
configuration in `share/cmake/ZFramework` so `CMAKE_PREFIX_PATH` can find it.

### Module layout
- The Z modules are bundles of libraries and programs
- Every Z module is succinctly named `z*`, e.g. `zu`, `zdb`
- Z libraries scope naming with a corresponding prefix, e.g. `Zu`, `Zdb`
- Every Z module has these required subdirectories:
  - `src`: library and program source code
  - `test`: unit tests using `ZuTest`/`ZuTestUtil` and emitting TAP
- A module may also have these optional subdirectories when it has content of
  the corresponding role:
  - `util`: utility programs and scripts used by `itest`, `interop`, or `bench`
  - `itest`: integration tests using `ZuTest`/`ZuTestUtil` and emitting TAP
  - `example`: dependent programs demonstrating use of the module
  - `bench`: benchmark harnesses
  - `interop`: external interoperability tooling
- The standard directories are not an exhaustive allow-list. Additional
  module-specific directories are permitted as documented exceptions when a
  distinct facility does not fit a standard role; for example, `zdb_pq/ext`
  contains the libz and pguint128 PGXS extensions and is built
  after the standard directories. Document each exception in the module's
  README or `GUIDELINES.md`, including its naming and build convention.
- `test` is for isolated unit tests. Tests which launch complete programs,
  require multiple services, exercise persistence or networking end to end, or
  require environment setup belong in `itest`, including tests that use
  interoperability tooling.
- Repository-owned unit and integration test programs use
  `ZuTest`/`ZuTestUtil`, emit valid TAP, and run from the corresponding
  directory's `make test` target. Shell scripts may be fixtures invoked by a
  ZuTest driver; external harness scripts in `interop` may remain native.
- `util` is independently buildable. `itest` may depend on programs or scripts
  built by `util`; `util` must not depend on `itest`.
- Module build traversal starts with `src`, `test`, `util`, followed by `itest`
  and other directories in dependency order. Build `interop` before `itest`
  when `itest` uses its tooling.
- Headers should be organized as a directed acyclic graph with idempotent
  inclusion guards. Tail inclusion should NOT be used unless there is an
  exceptional reason. Circular depndencies should be avoided by factoring
  out common code (example: `ZmFn_.hh` is factored out from `ZmFn.hh` to
  avoid inducing circular dependencies in dependents).

### Build configuration
- use the `configure` wrapper named `zconfig` to reconfigure the build
  - usage: `zconfig -h`
- Linux executables and shared libraries use zstd-compressed DWARF at link time
  - requires a linker and debugger with zstd-compressed ELF debug-section support
  - retains full debug information; existing input objects can be reused
- this is a hierarchy of Makefiles that **intentionally** do not automatically rebuild dependencies in other directories
  - use a top-level `make -j8` to ensure all dependencies are rebuilt/refreshed
- put native SDK discovery and capability checks in `zconfig`
  - use the pkg-config metadata shipped by the development package
  - have `configure.ac` consume the resulting switches and flags as explicit inputs
- always recompile with `make -j8`
  - if not rebuilding everything, if library code has changed in a layer under development, always rebuild `src` before dependent `test`/`util`/`itest`/`example`/`bench`/`interop`, e.g. `make -C zquic/src -j8`
  - always build default target `all` before `make test`, e.g. `make -C zquic/test -j8 && make -C zquic/test test`
  - after build type has changed (release, debug, asan, etc.) do a top-level `make clean && make -j8` to rebuild
  - release-build verification must be configured through `zconfig`; after configuring the release build, run top-level `make clean` and then top-level `make -j8` so all dependent Z libraries and tests are rebuilt consistently
  - do not verify a release build by manually compiling selected modules or by rebuilding only dependent subdirectories; that can mix stale objects, stale generated dependency files, or libraries built under a different build type
- no warnings in build
  - they should be suppressed in the code if false-positive

## Acceptance
- test suites must pass
  - clang: address sanitizer, leak sanitizer
  - valgrind: memcheck with leak checking

## Debugging
- use `libtool exec` to run programs from `src`, `test`, `util`, `itest`,
  `example`, `bench`, or `interop` under debugging tools within the source tree
  - do not run the binaries in  `.libs` directly - library paths will be incorrect
  - `libtool exec` should be used to run `gdb`, `valgrind`, etc.

## First checkout and configuration

Follow the [Linux or Windows quick start](../README.md#install-z) from outside
a Z checkout. The installers clone into a new directory and configure CMake.
Use `./zconfig.sh` on Linux or `./zconfig.ps1` in PowerShell to configure an
existing checkout. Use `--help` to list the shared options or
`--non-interactive` to configure with provisioned tools and dependencies.

### Autotools baseline

The extensionless `zinstall` and `zconfig` entry points remain available for
Autotools parity checks during the migration. Run the baseline installer as a
regular user from outside a Z checkout.

```sh
curl -fsSL https://raw.githubusercontent.com/kaldron-labs/z/main/zinstall | sh
```

`zinstall [DIRECTORY [DEPTH]]` defaults to `./z` and depth `1`. It requires
a new directory, offers to edit the destination on a terminal, and runs the
checkout's `zconfig` after Git succeeds. With the piped form, append
`-s -- DIRECTORY DEPTH` to the `sh` command to supply either argument.

Developers with a source tree can run `./zconfig` directly. It configures
that checkout and leaves its Git revision in place. On Linux the default
prefix is `$HOME/.local`. Use a positional argument to select another
prefix. Run `./zconfig --help` to see option values and defaults.

A terminal invocation can offer to install missing native dependencies. A
system-wide install requires explicit confirmation before sudo. For CI,
provision dependencies first and use `--non-interactive`, which skips the
menu even when a terminal is attached. Missing prerequisites fail before
configuration. Both entry points finish at configure. Build and install
are separate commands.

### Autotools quick commands

- `./zconfig /opt/z` configures the build with a prefix. Common flags include
  `-c` to rerun `autoreconf`, `-d` for debug, `-L` for Clang, `-G` to disable GTK,
  and `-P` to disable PostgreSQL. See `./zconfig -h` for all options.
- On Linux, AF_PACKET and AF_XDP default to enabled. Zconfig enables DPDK when
  its SDK passes the native probe. Use `-K` to disable it. Use `-s` for Solarflare ef_vi and `-M` for
  Mellanox mlx5 after installing their dependencies. The backends build after
  common Zpkt. [Packet I/O dependencies](DEPENDENCIES.md#linux-packet-io)
- `make` builds enabled production targets in dependency order with a shared
  eight-job jobserver. An explicit `-j` or an inherited jobserver takes precedence.
- `make install` installs libraries/headers into the configured prefix.
- `make test` builds production and runs only unit tests, stopping at the first
  failure.
- `make itest` runs the unit tests first, followed by integration and
  interoperability. Fixtures for disabled dependencies are skipped.
- Use `libtool exec` to run source-tree test binaries under `gdb`, `valgrind`, and similar tools; do not run binaries from `.libs` directly.
- Some optional features (for example libbfd backtracing) require external builds; see [README.md](../README.md) for platform-specific steps.


## Linux-to-Windows CMake configuration

Use a MinGW-w64 cross toolchain file with `CMAKE_SYSTEM_NAME=Windows` and a
compiler that supports the C++23 feature checks. Configure the file to search
the target SDK for packages, headers, and libraries while finding programs on
the Linux host. Set `Z_WINDRES` to the cross toolchain's `windres` executable.
Clear host entries from `PKG_CONFIG_PATH` and point `PKG_CONFIG_LIBDIR` at the
target SDK's pkg-config directories.

Generated-code targets use Linux executables from the same Z revision. Build
the host generators after provisioning the dependencies for the `zfb` unit
suite.

```sh
cmake --preset gcc-release '-DZ_COMPONENTS=fb;pb' -DZ_TEST_MODULES=zfb
cmake --build --preset gcc-release --parallel 1 --target zflatc zfbsave zfbmapexport zprotoc
./zconfig.sh --non-interactive --target windows --compiler gcc \
  --toolchain /path/to/mingw-toolchain.cmake \
  --build-tools-dir "../${PWD##*/}-build/gcc-release" \
  --components 'fb;pb' --example-modules zpb --prefix /path/to/staged-sdk
```

The Windows build can generate and compile the target example without running
its Windows executable. Qualify the target binaries on Windows.

## Autotools Linux-to-Windows configuration

Prepare a separate native build tree from the same sources. Its absolute
path goes in `Z_BUILD_TOOLS_DIR`. Target generation uses the Linux executables
`zfb/itest/zfbsave`, `zfb/itest/zfbmapexport`, `zfb/src/zflatc`, and
`zpb/src/zprotoc` from that tree.

Set `CK_CFLAGS`, `CK_LIBS`, `HWLOC_CFLAGS`, `HWLOC_LIBS`, `CARES_CFLAGS`,
`CARES_LIBS`, `CRYPTO_CFLAGS`, `CRYPTO_LIBS`, `PCRE_CPPFLAGS`,
`PCRE_LDFLAGS`, and `PCRE_LIBS` for the target SDK. An explicitly set empty
value is valid where the toolchain supplies the search path. When an optional
SDK is enabled, also supply its `*_CFLAGS` and `*_LIBS` values. Use the
`SQLITE`, `PQ`, `GTK`, `BROTLI`, `FB_INTEROP`, `PB_INTEROP`, or
`QUICKFIX` stem. Supply `FLATC`, `PG_CONFIG`, or `QUICKFIX_DICT` when the
corresponding consumer is enabled. The native generators use their own build
tree and SDK.

```sh
export Z_BUILD_TOOLS_DIR=/absolute/path/to/native-build
# Export CK, HWLOC, CARES, CRYPTO, and PCRE target flags as described above.
./zconfig --non-interactive --target=windows --architecture=x86-64 --compiler=gcc \
  --no-sqlite --no-postgres --no-gtk --no-brotli \
  --no-flatbuffers-interop --no-protobuf-interop --no-quickfix /target/z
```

## Testing Guidelines
- Tests are built as standalone binaries under each module’s `test/` directory.
- Run specific tests directly from the build tree, for example
  `./zt/test/ZtArrayTest` or `./zdb/itest/zdbsmoketest`.
- Use `ZuTestUtil` and underlying `ZuTest` for TAP-emitting unit tests.
- No top-level coverage target is defined; document any new test entry points in the module `test/` directory.


## Commit & Pull Request Guidelines
- For small commits, use a single commit-message line of 94 characters or fewer.
- For large commits involving multiple changes, use a single overview line followed by `- ` bullets, one for each significant change. Keep each line to 94 characters or fewer.
- Large global renames or cleanups may be summarized as such.
- For PRs, include a short summary, list touched modules, and note tests run plus platform/toolchain details.


## Dependencies & Configuration Notes
Core dependencies include `libck`, `hwloc`, `pcre`, and OpenSSL libcrypto. Ztls builds its TLS 1.3 engine into `libZtls`, which provides Zquic's raw handshake driver. Canonical `flatbuffers` and `flatc` are used only by explicit FlatBuffers interop targets. Optional components include `libpq` (PostgreSQL) and `gtk+3`; enable/disable via `zconfig` (`-P`, `-G`) or `configure` flags.
Direct configure callers supply the SDK flags for enabled features.
Run `./configure --help` to list the switches and environment variables.
