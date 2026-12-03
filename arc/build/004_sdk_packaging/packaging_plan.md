# Packaging implementation plan

Implement [packaging.md](packaging.md) in one repository with one release
version, migrating from Autotools to CMake with Ninja. Deliver a
component-selectable installed SDK, a complete source release, and versioned
contributor environments. This document plans the work; it does not implement
the build changes or select unverified dependency versions. All CMake commands,
options, presets, and targets below describe the proposed interface.

## Autotools baseline

Before the CMake migration, the Linux installation instructions used
`curl -fsSL …/zinstall | sh`. The root-level `zinstall` script clones into a
new directory and hands off to the checkout's `zconfig`. It defaults to
`./z` and depth `1`. It accepts positional arguments or `--directory PATH`
and `--depth N`.

`zconfig` configures an existing checkout. It resolves native SDKs and can
offer dependency installation in a terminal. CI provisions dependencies
before running `zconfig --non-interactive`. For cross builds, it takes
explicit target SDK inputs and skips native SDK probes. Both scripts finish
at configuration. Scalar options accept a separate value or an attached
value with `=`. Help shows the space-separated form.

Commits `d31e0d9b8` and `d18b94d19` establish this baseline. The shell
fixtures passed, and isolated native, MinGW and direct Autotools configure
runs produced the expected Makefiles. Those checks ended at configuration.
The binary, installed-SDK and archive gates below apply to the proposed
packaging work.

## 1. Establish the component and release contract

**Files:** `configure.ac`, `Makefile.am`, `zinstall`, `zconfig`, `docs/DEPENDENCIES.md`,
`docs/BUILD.md`, module and subdirectory `Makefile.am` files as migration inputs; proposed
`cmake/ZComponents.cmake` as the authoritative component declaration.

- Inventory every module's direct Z dependencies, public-header dependencies,
  external compile/link dependencies, production programs, generators, platform
  restrictions, and optional suites. Start from actual includes and link inputs,
  not just the existing top-level traversal order.
- Record component membership and dependency edges once in structured CMake
  declarations. Use those declarations to resolve configuration selection and
  validate target links, installed metadata, and package component mappings.
  Do not introduce a second independent JSON dependency graph.
- Define foundation, networking, data/storage, and applications/GUI bundles as
  named selections of individual modules. Treat the bundles as conveniences;
  resolve the full dependency closure for any individual selection.
- Proposed default: consumer profile plus the foundation bundle. Define the
  exact bundle membership after the inventory; PostgreSQL and GTK remain
  explicit opt-ins. Make SQLite an explicit storage option too. Do not
  automatically promote the currently excluded `zdash` into a supported bundle.
- Keep `VERSION` authoritative. Use `zof` for distribution and CMake package
  identity and `<zof/...>` for public headers. Retain the existing executable and
  library names and shared-library versioning initially.
  Decide the public include namespace separately: `AC_INIT([zlib], ...)`,
  `pkginclude_HEADERS`, and the public include layout currently couple these concerns.
  Prefer explicitly retaining the existing include namespace while changing the
  distribution name; do not create compatibility forwarding headers.
- Select one Linux distribution, architecture, compiler/runtime combination,
  and CPU baseline for the initial binary release after a clean build proves it.
  Record exact tested versions, including linker/debugger support for compressed
  DWARF. For the initial Windows source build and SDK validation, use x64
  standalone GCC with MinGW-w64 UCRT, native CMake, and Ninja from PowerShell.
  Qualify a standalone distribution such as WinLibs and record the exact tested
  versions and CPU baseline. Qualify GNU-mode Clang as a second Windows compiler
  after the GCC baseline passes. Preserve Linux/Windows and x64/ARM as project
  targets and expand the binary release matrix as CI validates each combination.

### Current inventory for the migration

Use the top-level traversal and each directory's install rules to account for these
modules. The rows group related work. Actual link inputs determine dependency edges.

| Area | Modules in the current build | Packaging detail |
| --- | --- | --- |
| Foundation and I/O | `zu`, `zm`, `zt`, `ze`, `zf`, `zi` | Preserve Linux epoll and Windows IOCP source selection in Zi. |
| Codecs and utilities | `zpb`, `zfb`, `zv`, `zrl` | Ship the native `zprotoc` and `zflatc` generators. Cross builds need host-runnable generators. |
| Packet I/O | `zpkt`, `zutcp` | Linux only. Zutcp links common Zpkt and libcrypto directly. It provides TCP and UDP through Zi. |
| Transports and protocols | `ztcp`, `ztls`, `zquic`, `zfix`, `zhttp`, `zws`, `zgrpc`, `zrest`, `zjrpc`, `zmcp` | Account for both `libZfixFmt` and `libZfix`, and the installed `zfix` and `zfixd` tools under `zfix/util`. |
| Platform service | `zdbus` | Linux Ztls vault uses native Zdbus. The D-Bus service is a runtime requirement of that facility. The libdbus development package belongs to the interop peer. |
| Storage, services and UI | `zdb`, `zdb_pq`, `zdb_sqlite`, `zum`, `ztc`, `zdf`, `zgtk` | Capture secondary libraries such as `libZdbMem`, `libZdbSLInspect` and `libZtcApp`. PostgreSQL, SQLite and GTK have separate build switches. `zdash` is outside the active traversal. |

### Linux packet packages

Build versioned `libZpkt` from `zpkt/src`. Its shared ingress code needs Linux
nftables headers with `NFT_TABLE_F_OWNER`. Applications link the common library.
Each `Zpkt::Env` loads one configured module by path through the `ZpktPlugin`
entry point. Preserve the unversioned module filenames and the existing
`libdir` installation. [Module contract](zpkt/README.md#modules-and-named-interfaces)

| Backend artifact | Current Linux selection | Build and runtime requirements |
| --- | --- | --- |
| `libZpkt_afp.so` (AF_PACKET) | Enabled by default on Linux, with a separate disable switch. | Linux packet sockets and socket-owned nftables ingress. Opening an interface requires `CAP_NET_RAW` and `CAP_NET_ADMIN`. |
| `libZpkt_xdp.so` (AF_XDP) | Enabled by default on Linux, with a separate disable switch. | Linux AF_XDP and BPF UAPI headers. The module uses kernel APIs directly. Driver capabilities determine zero-copy support. |
| `libZpkt_dpdk.so` (DPDK) | `zconfig` probes the SDK for its native default. `-K` omits it. Direct configure opts in with `--with-dpdk=yes`. | Probe `libdpdk >= 25.11`. Record the PMD required by each deployment or fixture. |
| `libZpkt_sf.so` (Solarflare ef_vi) | Probed native default. Enable with `zconfig -s` or direct `configure --with-sf=yes`. | Use matching OpenOnload ef_vi headers and ciul library. Preserve the shared-module link probe and paired `SF_CFLAGS` / `SF_LIBS` overrides. |
| `libZpkt_mlx.so` (Mellanox mlx5) | Probed native default. Enable with `zconfig -M` or direct `configure --with-mlx=yes`. | Probe rdma-core's `libibverbs` and `libmlx5` and link-check the Direct Verbs raw-packet APIs. |

Model each backend as a selectable runtime component requiring the matching
Zpkt core release. Keep vendor SDK probes and link flags on their owning
targets. For the proposed Linux packet bundle, include AFP and XDP by default
and select DPDK, SF and MLX explicitly. Exclude packet components from MinGW.
Record driver, device access and locked-memory requirements for physical ports
in the deployment guide. [Packet dependencies](docs/DEPENDENCIES.md#linux-packet-io)

**Acceptance:** every installed library/program and external dependency has an
owner in the inventory; proposed defaults and bundle membership are documented;
dependency cycles and unsupported platform selections are diagnosed.

## 2. Prove and migrate the CMake target graph

**Files:** proposed root/module `CMakeLists.txt`, `CMakePresets.json`, `cmake/`
helpers/toolchain files; existing `configure.ac`, `m4/`, `zinstall`, `zconfig`, Makefiles,
`docs/BUILD.md`, `docs/TESTING.md`, and automation as migration inputs.

### Pilot and configuration switching

- Start with the foundation-to-HTTP library closure, HTTP unit tests, and a small
  installed external consumer. On Linux this includes Ztcp, Ztls, Zquic and
  the Zdbus dependency of Ztls. This pilot exercises the Phase 8 HTTP unit
  path. Using Zutcp as a UDP provider is optional on Linux. Validate selective
  builds, preset switching, and the installed consumer on Linux before
  converting the rest of the graph. Use the same HTTP pilot with the
  Windows-supported dependency closure for native Windows qualification.
- Define one target for each library/executable and explicit source lists.
  Express library dependencies with target links and correct public/private
  usage requirements. Let the build graph determine rebuild order across module
  directories; do not translate recursive `SUBDIRS` traversal into custom targets.
- Keep library targets independent of tests. Define `zhttp-unit-tests` as an
  aggregate of HTTP test executables, each depending on the libraries it uses.
  Exclude test, integration, interop, example, and benchmark executables from
  the default build; explicitly requested targets remain buildable.
- Provide configure/build/test presets for `gcc-release`, `gcc-debug`,
  `clang-release`, `clang-asan`, and `mingw-release`, each with its own build directory. Compiler,
  architecture, sanitizer, and ABI-affecting choices must be consistent throughout
  a dependency closure. Start with single-configuration Ninja; do not switch
  compilers inside an existing cache. The native Windows `mingw-release` preset
  selects the standalone GCC/UCRT toolchain. Use toolchain files for cross builds
  and keep local dependency-prefix overrides in user presets.
- Validate compiler features beyond accepting C++23, Linux zstd-compressed DWARF,
  release/debug flags, sanitizer compilation/linking, and CPU baseline selection.
  Scope options to targets; export only genuine public consumer requirements.
- Implement and exercise this proposed workflow:

  ```sh
  cmake --preset gcc-release -DZ_COMPONENTS=http
  cmake --build --preset gcc-release --target Zhttp -j8
  cmake --preset clang-asan -DZ_COMPONENTS=http -DZ_TEST_MODULES=zhttp
  cmake --build --preset clang-asan --target zhttp-unit-tests -j8
  ctest --preset clang-asan -L '^zhttp-unit$' --output-on-failure
  cmake --build --preset gcc-release --target Zhttp -j8
  ```

- Keep CTest execution separate from building executables. Register module/role
  labels and use the `zprove` TAP runner so TAP failures, malformed output,
  and nonzero exits fail the run. On Windows, run the TAP adapter and test
  executables without a POSIX shell. Provision the released zprove tarball and Node.js for TAP tests.
  Keep existing non-test Perl usage during the migration. An optional `check-zhttp`
  target may depend on HTTP test binaries and then invoke the filtered CTest
  suite.

### Windows verification over SSH

- Use the x64 Windows test host reachable with `ssh windows`. Run commands from
  a PowerShell session without loading profiles. Start the smoke test in fresh
  source and build directories with a controlled `PATH` and isolated test
  fixtures for the user-local and system-wide dependency locations. Verify
  reuse of installed prerequisites and that only missing prerequisites trigger
  a scope choice. Verify the `-g` and `--global` system-wide path and failure
  when the requested installation fails. Apply the same onboarding checks on
  Linux. Exercise the installer handoff, then build, test, and install the
  HTTP pilot and build and run the external SDK consumer. Record the exact
  tools and dependency versions and any checks blocked by missing prerequisites.
- Confirm `Z_LOGDIR` handling through CTest on the Windows host with the variable
  unset in the caller. The Linux pilot can run independently. Use a Linux
  MinGW-w64 UCRT cross-build to check DLL and SDK staging when the target SDK is
  available and native build checks are temporarily blocked.
- Use the SSH host for native smoke tests. For release qualification, verify that
  the documented PowerShell setup and installed-SDK workflow succeed on clean
  Windows without MSYS2. The Linux release can proceed while that gate is pending.

### Components and profiles

- Introduce `Z_COMPONENTS` for modules/bundles, `Z_BUILD_PROFILE` for available
  roles, and `Z_TEST_MODULES` for unit-test selection independent of the library
  dependency closure. Add explicit integration/interop/example/benchmark suite
  selectors. An explicit test-module selection enables that role for the named
  module; it must not enable dependency tests. Document precedence and reject
  conflicts with explicit component disables.
- Define profiles as availability presets, not instructions to build every
  enabled role automatically:

  | Profile | Available targets beyond selected production targets | Execution |
  | --- | --- | --- |
  | Consumer | None unless explicitly selected | No tests or peers by default |
  | Contributor | Selected unit tests and examples | Explicit module test build, then CTest |
  | Integration | Selected integration suites and helpers | Explicit integration build and run |
  | Interoperability | Selected reference-peer suites | Explicit interop build and run |
  | Benchmark | Selected performance harnesses | Explicit benchmark build and run |

- Expand component dependencies before external probes. Reject unknown names,
  dependency-disable conflicts, and unsupported platform selections. Print the
  requested/resolved components, roles, suites, and dependency versions.
- Gate discovery of CK/hwloc, PCRE, c-ares, OpenSSL, database clients,
  GTK, packet SDKs and terminal/platform dependencies on the resolved graph.
  Build the TLS 1.3 engine and its OpenSSL and Fusion backends into `libZtls`
  from `ztls/src`. Preserve Fusion's per-source ISA flags and runtime CPU
  selection. Make Brotli certificate compression an explicit feature requiring
  both `libbrotlienc` and `libbrotlidec`. Preserve the `libcrypto >= 3.5`
  check and ML-KEM-768 key-generation and encapsulation-initialization probe.
  Verify provider availability on the target when cross-compiling.
- Probe fixture tools only for explicitly selected suites. Remove REST's
  automatic Go-peer build behavior and audit other implicit download hooks.
  Keep canonical flatc/FlatBuffers, protoc/Protobuf, QuickFIX and its FIX44.xml,
  Go reference peers and QIR images scoped to their interoperability suites.
  Configure/build must never fetch dependencies; dependency setup remains explicit.
- Classify each `util` program: production CLIs may be selected for consumer
  builds; test helpers belong only to their suite graph. Helpers must remain
  independently buildable without depending on the tests that use them.
- Build the PostgreSQL client backend against `libpq >= 16`. Preserve the
  server build and install steps in `zdb_pq/ext/Makefile.am`: build both
  `libz/` and the pinned `pguint128/` submodule with the target server's
  PGXS, selected by `pg_config`. Supply Python 3 for pguint128's operator
  generator and declare the server's runtime dependency on `libZu` for libz.
  Stage the shared libraries under PostgreSQL's package library directory
  and each control file and versioned SQL script under its extension directory.

### Build and verification phases

Use [REBUILD.md](REBUILD.md) as the source for the 20-phase build and
verification workflow. The phase prerequisites below govern migration and
verification. Derive CMake target dependencies from actual source, link, and
generated-file inputs. A phase may contain several independently selectable
targets and suites. Building a library closure builds only the libraries and
tools those targets need.

| Phase | Prerequisites | Build and verification scope |
| --- | --- | --- |
| 1 | — | `zu`, `zm`, `zt`, `ze`, `zf`, `zi`, `zv` and their unit tests |
| 2 | 1 | `ztcp` and its unit tests |
| 3 | 1 | `zdbus`, then `ztls`. Run each enabled module's unit tests. |
| 4 | 2, 3 | `zquic` and its unit tests |
| 5 | 1 | Linux `zpkt` core, AF_PACKET, AF_XDP, and enabled DPDK, Solarflare, and Mellanox plugins. Run unit and backend fixtures. |
| 6 | 2, 3, 5 | Linux `zutcp` unit tests, native TCP/UDP fixtures, Ztcp/Ztls application drivers, and independent Linux TCP interoperability |
| 7 | 2, 3, and 6 when enabled | `zfix` tests and the Linux FIX benchmark |
| 8 | 4 | `zhttp` tests and QIR interoperability |
| 9 | 8 | `zws` and its tests |
| 10 | 8 | `zfb` and its tests |
| 11 | 8 | `zpb`, `zgrpc`, and their tests |
| 12 | 9 | `zrest` and its tests |
| 13 | 9 | `zjrpc`, `zmcp`, and their tests |
| 14 | 2, 3 | `zdb` and its tests |
| 15 | 14 | Enabled `zdb_pq`, `zdb_sqlite`, and `zdf` builds and tests |
| 16 | 2, 3 | `zrl` and its tests |
| 17 | 15 | `ztc` and its tests |
| 18 | 17 | `zum` and its tests |
| 19 | 2, 3 | `zgtk` and its tests when enabled |
| 20 | 18, 19 | `zdash` and its tests when selected and supported |

- Build and run each selected suite explicitly. Keep configuration fixed
  within a phase run, reuse the build tree for that preset, and skip components
  disabled for that selection. Preserve the phase freezes in the rebuild guide.
- Use a shared build budget of at most eight jobs across ready phases.
  Run memory-intensive rebuilds serially when the host cannot support overlap.
  In particular, Phases 2, 3, and 5 can start after Phase 1. Phase 4 can run
  alongside Phase 6 or 7 once their prerequisites are met. Apply the same rule to the
  later independent branches and to the Phase 15 modules when their target
  dependencies are satisfied. [Phase concurrency](REBUILD.md#phase-concurrency)
- Keep three GNU Make entry points on Linux. Plain `make` builds production
  using the phase and module dependencies and starts a shared eight-job
  jobserver by default. `make test` adds module unit suites using zprove and
  stops at the first failure. `make itest` runs the unit suites before module
  integration and interoperability, skipping peers whose dependencies are
  disabled. The source-root commands delegate to the CMake-generated Ninja
  graph. Use the same CMake and Ninja backend on Linux and Windows.
- In Phases 5 and 6, run available private veth and DPDK software fixtures.
  Include Solarflare and Mellanox software/provider tests in Phase 5. Run the
  hardware wire fixtures when the selected SDK, device, and peer are available.
  Skips for unavailable hardware count as passes for qualification. Record
  the corresponding wire coverage as unexercised. Phase 7 compares kernel TCP, AF_PACKET,
  AF_XDP, and DPDK when enabled. Qualify Solarflare and Mellanox with the
  Phase 5 and 6 wire fixtures. [Zpkt fixtures](zpkt/itest/README.md) ·
  [Zutcp fixtures](zutcp/itest/README.md) ·
  [FIX benchmark](zfix/bench/README.md#managed-plain-fix-over-tcp)
- Keep the optional Linux Zquic-over-Zutcp integration fixture selectable
  after both Phases 4 and 6 have built. Its Zutcp and Zpkt dependencies belong
  to the fixture target. [Zquic integration fixtures](zquic/itest/README.md)

### Complete migration and retire Autotools

- Validate difficult cases early: generated version/feature headers, public
  inline dependencies, the separately instrumented Zm heap test, shared-library
  filenames/SONAMEs, MinGW DLL exports/import libraries and UTF-8 manifest object,
  PGXS integration, and host generators versus target executables in cross builds.
  Use the current `ZBuildConfig.hh` selections to check public ABI parity.
  Cross builds currently use four host tools via `Z_BUILD_TOOLS_DIR`:
  `zfbsave`, `zfbmapexport`, `zflatc`, and `zprotoc`. Model host tool
  execution and generated target sources as separate dependencies.
- Generate headers, include-layout support, and fixtures in the build tree.
  Replace configure's source-directory symlink side effects and source-relative
  build assumptions. Keep the source tree read-only during tests.
- Migrate and verify the remaining modules in rebuild phase order, allowing
  phases with satisfied prerequisites to proceed concurrently. Compare
  relevant compile/link flags, installed contents, runtime behavior, and test results with a clean
  Autotools baseline. Reuse source files, never objects from the old build.
- At cutover, rename the root scripts to `zinstall.sh` and `zconfig.sh` and add
  equivalent `zinstall.ps1` and `zconfig.ps1` scripts. Each installer clones into
  a new directory and hands off once to the matching configurator in the new
  checkout. Each configurator also runs directly from an existing checkout and
  configures a separate CMake build directory. All four scripts finish at
  configuration. Build and install remain separate CMake commands.
- Give each script pair identical usage and functionality. Match option names,
  short aliases, positional arguments, `--option value` and `--option=value`
  forms, help, validation, and failure behavior. Preserve the installer's
  default checkout directory (`./z`), clone depth (`1`), and terminal prompt.
  Match configurator menus, unattended behavior, and option precedence. Apply
  platform-specific paths, toolchain defaults, and feature availability using
  the same rules in both frontends. Retire Autotools-only switches in both
  frontends at cutover.
- Let the CMake component graph resolve dependencies. Route interactive
  provisioning through the explicit dependency setup command before invoking
  CMake. Keep direct CMake configure and build offline. Exercise both installer
  handoffs, CLI/menu equivalence, and cross-tool separation against the new
  backend before retiring Autotools.
- Make `zinstall.sh` detect missing Git before cloning and offer to install it
  through the local distribution's package manager. After cloning, hand off to
  `zconfig.sh` and its dependency setup path. Check the complete prerequisite
  set for the selected build, including the compiler and its runtime, build
  tools, development headers and libraries, code generators, and tools and
  SDKs required by explicitly selected components and suites. Reuse this setup
  path when provisioning from an existing checkout.
  Setup checks for compatible user-local and system-wide installations before
  offering the scope choice for missing prerequisites. Install into shared
  user or system locations. Use npm or pnpm for zprove and pinned staging
  for release checks.
- Preview the system package list before the scope prompt. Selecting system-wide
  installation approves the package-manager operation.
  The `-g` and `--global` flags select that scope for all missing prerequisites.
  Linux attempts `sudo` for system-wide installation. Windows attempts the
  install with the privileges of the caller. Stop if the selected install
  fails and report the missing inputs. Without the global flag, unattended
  runs require installed dependencies and report missing inputs without prompts.
- Make `zinstall.ps1` runnable from the PowerShell supplied with Windows on a
  machine with no development tools installed. Before cloning, find a usable
  Git or bootstrap a pinned Git using PowerShell and Windows facilities. After
  cloning, hand off to `zconfig.ps1` and its dependency setup path to provision
  missing CMake, Ninja, the selected compiler, and required SDKs and tools for
  the selected components and suites. Set paths for the current invocation so
  the handoff can use the provisioned tools immediately. Use the same setup
  path when `zconfig.ps1` is invoked directly and provisioning is selected.
  Use WinGet first for standard Windows packages and upstream releases when
  WinGet is unavailable or the requested scope has no matching installer.
  Default to Clang on both platforms and let users select GCC. Both Windows
  compilers target x86-64 MinGW-w64 with UCRT.
- Use the recorded historical parity baseline and Git history for comparisons.
  Remove all tracked and generated Autotools files from the checkout, including
  `m4/`, `configure.ac`, `Makefile.am`, and the extensionless wrappers. CI,
  documentation, and source releases use CMake. The Linux Make commands
  launch CMake and Ninja. Windows uses PowerShell, CMake, and Ninja.

The source cutover is in `962edcb81`. The tracked-file and working-tree audits
found no Autotools inputs or generated artifacts after cleanup. Release
verification rejects legacy inputs, dependency directories, and build outputs.
Pinned third-party dependency recipes build their upstream sources in scratch
directories. The release workflow exercises the Z source archive with the
Autotools executables removed.

**Acceptance:** the pilot builds HTTP and its library closure without dependency
or unrelated tests. Editing a dependency source rebuilds the necessary library
and dependents automatically. Release → ASan HTTP tests → release needs no clean;
unchanged release artifacts are reused. Foundation configures without unrelated
TLS/database/GTK/fixture dependencies. Adding Go changes no consumer outputs.
Invalid selections fail clearly. Full migration preserves supported behavior and
installation contents before Autotools is retired.

### Keep test artifacts out of the source tree

- Rename `ZI_LOGDIR` to `Z_LOGDIR` when fixing the Autotools baseline. Define
  `Z_LOGDIR` as the framework-wide test artifact root, independent of Zi. Use
  it consistently across all modules and suite types, including test runners,
  child fixtures, and the C++, shell, Python, and Go residue helpers. The
  environment contract must work for modules that do not link Zi. Update
  existing consumers, tests, and documentation in the same change.
- Fix the Autotools baseline before using it for migration parity checks. The
  top-level `make test` already exports the old variable, but a test target invoked
  directly from a module or suite directory can bypass that export. Centralize
  artifact setup and apply it to every Make `test` entry point, including direct
  runs from module roots and their test, integration, and interop subdirectories.
- Give all test runners a single absolute, writable artifact root per build.
  Use the build tree's `logs` directory for out-of-source builds. For a legacy
  in-source build, use a build-specific directory under the system temporary
  directory. The runner creates the directory and sets `Z_LOGDIR` automatically
  for test processes and their fixtures. Fail clearly if the artifact directory
  cannot be prepared.
- Apply the same contract to CTest on Linux and Windows through shared test
  registration or a common launcher. Cover the full preset run and module or
  individual-test selection. Set test working directories and explicit paths
  for logs, generated fixture files, and other relative outputs so all default
  artifacts stay outside the source tree, including outputs that do not consult
  `Z_LOGDIR`. Preserve per-run isolation, cleanup on success, and the printed
  location of retained artifacts on failure.
- Update `docs/TESTING.md` with the automatic artifact location for each runner
  and instructions for finding retained failures.

## 3. Complete the installed SDK interface

**Files:** root/module `CMakeLists.txt`, `cmake/`, `zu/src/ZuLib.hh`,
`zgrpc/src/Zgrpc.pc.in`; proposed shared metadata templates under `packaging/`
and installed-consumer fixtures under `packaging/tests/`.

- Audit installed headers, generated configuration, shared libraries, tools,
  runtime data, and Windows import libraries/DLLs. Install everything required
  by public headers, including generated feature configuration where applicable.
- Supply version definitions to downstream compilation through one installed
  generated version header included by `ZuLib.hh`, with the build tree using
  the same generated definitions. Remove dependence on callers manually defining
  `Z_VMAJOR`, `Z_VMINOR`, and `Z_VPATCH`.
- Install one complete pkg-config file per public link library. Encode direct public
  dependencies in `Requires`/public flags and implementation-only link inputs in
  the appropriate private fields. Public inline code may require link inputs
  even when Z itself is shared: exercise `ZmDemangle` and TLS templates explicitly.
  Fix and generalize the existing `Zgrpc.pc.in` rather than copying its omissions.
- Export the actual library targets with install/export rules; generate
  `ZFrameworkConfig.cmake`, its version file, and imported targets such
  as `Z::http`. Implement required/optional component handling, transitive targets,
  dependency discovery, include paths, required language/features, and Windows
  runtime/import-library locations. Resolve paths relative to the installation
  where appropriate; never embed build-tree or staging-root paths.
- Export consumer requirements, not Z's internal optimization flags, warning
  suppressions, or export definitions. Verify GNU C++23 mode and any additional
  options actually required by the public headers on supported compilers.
- Support the intended interface:

  ```cmake
  find_package(ZFramework CONFIG REQUIRED COMPONENTS http)
  target_link_libraries(myapp PRIVATE Z::http)
  ```

- For Zpkt, install `ZpktLib.hh`, `Zpkt.hh`, `ZpktPlugin.hh` and `ZpktEnv.hh`
  as the public headers. Keep backend headers, convenience archives and test
  modules private. Link the external consumer to the core, then use its installed
  module path to initialize an Env for each selected backend. Check missing-module
  diagnostics. Inspect the core link interface for leaked backend dependencies.
- Build small external programs for every public link library using both
  pkg-config and CMake. Include representative inline/template calls and a
  runtime call; a program that only includes a header is insufficient.
- Run consumers with the source/build trees unavailable and only installed SDK
  paths/dependencies visible. Cover a nonstandard prefix, `lib`/`lib64`, staged
  installation, missing components, and relocation where supported. Check runtime
  loader resolution and reject leaked source, build, or `DESTDIR` paths.

**Acceptance:** each selected public link library compiles, links, and runs externally via
both metadata interfaces without manually supplied Z version macros or dependency
lists. Disabled libraries have no installed targets or metadata. Missing required
components produce useful diagnostics.

The foundation and telemetry consumer checks link each library directly through
both metadata interfaces. The Linux archive verifier checks the loader paths
of the resulting consumers against the relocated SDK. A negative check with
`LD_LIBRARY_PATH` pointing at an external Ze library verified that the gate
rejects an SDK shadowed at runtime.

## 4. Pin and package exceptional dependencies

**Files:** proposed `packaging/dependencies/`, dependency lock manifest,
`scripts/setup-deps`, Conan 2 recipes, `docs/DEPENDENCIES.md`, platform setup docs.

- Pin exact source revisions/archive checksums, patches, submodule revisions,
  build options and licenses for BFD/libiberty and for OpenSSL where the system
  package lacks the required provider. Lock selected vendor packet SDKs against
  their link probes. The documented setup targets OpenOnload 9.2.1.70 for SF
  and rdma-core v65.0 for MLX. Record the tested DPDK release and PMDs.
  Verify compiler and CPU requirements against the selected release baseline.
- Provide one explicit setup command with a caller-selected versioned prefix or
  package cache. Separate fetching from building so a populated cache supports
  offline rebuilds. Verify every downloaded input; ordinary configure/build
  commands must never bootstrap dependencies or access the network. Provide a
  PowerShell setup entry point on Windows that provisions the pinned standalone
  toolchain and matching UCRT dependency binaries into the selected prefix or
  cache. Provision GCC for the default preset and Clang when selected. Reuse
  suitable tools and verified cached inputs. Bootstrap with PowerShell and
  Windows facilities that are available before Git, the compiler, CMake, Ninja,
  or dependency managers are installed. Run Windows setup and the supported
  CMake workflow without installing MSYS2 or invoking a POSIX shell.
- Map ordinary Linux prerequisites to the detected distribution's package
  manager with package names and capability checks for the supported releases.
  Reuse suitable installed packages and record their versions in the release
  environment. Use the pinned dependency recipes where the distro lacks a
  suitable package. Keep production and optional fixture dependency locks/setup
  separate and provision optional suites only when explicitly selected.
- Adapt the existing BFD/SFrame DLL and import-library helper to PowerShell and
  the standalone toolchain as part of dependency setup. Include libiberty in
  SDK link validation because `ZmDemangle.hh` uses it in public inline code.
- Add Conan 2 recipes for Z and custom dependencies, mapping the component graph,
  options, compiler/runtime/architecture settings, and package metadata. Use
  CMake for Z and each dependency's appropriate upstream backend; add an installed
  consumer `test_package`.
  Validate recipe APIs against current official documentation during implementation.

**Acceptance:** setup from an empty cache verifies pinned inputs; subsequent
configure/build/package operations succeed with network access disabled. A changed
checksum fails setup. Recipe-built dependencies satisfy the actual symbol/provider
checks, and the Conan consumer compiles, links, and runs from its package cache.

## 5. Produce and validate a clean source distribution

**Files:** root/module `CMakeLists.txt`, `CMakePresets.json`, `cmake/`, generated
header rules, `zdb_pq/ext/`, release scripts, `LICENSE`, `ztls/src/engine/LICENSE.Apache-2.0`, documentation.

- Create `zof-<version>.tar.xz` with `VERSION`, CMake inputs and presets,
  `zinstall.sh`, `zconfig.sh`, `zinstall.ps1`, `zconfig.ps1`, build helpers,
  metadata templates, documentation, examples, optional tests/fixtures, and
  dependency manifests. State tested CMake/Ninja versions.
  Building the release must not require Git metadata or Autotools regeneration.
- Audit the old `EXTRA_DIST` lists as migration inputs, including disabled
  modules, then maintain a complete source-archive manifest/rule. Include all
  five backend source directories even when the archive builder disables their
  binaries. Include the embedded TLS engine, generator inputs and packet fixtures.
  Include the pinned pguint128 source, generator, fixtures and license so the
  PostgreSQL extensions can build from the archive offline. Exclude
  compiled artifacts, local caches, and test residue, including the PostgreSQL
  extension `.so`/`.bc` files; generate required outputs reproducibly from source.
- Replace the proposed `make distcheck` gate with an explicit pipeline: create
  archive, extract, make sources read-only, configure a separate build directory,
  build selected targets, run selected TAP-aware CTest suites, stage installation,
  and compile/run external consumers. CMake supplies no automatic equivalent of
  all Automake distribution checks.
- Verify build-tree cleanup and staged install contents. Check Debian package
  removal and Windows SDK ZIP removal separately. If direct-install removal is
  supported, provide a scoped install-manifest-based mechanism and test it
  explicitly.
- Run both consumer and contributor archive jobs. A consumer build with no tests
  selected is not unit-test coverage. Build each selected suite before CTest,
  and fail the gate if a required suite registers no tests.
- Ship the root MIT `LICENSE`, the upstream notices retained in the embedded
  TLS sources and `ztls/src/engine/LICENSE.Apache-2.0` for the applicable
  Fusion portions. Inventory redistribution terms for any bundled vendor SDK
  or runtime before publishing the corresponding package.

**Acceptance:** the archive builds offline without Git or Autotools in a fresh
environment with read-only sources and a separate build directory. The explicit
archive validation pipeline passes, including cleanup and external consumers.
`DESTDIR` contains the intended SDK without host writes or staging-path leaks.
Selected tests run and TAP failures fail CTest and the release job.

## 6. Publish platform SDK packages and contributor images

**Files:** `packaging/README.md`, `packaging/debian/`, `packaging/windows/`,
`packaging/arch/`, `packaging/redhat/`, `packaging/images/`, release scripts and
CI configuration for the chosen provider; `README.md`, `docs/BUILD.md`,
`docs/TESTING.md`, `docs/DEPENDENCIES.md`,
`mingw/README.md`.

- Organize package recipes by target under `packaging/`. Use `debian/` for
  Debian-family packages and `windows/` for Windows packages. Reserve `arch/`
  for Arch Linux `PKGBUILD` recipes and `redhat/` for Red Hat-family RPM specs.
  This phase implements Debian-family and Windows packages. Keep shared release
  scripts, dependency locks, and installed SDK consumers in `packaging/`.
- Build Debian-family runtime, development, and tool packages and bundle
  metapackages from the validated source tarball. Derive
  dependency relationships from the same component inventory. Include symbols
  or separate debug packages according to that distribution's conventions.
  Package each selected packet plugin with its runtime dependencies. Verify that
  installing the common SDK alone works on a host without vendor SDKs.
- Provide a pinned x64 Windows GCC/MinGW-w64 UCRT recipe for PowerShell, CMake,
  and Ninja. Check the DLLs, import libraries, public headers, and UTF-8 manifest
  object with the available toolchain. Confirm native installation and runtime
  search paths during clean-host qualification before publishing a Windows SDK.
- Build a versioned base contributor image containing the tested compiler and
  production dependencies; layer selected integration, interoperability, and
  benchmark tools on top. Pin base images by digest and record installed package
  versions. Use the same dependency recipes as SDK builds.
- Publish artifact checksums and a manifest containing the Z version, dependency
  revisions, enabled components, OS/architecture, CPU baseline, compiler/runtime,
  and image digests. Define artifact signing/provenance and retention alongside
  the chosen publishing service. Test artifacts before promoting a release tag.
- Rewrite onboarding around three paths: install SDK and link an external app;
  build the source release with selected components; enter a contributor image
  and explicitly build/run the required suites.
- Verify the README presents side-by-side source quick starts for Linux
  (`zinstall.sh` via `sh`) and Windows (`zinstall.ps1` via PowerShell), following
  the [llama.cpp quick-start example](https://github.com/ggml-org/llama.cpp#quick-start).
  Include a piped command and a direct link for each installer. Show how to run
  a downloaded script with custom arguments and how to run `./zconfig.sh` or
  `./zconfig.ps1` from an existing checkout. Explain how both installers
  provision missing dependencies, when Linux prompts before invoking `sudo`,
  and which CMake build and install commands follow configuration.

**Acceptance:** clean Debian-family and Windows hosts can install their SDKs
and run both external consumer examples. Debian packages uninstall cleanly,
and the Windows SDK can be removed by deleting its extracted directory. The
Debian packages, Windows SDK ZIP, and source archive report the same release
version. A fresh contributor image can build and test the selected components
without undocumented setup.

## Release verification and delivery order

The current work ends with implementation and CI qualification. Publishing
release packages or images and signing a release are outside the requested
delivery.

Land each numbered packaging step as a reviewable change. Split broad build-file
edits in Step 2 along the rebuild phases. Step 2 must prove selective rebuilds
and preset switching before completing the migration. Steps 1–3 deliver the first usable SDK;
steps 4–5 establish reproducible inputs and the source release; step 6 adds binary
distribution and development images. Licensing investigation can start in step 1,
but resolution is required before publication.

Automate these release gates using fresh directories and the actual tarball:

| Gate | Required evidence |
| --- | --- |
| Minimal consumer | Foundation succeeds without unrelated production or fixture dependencies |
| Dependency resolution | Individual modules and bundles resolve correctly; conflicts and missing inputs fail |
| Profile isolation | Installing optional tools cannot add consumer outputs; selected suites are explicit |
| Source onboarding | On each platform as it qualifies, verify that the documented installer hands off once to its configurator in the new checkout. Exercise piped and downloaded invocations, equivalent argument forms, help, and invalid input. Direct, menu-driven, and unattended configuration produce equivalent CMake selections for equivalent inputs. |
| Linux dependency bootstrap | Start `zinstall.sh` on the selected Linux distro with Git, the build toolchain, and required development libraries missing. Verify approved package installation through the distro manager and successful clone and configure. Select an optional component or suite with a missing prerequisite and verify that setup detects and provisions it. Repeat with consent declined, package installation unavailable, and unattended mode. Check that no unapproved `sudo` runs and that diagnostics identify what is missing and how to resume. |
| Windows tool bootstrap | Start `zinstall.ps1` with Windows PowerShell and Git, GCC, Clang, CMake, and Ninja unavailable. Verify that Git is provisioned before cloning and that the default Clang path provisions the tools and SDKs needed to finish configuration. Repeat with GCC explicitly selected. Select SQLite, PostgreSQL, and GTK with their SDKs missing, then verify SDK installation and native runtime loading. Check that GTK finds its installed settings schemas and image loaders. Run again with a fresh PATH and verify that compatible installed tools and SDKs are rediscovered. |
| Offline build | Configure/build/install never fetch after dependency setup |
| Installed SDK | Every public link library passes external pkg-config and CMake compile/link/run tests |
| Configuration switching | Release → ASan module tests → release reuses independent build trees without cleaning |
| Selective rebuilds | Module targets rebuild library dependencies automatically without their tests |
| Phased rebuild parity | Each enabled phase has recorded build and suite results for the selected configuration. Record optional skips and unsupported components separately. |
| Distribution | Archive extraction, read-only source, separate build tree, staged install, consumers, and cleanup pass |
| Package removal | Debian package removal and Windows SDK ZIP removal pass. Verify any direct-install removal mechanism. |
| Contributor checks | Unit TAP suites pass; TAP failures propagate through CTest; required suites cannot be empty |
| Test artifacts | Audit active test code, runners, fixtures, and instructions for the old `ZI_LOGDIR` spelling. With `Z_LOGDIR` unset in the caller, run top-level `make test` and `make itest` on Linux and exercise full, module-filtered, and single-test CTest runs on both platforms. Check passing and failing cases, including a module without a Zi link dependency, a child fixture, and a relative-path output. Verify automatic artifact placement, retained failure paths, and no new test artifacts anywhere in the source tree. Run the out-of-source checks against a read-only source tree. |
| Memory checks | Applicable suites pass Clang ASan/LSan and Valgrind leak checks per `docs/BUILD.md` |
| Optional features | PostgreSQL, SQLite, GTK, and selected external suites have dedicated jobs |
| PostgreSQL deployment | Stage both extensions with `DESTDIR` and run both PGXS regression suites against the installed packages. Run `CREATE EXTENSION uint` followed by `CREATE EXTENSION libz` in a fresh database, then run the ZdbPQ integration test against it. |
| Packet installation | Load each selected production plugin from the installed prefix with the build tree unavailable. Verify core-only installation and reject Linux packet selections on MinGW. |
| Packet integration | Exercise AFP/XDP on private veth fixtures and DPDK with its ring and pcap PMDs. Run SF/MLX software loops without NICs. Run physical-wire jobs on provisioned hardware. Skips for unavailable hardware count as passes and leave physical-wire coverage unexercised. A configured fixture failure fails qualification. |
| Linux SDK | Validate the initial Linux SDK using the available Linux host. Additional binary configurations require their own jobs. |
| Windows native smoke test | Use `ssh windows` to exercise PowerShell onboarding, the HTTP pilot, and the installed SDK consumer with a controlled tool and dependency environment. |
| Windows SDK qualification | Run the documented setup on clean x64 Windows without MSYS2. From PowerShell, configure, build, test, and install the HTTP pilot offline with standalone GCC/MinGW-w64 UCRT. Build and run a separate CMake consumer using only the installed SDK and its dependencies. Complete this gate before publishing Windows SDK binaries or marking the clean-machine workflow verified. |
| Publication | Names, versions, licenses/notices, checksums, dependency manifest, and compatibility labels agree |

Use preset-specific build trees and
`cmake --build --preset <preset> --target <target> -j8`, followed by the selected
CTest suite. Use a separate tree for each configuration.
Source-tree consumers do not count as installed-SDK proof.
Consult applicable module guidance before implementation changes, including
`zpkt/GUIDELINES.md`, `zutcp/GUIDELINES.md` and `zquic/GUIDELINES.md`.

The plan is complete when the gates above validate all three release artifacts
and the documented download-to-working-consumer path. Separate repositories,
independent module versions, permanent support for multiple implementation build
systems, and additional package-manager ecosystems are outside this first rollout.

The controlled Windows SSH host provisioned SQLite 3.54.1, PostgreSQL libpq
18.7, and GTK 3.24.52 from an empty cache and system-only PATH. The external
consumer loaded all three SDKs and exercised the GTK settings schema and SVG
loader. Native Clang 23.1.3 produced the x64 UTF-8 resource with `llvm-windres`
in a path with spaces, passed the Zu hash and UTF tests, and ran the installed
Zu consumer through CMake and pkg-config. The hosted Windows workflow exercises
the release candidate and retains the verified GCC SDK ZIP and checksum.

Normal configuration should reuse compatible user and system installations
before provisioning missing prerequisites. The controlled Windows host also
passed offline mixed-SDK setup with preinstalled foundation packages and with
libpng and Pixman discovered via `PKG_CONFIG_PATH`. A separate CMake consumer
linked and ran with the mixed GTK SDK and exercised its schemas and SVG loader.

The Linux contributor image now includes GNU Make. The archive qualification
runs the production and test entry points against a read-only source mount,
with spaces in the source and build paths and `Z_LOGDIR` unset. Locally, the
production build created no test binaries, repeated plain `make` reused it,
and `make test` passed all 137 foundation unit tests. Five HTTP parser and boundary
tests passed Valgrind Memcheck with zero reported errors.

The Linux installer release job uses the installer from the verified archive
and a shallow clone of the candidate commit. A local run on the pinned
minimal Ubuntu image verified approved APT provisioning, a piped checkout
with SQLite selected, and a downloaded unattended checkout that reused those
prerequisites. Declined and unattended runs left the sudo audit log empty.
An approved run with networking disabled reported the failed APT refresh.

The Windows SSH verification found Git through the per-user Git for Windows
registration with an unusable entry on `PATH`. A fresh checkout configured
without provisioning any dependency files. A separate checkout verified that
the installer could still provision Git from the pinned archive when no Git
installation was available.
The Windows installer verifier also configured a shallow checkout with
explicit `--compiler=gcc`, reusing the MinGW-w64 UCRT `g++` delivered with
the Clang bundle and selecting the `mingw-release` build directory.
Hosted Windows runs passed the GCC HTTP source and relocated SDK tests, but
the optional SDK fixture hid the runner's CMake when it redirected Program
Files. Commit `bea8ba956` keeps the previously qualified tools on `PATH`
during the optional SDK steps. Both optional SDK consumers and the partial
foundation reuse step passed when run directly on the Windows SSH host.
The native Clang step also passed both selected Zu tests and both installed
Zu consumers on that host. The hosted run for `bea8ba956` produced a matching
source checksum and its read-only extraction contained the committed build
and installer changes.
The exact source artifact from run 46347125106 configured in three fresh
build directories on both Linux and Windows. Console menu selection, direct
CLI arguments in spaced form, and unattended arguments in assignment form
produced identical Clang Release settings for foundation plus SQLite on
each host. Linux used a read-only source tree.

The read-only Linux `make itest` run passed the 137 foundation unit tests,
seven Zi integration tests, and the independent Zv TOML interoperability
test. Module-directed Make runs and a single-test CTest run also passed.
An instrumented Ninja graph with 20 lightweight jobs measured eight concurrent
jobs through the default top-level Make wrapper, one with `-j1`, and three with
`-j3`. The wrapper discarded a conflicting `CMAKE_BUILD_PARALLEL_LEVEL`.
With `Z_LOGDIR` unset, a deliberate TAP failure through the real Make,
CMake, CTest, and zprove entry points stopped before both the next test and
the next module suite. The child fixture and TAP archive stayed under the
build directory's `logs` directory. A passing run reached both suites and
removed its own working directory.
On the Windows SSH host, the standalone TAP residue fixture passed from
the checksum-verified `d01fdcba4` source archive. It covered child outputs,
default log-root cleanup after a pass, and failure retention under an explicit
log root. The extracted source inventory stayed unchanged.
In the WinGet Clang Zu build, unrestricted CTest and the Zu label each passed
all 42 tests. `ZuUTFTest` also passed by name. These runs used the default log
root and left the extracted source and successful test work directories clean.
The source archive and repacked Debian runtime packages contain the original
Mersenne Twister terms and the TLS attribution and license texts. The TLS
notice records that Ztls originated in picotls and was extensively rewritten
for Z.
Hosted run 46337820680 passed the Debian SDK's offline install, external
consumers, AF_PACKET loading, and package removal. An independent audit of
the 35 downloaded `.deb` and `.ddeb` archives verified their checksums,
package names and versions, manifest source digest, and the retained Zm and
Ztls notices against the exact source archive.

The staged PostgreSQL qualification passed six `uint` regressions and five
`libz` regressions, created both extensions in a fresh database, and passed
the three ZdbPQ integration tests. The DPDK private software run passed the
packet, wake, loop, and interface fixtures using the ring PMD.
The persistent Zdf integration test passed when rerun with the SQLite
plugin from the existing storage build. Its relative database path stayed
in the TAP working directory and was cleaned up after the run.

The offline HTTP sanitizer run passed all 27 unit tests under Clang ASan
and LSan, then confirmed that the separate GCC release build needed no work.
The D-Bus and TLS integration report recorded seven passing tests. The two
QUIC queue integration tests passed with the native UDP fixture enabled.
The independent Go gRPC peers passed over both HTTP/2 and HTTP/3, and the
REST endpoint and reference matrix each passed.
The FlatBuffers digest check passed with the current generator. Comparing the
old and new outputs byte for byte showed that only the public include paths
changed. Commit `89616d90c` updates the two affected header digests.
The existing GCC canonical Protobuf peer, linked to libprotobuf 25.3, passed
all 27 TAP checks when rerun with the current zprove launcher. The Go peer
also has a passing CTest report.

The optional Zdf runtime package carries the GNU GPL text, the GCC Runtime
Library Exception, and the retained order-statistics tree notice. The Debian
package and source archive were checked byte for byte against those inputs.
The Conan package built from the source archive with remotes disabled and
ran its installed Zu/Zm consumer. Its license directory contained the exact
Mersenne Twister notice from the selected Zm component.

The source archive from GitHub run 46335343561 passed its SHA-256 check on
the Windows SSH host. The default WinGet Clang UCRT selection built Zu and
passed all 42 Zu unit tests with `Z_LOGDIR` unset. Separate applications
linked and ran against the installed SDK through CMake and pkg-config.
The build and tests left the extracted source inventory unchanged.
The `clang-release` preset also configured successfully with installed
Clang on Linux and Windows.

GitHub run 46335730840 passed the minimal Ubuntu installer job after APT
package configuration was made noninteractive following approval. Piped
and downloaded installers both configured Clang Release. The Phase 20
dashboard component now configures with a production-only target graph and
registers its mapped GTK, OAuth and live transport suites when selected.
The serial Phase 19 and 20 runtime checks follow telemetry qualification.
The two Linux qualification jobs use a 16 GiB memory cap and one compiler
job at a time. The daemon admin source compiled under the new cap after
exhausting the previous 8 GiB cap. The resumed build uses temporary reduced
optimization and debug flags for that source in its qualification tree.
The separate `zumd.cc` translation unit completed at the normal Release
settings under the 16 GiB cap. The telemetry service's peak reached 11.0 GiB
before the build moved on to the Ztc unit binaries.
Phase 17 passed all 15 Ztc tests with `Z_LOGDIR` unset. The run covered nine
unit tests, five integration tests including the agent, routing, and cluster
fixtures, and one independent message interoperability test. The same build
tree then proceeded to the Phase 18 Zum suites.
Phase 18 passed all 41 tests with `Z_LOGDIR` unset, including 28 Zum unit
tests and 13 integration fixtures. The same Linux build tree proceeded to
the serial GTK and dashboard checks.
The optional `zi-examples` target built all five examples on WinGet Clang
UCRT. The TCP example exposed a Windows-only shutdown stall after all
connections had closed. GDB found one pending accept with the Rx worker
asleep. Commit `cbb176cf7` pairs the initial IOCP wake with an Rx poll. The
focused regression timed out with the old code and passed in 0.39 seconds
with the repair. The TCP and UDP loopback pairs and logging example passed
afterward. A native Winsock probe traced three other loop-suite failures to
ignored IPv4 TOS sends, rejected IPv6 traffic-class sends, and the Windows
IPv6-only socket default. Commit `643ef47b0` uses Winsock ECN controls and
enables dual-stack reception on IPv6 wildcard UDP sockets. The complete
Windows loop and shutdown suites pass with the repair. Outgoing DSCP remains
controlled by Windows QoS policy.

The Windows SSH host configured the dashboard using WinGet Clang UCRT and
the pinned GTK and crypto SDK fixtures. A Ninja dry run traversed the graph
through the dashboard executable link. Linux Clang and GCC also configured
the dashboard and registered the three selected suites.
The real Windows build found out-of-range relocations when GNU `ld` linked
the Clang-built HTTP DLL. Linking the existing objects with LLVM LLD passed.
Commit `2763ea1dc` selects LLD for Windows Clang builds of Zhttp. The full
generated Linux GCC and Clang command lists for Zhttp were byte-identical
before and after that change.
The dashboard uses `ZDASH_DATADIR` on both platforms so the build definition
does not collide with the Windows SDK's `DATADIR` enum. The Linux GCC and
Clang dashboard command lists changed only by that macro name.
The Windows Clang dashboard executable compiled and linked after the macro
change. The full production graph installed successfully, including the
dashboard executable and its Glade resource. The test module header stayed
in the source tree. The staged executable printed its usage and exited
successfully. Separate Clang
applications compiled, linked, and ran against the staged HTTP SDK through
CMake and pkg-config without referencing the framework build tree.
With SQLite disabled, the generated dashboard `make itest` selection kept
the production executable and unit suite and omitted the integration targets.
Explicit dashboard integration selection failed configuration with the
disabled SQLite dependency named in the diagnostic.
Phase 19 passed the two Zgtk tests. Phase 20 passed the dashboard unit,
OAuth, and live transport tests with `Z_LOGDIR` unset. Commit `f3c0f352d`
contains the migrated dashboard build and fixtures. Hosted run 46347125106
qualifies that commit, including the Windows Zi loop and shutdown tests.
The Linux Zi example run built all five programs and passed the TCP and UDP
loopback pairs and logging smoke test in a separate working directory.
The Linux dashboard build produced `zof-dash-tools` and its `.ddeb` debug
symbols package. The binary and Glade file installed in their Debian paths.
The installed dashboard printed its usage using the separately staged runtime
libraries, with no dependencies resolving into the build tree.

The reproducible source archive from run 46347125106 configured three fresh
build trees on each platform. The menu, spaced command-line arguments, and
unattended assignment arguments selected the same Clang Release build with
foundation and SQLite. The Linux source tree was read-only. That archive is
also the input to the native Linux Clang Release qualification for Phases
17–20, with the default compiler flags and a 16 GiB build memory limit.

Hosted run 46337820680 exposed an account lookup failure in the contributor
image. The private D-Bus fixture cannot start under runner UID 1001 when the
image has no matching account. Commit `72c7864b0` runs that offline check as
the image's unprivileged `nobody` account. The Vault fixture also needs
`gdbus` to wait for GNOME Keyring. Commit `478614b03` adds it to suite setup
and to the fixture image. An offline container reproduced the UID failure,
detected the missing executable, and then passed the D-Bus client, D-Bus
interoperability, Vault integration, and GNOME Keyring tests with both
repairs. Hosted run 46350526281 qualifies the repaired source and images.

The Windows job in run 46342496311 passed the standalone GCC HTTP SDK,
PowerShell installer handoffs, optional SDK installation and runtime checks,
partial SDK reuse, and the native Clang Zu checks on the hosted runner. Its
downloaded Windows ZIP matched the source archive digest and dependency lock.
The archive audit verified the notices, UTF-8 resource, and import libraries
for all ten packaged DLLs.

The dashboard candidate in run 46347125106 also passed the complete hosted
Windows job. Its standalone GCC build passed `ZiMxLoopTest` and the new
`ZiMxStopTest`, and the downloaded SDK ZIP passed the same archive audit.
That run's clean Debian container installed and removed the SDK. All 35
downloaded `.deb` and `.ddeb` files matched the manifest, source digest,
package versions, and retained notice files. Its contributor-image job
still used the unregistered runner UID, which the next candidate fixes.

The default Clang Release build from that source archive completed the 267
steps required by the telemetry, identity, and dashboard production targets.
With `Z_LOGDIR` unset, all 61 selected tests passed across
Phases 17–20: 15 Ztc, 41 Zum, two Zgtk, and three Zdash. The serial build
peaked at 6.3 GiB within the 16 GiB cap. Run 46350526281's Debian SDK also
passed the clean install/removal job and the separate 35-archive audit.

The default Clang Release tree also built the remaining installed tools and
libraries. Relocated SDK consumers passed through CMake and pkg-config for
GTK, Ztc, ZtcApp, Zum, Zfb, Zrest, Zws, and the SQLite inspector. The
foundation, network, and HTTP consumers passed in both modes as well.
Commit `92def9118` makes the source-archive verifier put the relocated SDK's
`bin` directory first on its fixture PATH. The FlatBuffers consumer then used
the installed `zflatc` in both builds.

The repaired contributor-image candidate in run 46350526281 passed the
hosted Windows SDK job. Its independently downloaded ZIP and 35 Debian
archives matched the qualified source and package metadata. Run 46359020719
qualifies commit `92def9118`. Its hosted source archive is byte-identical to
the archive reproduced locally from the same commit.

Run 46350526281 passed the D-Bus and Vault suites. Its remaining HTTP/3
smoke failure reproduced in Ubuntu with `--network none` and the image's
unprivileged user. The resolver returned `::1` for `localhost` first, while
the fixture server listened on IPv4. Commit `961764b8f` points the HTTP/3
multi-file test at the IPv4 loopback. The HQ hostname test still exercises
resolver lookup. The original smoke failed the same case with the same
runtime libraries. All 11 cases passed three times after the change in
the offline container. Hosted run 46363392753 qualifies this revision.

The remaining REST, native QUIC, and Go gRPC suites each passed in the
offline Ubuntu container as its unprivileged user with previously built
fixture executables. The hosted 46363392753 source archive matches the
local archive byte for byte. The clean Debian install and removal passed,
and the independent audit verified all 35 Debian packages from that run.
The same run passed the complete hosted Windows job. The ZIP matched the
source archive and dependency locks, and retained the notices, UTF-8
resource, and import libraries for all ten DLLs.

Hosted run 46363392753 passed the full contributor suite, including the
HTTP/3 smoke test, REST matrix, native UDP queue fixture, and both Go gRPC
peers. The two exported images passed the separate offline load and source
digest checks. A downloaded-artifact audit also verified the image
configuration digests, archive names, and package inventories against the
same source archive.

The hosted optional SDK job passed for 46363392753. The staged PostgreSQL
extensions passed six `uint` and five `libz` regressions and both extensions
were created in a fresh database. The PostgreSQL integration, SQLite
integration, GTK value, and GTK startup checks all passed offline.
The hosted FIX job passed all 14 native tests and all nine QuickFIX
interoperability tests from the same candidate.
The HTTP sanitizer job passed all 27 tests under Clang ASan/LSan and verified
that the separate GCC Release graph had no work to redo after switching
presets. All eight CI qualification jobs passed on `961764b8f`. The separate
publication preparation was canceled and the temporary tag was removed.
