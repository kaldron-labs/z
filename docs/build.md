# Build, test, and development

Part of the repository guidance mapped in [AGENTS.md](../AGENTS.md).

## Build system

### CMake migration

Use a separate Ninja build directory and select the libraries with
`Z_COMPONENTS`. Configure each compiler, build type, or sanitizer in its own
directory. CMake owns the production and test dependency graph. Ninja executes
it on Linux and Windows. The configuration scripts and presets place builds
under the checkout's Git-ignored `build/` directory by default.

With dependencies already available, `cmake --preset clang-release` selects
the same compiler and build directory as the default configuration scripts.
On Windows, put GNU-mode Clang from a MinGW-w64 UCRT toolchain on `PATH`.

After running `./zconfig.sh`, Linux users can invoke `make`, `make install`,
`make test`, and `make itest` from the source root. GNU Make 4.4 and Ninja 1.13
or later share an eight-slot jobserver by default. Plain `make` builds
production. `make install` builds production and installs the selected
configuration's libraries, tools, and public headers under its configured
prefix. Use `DESTDIR` to stage the install under another root.
`make test` builds the selected unit suites and stops at the first failing
suite. A suite of plain TAP executables runs in one zprove invocation.
Suites with test-specific CTest properties use CTest, which calls zprove
directly for TAP tests. `make itest` runs the unit suites before the
enabled integration and interoperability suites. Automatic selection uses
migrated suites for the configured components and skips optional suites with
unavailable prerequisites. Explicit suite selectors remain required to pass.
For missing test dependencies, reconfigure with
`./zconfig.sh --profile contributor` and your existing build options.
To provision specific suites, use the `consumer` profile with selectors such
as `--integration-modules` or `--interop-modules`.
From a module root, `make test` and `make itest` select that module's suites.
From its `test`, `itest`, or `interop` directory, `make test` selects that suite.
Make uses the build directory selected by the last successful native
`zconfig.sh` run. Set `Z_BUILD_DIR` to use another configured directory. Use
`make -j1` for a serial build. zprove uses its own scheduling defaults.

For coverage, configure with `--build-coverage` (`-C`) or select **Coverage**
in interactive setup. For gprof, use `--build-profiling` (`-p`) or select
**Profiling**. Both default to off. Linux and Windows support both modes with
Clang and GCC. See the [zconfig options](zconfig.md) for reporting commands.

Run `make clean` to remove compiler intermediates, Ninja build history, and
test output from the selected build tree. The linked libraries, programs
(including test executables), SDK headers, and CMake configuration stay in place.
The next `make` recompiles the production objects. Cleanup has the same scope
when invoked from a module or suite directory. External `Z_LOGDIR` destinations
are caller-owned.
The `make clean` and `make pkg` helpers require Node.js.

Run `make distclean` to remove the selected native Ninja build directory,
including its CMake configuration, binaries, staged headers, and test output.
It clears the recorded build selection if it points to that directory. Use
`Z_BUILD_DIR` to select a different dedicated build tree. In the checkout,
use a subdirectory of `build/` or a directory named `build-*` or
`cmake-build-*`. Other build trees, installed files, checkout dependencies,
and caches and logs outside the selected build tree stay in place. Configure
again before reusing the removed directory.

| Profile (`Z_BUILD_PROFILE`) | Roles enabled by default for selected components |
| --- | --- |
| `consumer` | Production libraries, tools, and examples |
| `contributor` | Everything in `consumer`, plus unit, integration, and interoperability tests and benchmarks |

The profile exposes migrated targets. Build the target or suite you want
explicitly, for example `cmake --build build/clang-release --target zi-examples`
for the Zi examples. A nonempty role selector replaces that role's profile selection.
`Z_TEST_MODULES`, `Z_INTEGRATION_MODULES`, `Z_INTEROP_MODULES`,
`Z_EXAMPLE_MODULES`, and `Z_BENCHMARK_MODULES` are semicolon-separated.
Selecting a suite enables its module and required libraries. You select the
dependency modules' suites separately. A selection that requires a component
listed in `Z_DISABLED_COMPONENTS` fails configuration.

On Windows, make compatible MinGW-w64 UCRT FlatBuffers and Protobuf SDKs
available to CMake when the selected interoperability suites require them.
The FlatBuffers suites also need `flatc` on `PATH`.

The `networking` bundle includes TCP, TLS, QUIC, HTTP, WebSockets, REST,
JSON-RPC, MCP, gRPC, Protobuf, FlatBuffers, and FIX on Linux and Windows.

Select `all` for every production library and application supported on the
target platform, including the `zdash` GTK dashboard. On Linux, this also
includes all packet backends. The build profile still controls which tests,
examples, or benchmarks are enabled.

On Linux, the `packet` bundle includes Zpkt, AF_PACKET, AF_XDP, and Zutcp's
user-mode TCP/IP and UDP stack.
Add `pkt_dpdk`, `pkt_sf`, or `pkt_mlx` to the `packet` selection for those
additional plugins.
Install the chosen plugins with the matching Zpkt release and pass the
appropriate driver path to the Env.
[Packet I/O dependencies](dependencies.md#linux-packet-io)

The `telemetry` bundle includes the telemetry libraries and the `ztcagent`
and `ztchub` programs. The `identity` bundle includes the identity client and
daemon. Select `tc`, `tc_app`, or `um` to build the corresponding SDK
library and its dependencies.

On Linux, `make pkg` builds packages for the selected production components
and writes them to `packages/` in the checkout. It detects the Debian, Arch,
or Red Hat family from the host distribution. [Packaging Z](../packaging/README.md)

### Source archive verification

Create the archive from the release commit, then verify it as a regular
user in the prepared offline Linux build environment. Run a consumer job and a
contributor job with explicit suites. Both commands require Node.js 22.12 or
later and the `xz` command. The verifier uses `xmllint` for suite reports.
Install the locked packaging tools before entering the offline environment.

```sh
pnpm --dir packaging install --frozen-lockfile --ignore-scripts
archive=$(packaging/source-archive /tmp/z-release)
packaging/verify-source-archive "$archive"
packaging/verify-source-archive "$archive" --suite unit:zu
```

The verifier uses read-only sources, a separate build directory, and a
staged install. It runs selected CTest suites with `Z_LOGDIR` unset to
exercise the build directory's default log root. It runs each SDK consumer
through CMake and pkg-config after relocating the install. The default
foundation check links each foundation library directly. Use `--components`
and `--consumer` to qualify another selection, such as
`--components http --consumer http`.
The verifier removes its scratch directory after a successful run and keeps
it on failure.

Use `--components u --consumer u` for the standalone Zu SDK, or
`--components mcp --consumer mcp` to verify the MCP and JSON-RPC consumers.
Use `--components 'tcp;quic' --consumer network` for TCP, TLS, QUIC, and D-Bus.
Use `--components 'tc_app;um' --consumer telemetry` for Ztc, ZtcApp, and Zum.
Use `--components gtk --consumer gtk` for GTK or
`--components db_sl_inspect --consumer sqlite-inspect` for the SQLite
inspection extension. On Linux, `--components 'packet;utcp' --consumer packet`
checks the installed AF_PACKET and AF_XDP plugins and the Zutcp API.
On Linux, SDKs installed with `CMAKE_INSTALL_LIBDIR=lib64` place their CMake
configuration in `share/cmake/zof` so `CMAKE_PREFIX_PATH` can find it.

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
  contains the zof and pguint128 PGXS extensions and is built
  after the standard directories. Document each exception in the module's
  README or `guidelines.md`, including its naming and build convention.
- `test` is for isolated unit tests. Tests which launch complete programs,
  require multiple services, exercise persistence or networking end to end, or
  require environment setup belong in `itest`, including tests that use
  interoperability tooling.
- Repository-owned unit and integration test programs use
  `ZuTest`/`ZuTestUtil`, emit valid TAP, and run from the corresponding
  module's CTest suite. Shell scripts may be fixtures invoked by a
  ZuTest driver; external harness scripts in `interop` may remain native.
- `util` is independently buildable. `itest` may depend on programs or scripts
  built by `util`; `util` must not depend on `itest`.
- Declare link, generator, and fixture dependencies in CMake so each target
  builds the libraries and tools it needs.
- Headers should be organized as a directed acyclic graph with idempotent
  inclusion guards. Tail inclusion should NOT be used unless there is an
  exceptional reason. Circular depndencies should be avoided by factoring
  out common code (example: `ZmFn_.hh` is factored out from `ZmFn.hh` to
  avoid inducing circular dependencies in dependents).

### Build configuration

- Configure Linux with `zconfig.sh` and Windows with `zconfig.ps1`.
- After a successful native configure, both scripts atomically record the
  absolute build directory in `build/.z-build-dir` as one UTF-8 line without a
  byte-order mark. Failed or cross configurations preserve the last native
  selection. For an external build with a read-only checkout, select the
  directory explicitly with `Z_BUILD_DIR` for the Linux Make entry points or
  `cmake --build <directory>` on either platform.
- Each `zconfig` run clears the selected build directory's CMake cache and
  generated configuration before applying the requested options. Ninja retains
  compiled outputs and rebuilds those whose inputs or commands changed. Use
  separate directories to keep release, debug, and sanitizer configurations
  available.
- Declare native SDK discovery and capability checks in CMake. Prefer the
  development package's pkg-config metadata.
- Linux executables and libraries use Zstandard-compressed DWARF at link time.
  Use a linker and debugger with support for compressed debug sections.

Run static source verification independently with, for example,
`scripts/zverify zm/test/ZmHeapTest.cc`. The contributor verifier follows
authored repository includes from the selected files.
[Verifier setup and cache](dependencies.md#repository-verification)

## Acceptance
- test suites must pass
  - clang: address sanitizer, leak sanitizer
  - valgrind: memcheck with leak checking

## Debugging

Run `gdb` or `valgrind` directly against an executable from the build directory's
`bin/` subdirectory.

## First checkout and configuration

Follow the [Linux or Windows quick start](../README.md#installation) from outside
a Z checkout. The installers clone a new destination or fast-forward an
existing checkout from its configured upstream, then configure CMake.
Use `./zconfig.sh` on Linux or `./zconfig.ps1` in PowerShell to configure an
existing checkout. Use `--help` to list the shared options or
`--non-interactive` to suppress prompts. Both default to `--scope local`.
The build and test entry points search the checkout dependency prefix alongside
user and system installations.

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
  --build-tools-dir "build/gcc-release" \
  --components 'fb;pb' --example-modules zpb --prefix /path/to/staged-sdk
```

The Windows build can generate and compile the target example without running
its Windows executable. Qualify the target binaries on Windows.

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
- Start the PR description with `(patch) [module] summary`, `(minor) [module] summary`,
  or `(major) [module] summary`. Use `[repository]` for repository-wide work.
  For example, `(patch) [zi] correct use of ZmFn in ZiMultiplex` and
  `(minor) [zws] harden the WebSocket upgrade` in one release bump minor once
  and both appear in its changelog.


## Dependencies & Configuration Notes
Core dependencies include `libck`, `hwloc`, `pcre`, and OpenSSL libcrypto.
Ztls builds its TLS 1.3 engine into `libZtls`, which provides Zquic's raw
handshake driver. Canonical `flatbuffers` and `flatc` are used only by explicit
FlatBuffers interoperability targets. For PostgreSQL and GTK, pass `--postgres`
and `--gtk` to the configuration script or select `db_pq` and `gtk` in
`Z_COMPONENTS`. Make dependency SDKs available to CMake through its search paths.
