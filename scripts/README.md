# Repository scripts

Run the examples from the repository root unless a different directory is
specified. For normal configuration, start with [zconfig.sh](../zconfig.sh)
on Linux or [zconfig.ps1](../zconfig.ps1) on Windows. The
[build guide](../docs/build.md) and [dependency guide](../docs/dependencies.md)
describe how to select components and suites.
Follow the [Node.js scripting guidelines](../docs/node.md) when adding or
maintaining repository scripts.
Run `pnpm --dir tools/zverify lint` and `pnpm --dir tools/zverify test` after
installing the locked development dependencies described in that guide.

## Dependency setup

| Script | Usage and behavior |
| --- | --- |
| [setup-deps](setup-deps) | Checks native Linux prerequisites for a CMake selection. For example, run `scripts/setup-deps -DZ_COMPONENTS=http`. Add `--compiler gcc` to check GCC or `--scope local\|user\|system` to install missing prerequisites. Local installs use `deps/`, user distribution packages use `$HOME/.local`, and system distribution packages use the host package manager through `sudo`. Use `--help` for the supported options. |
| [setup-linux-sources](setup-linux-sources) | Implements `scripts/setup-deps fetch --cache CACHE NAME...` and `scripts/setup-deps build --cache CACHE --prefix PREFIX [--jobs N] NAME...`. Fetch downloads and verifies the archives. Build verifies and compiles the cached sources, then installs into the supplied prefix. See [linux-source.lock](../packaging/dependencies/linux-source.lock) for supported names and pins. |
| [install-user-packages.sh](install-user-packages.sh) | Used by Linux setup as `sh scripts/install-user-packages.sh PREFIX SPEC...`. Installs conda-forge packages with Micromamba into `PREFIX/pkg` or an existing `PREFIX/.packages` environment and links files into the parent prefix's conventional directories. Can download Micromamba if it is missing. |
| [linux-family](linux-family) | Run `scripts/linux-family` to print the Linux distribution family inferred from `ID` and `ID_LIKE` in `os-release`. Recognizes `debian`, `redhat`, `arch`, and `suse`. Set `Z_SETUP_OS_RELEASE` to use a different file. Dependency setup and packaging call this helper. |
| [user-dependencies.sh](user-dependencies.sh) | Sourced by the Linux configuration, Make, and dependency setup scripts after they set `source_root`. Its functions expose checkout and user dependency prefixes through `PATH` and `CMAKE_PREFIX_PATH`, select a Python environment, and choose a pkg-config executable. |
| [setup-python-packages.py](setup-python-packages.py) | Run `python3 scripts/setup-python-packages.py [--scope SCOPE] cryptography` to install the dependency for `zumdrekey` in a virtual environment and print its interpreter path. Local installation uses `deps/python`. User and system installation prefer a user-owned environment on `PATH` and fall back to `deps/python`. Use `--select` to look up an existing interpreter without installing packages. |
| [setup-windows-tools.ps1](setup-windows-tools.ps1) | Provisions native Windows build tools and SDKs and updates the current PowerShell session's environment. Normally called by `zconfig.ps1`. For direct use, pass `-Cache DIRECTORY` and optionally `-Tools`, a build selection, or `-FixtureInstallRoot` for a staged fixture. The [MinGW guide](../mingw/README.md#powershell-and-cmake) shows release and offline invocations. |
| [install-zprove](install-zprove) | Run `scripts/install-zprove` on Linux or [install-zprove.ps1](install-zprove.ps1) on Windows to install the locked zprove release in a cache and print the CLI path for `ZPROVE_JS`. The locked setup requires Node.js 22.12 or later and prefers pnpm, with npm as a fallback. Use `--cache DIR` or `ZPROVE_CACHE` to set the cache, `--offline` to use cached packages, and `--path` to print the expected path without installing or checking it. `--find` looks for an existing runner. `--scope local\|user\|system` can also install a missing runner with pnpm or npm. See [Testing Z](../docs/testing.md#build-and-run). |

## Build, test, and package

Use the [top-level Makefile](../Makefile) to invoke these helpers. Set
`Z_BUILD_DIR` to select an existing CMake Ninja build explicitly. Otherwise,
Make uses the build recorded by `zconfig` in `build/.z-build-dir`, the
configured `build/clang-release`, or the sole eligible build under `build/`.

| Script | Make entry point and behavior |
| --- | --- |
| [cmake-make](cmake-make) | Handles `make`, `make test`, and `make itest` by reconfiguring and building the selected tree. Test modes build and run the selected suites with zprove or CTest. Parallel builds use the GNU Make FIFO jobserver and require Ninja 1.13 or newer. Use `make -j1` for a serial invocation. This script also dispatches cleanup and packaging. |
| [clean-build](clean-build) | `make clean` removes compilation intermediates, Ninja logs and dependency records, test logs, and selected fixture intermediates from the native build. It preserves linked binaries, generated SDK files, and CMake configuration. |
| [make-pkg](make-pkg) | `make pkg` builds native Debian, Arch, or Red Hat packages for the selected production components. It configures a separate Release build under the selected build's `pkg/<family>/` directory and publishes artifacts to the checkout's `packages/` directory. See [Packaging Z](../packaging/README.md) for tool requirements. |

For fixture authors, [test residue helpers](../zi/itest/README.md) explains the
Node.js cleanup API and the standalone CTest residue check.

## Local dashboard

[`zdash-local`](zdash-local) starts `zumd` with SQLite, `ztchub`, `ztcagent`,
and `zdash` from a Linux CMake build. It creates fresh credentials, signs in
without opening a browser, and displays live telemetry from the local `zumd`.
All listeners use loopback addresses and dynamically selected ports. The
telemetry publisher's alert archive is disabled. The dashboard reads your
usual GTK theme settings while keeping its credentials and runtime data in
the temporary run directory.

Configure the build with the `dash;telemetry;identity;db_sl` components, then
build the required targets. The launcher accepts any CMake build type.

```sh
./zconfig.sh --non-interactive --build debug --components 'dash;telemetry;identity;db_sl'
cmake --build build/clang-debug --target zumd ztchub ztcagent zdash ZdbSL
scripts/zdash-local build/clang-debug
```

Rebuild these targets together after updating the checkout so the executables
and their shared libraries use the same ABI.

Without a path, the launcher uses `Z_BUILD_DIR`, the current directory if it is
a CMake build, or the build recorded by `zconfig`. It needs Node.js, OpenSSL and
`prlimit` on `PATH`, and a graphical session. For headless smoke checks, use
`GDK_BACKEND=x11 xvfb-run -a scripts/zdash-local BUILD_DIR`.

Close the dashboard window or press Ctrl+C to stop the stack. The launcher
removes the database, vaults, certificates, logs, and telemetry data from
`/dev/shm` on shutdown or startup failure.

## QUIC interoperability

The [zhttp interoperability guide](../zhttp/interop/README.md#docker-image-lifecycle)
covers image staging, Docker smoke tests, and upstream runner setup. Each
`qir-*` script supports `--help`.

| Script | Usage and behavior |
| --- | --- |
| [qir-build-image](qir-build-image) | `scripts/qir-build-image --tag TAG` builds and stages the local endpoint with CMake, then builds a Docker image. Use `--root DIR` for an existing staged root containing the executable endpoint, its entrypoint, and libraries under `usr/local/`. The default CMake build directory is `build/qir`. The install prefix must be `/usr/local`. Use `--allow-dirty` to build from a dirty checkout or `--platform` and `--push` for Docker Buildx. |
| [qir-run-local](qir-run-local) | `scripts/qir-run-local --image TAG` acquires the pinned upstream runner and runs the local implementation as client and server. Supply `--runner PATH` for an existing checkout, `--runner-cache DIR` to select the runner cache, or `--offline` to reuse it. Use `--peers` and `--tests` to narrow the matrix and `--out DIR` to set the results directory. Runs temporarily register the image, collect artifacts, and write `report.md`. |
| [qir-acquire](qir-acquire) | Stages a private checkout from the pinned runner cache. The [PowerShell wrapper](qir-acquire.ps1) accepts the same arguments on Windows. |
| [qir-collect-results](qir-collect-results) | `scripts/qir-collect-results --runner PATH --out DIR [--name NAME]` copies runner logs and results to `DIR/NAME`, replacing corresponding artifact directories there. The name defaults to a UTC timestamp. Optional `--stdout`, `--stderr`, and `--status` inputs capture run details. |
| [qir-report](qir-report) | `scripts/qir-report --in DIR --out REPORT.md` reads collected run metadata and testcase JSON and replaces the output file with a Markdown matrix and failure artifact paths. Run [qir-report.ps1](qir-report.ps1) with the same arguments on Windows. |
| [qir-upload-image](qir-upload-image) | `scripts/qir-upload-image --source SOURCE_TAG --target TARGET_TAG` retags a validated local image and pushes it to the target registry. Authenticate with `docker login` first. |

`qir-run-local` clears the selected runner's previous log and result
directories unless `--keep-logs` is set. The pinned checkout writes logs
directly under the corresponding run directory. `--dry-run` writes planned
commands and reports without downloading the runner or starting Docker
containers. Regular runs clean up their own Compose project.

The local runner uses [qir-data](qir-data) for temporary stack registration
and testcase result checks. The `--python` option selects the interpreter
for the upstream runner. [qir-probes](qir-probes) checks preferred-address
captures from the pinned revision.

For the Go and .NET HTTP/2 and HTTP/3 launchers, see the
[gRPC interoperability guide](../zgrpc/interop/README.md).
For FIX process fixtures and benchmark reporting, see the
[FIX interoperability guide](../zfix/interop/README.md) and
[FIX benchmark guide](../zfix/bench/README.md).

## Other utilities

| Script | Usage and behavior |
| --- | --- |
| [gtags-hook](gtags-hook) | From the repository root, `scripts/gtags-hook` prints source, header, and schema paths for GNU Global. It skips symlinked files and the `build` and `review_context` directories. [gtags.conf](../gtags.conf) redirects the hook's output to `gtags.files`. |
| [toml-to-json](toml-to-json) | `scripts/toml-to-json INPUT.toml` writes JSON to standard output. On Windows, use [toml-to-json.ps1](toml-to-json.ps1). Install the locked parser with `pnpm --dir scripts/toml install --frozen-lockfile --ignore-scripts` or `npm --prefix scripts/toml ci --ignore-scripts`. Dates and times become ISO 8601 strings, and integers retain all digits. |

## Release and package verification

These commands live under [Packaging Z](../packaging/README.md). Run
`pnpm --dir packaging install --frozen-lockfile --ignore-scripts` before using
the source archive tools. npm users can use
`npm --prefix packaging ci --ignore-scripts`.

| Script | Usage and behavior |
| --- | --- |
| [source-archive](../packaging/source-archive) | `packaging/source-archive OUTPUT_DIR [--revision REF]` creates a reproducible archive from the selected Git commit and its pinned PostgreSQL extension submodule. Requires Node.js 22.12 or later and `xz`. |
| [verify-source-archive](../packaging/verify-source-archive) | `packaging/verify-source-archive ARCHIVE` builds read-only sources, relocates the installed SDK, and tests CMake and pkg-config consumers. Use `--suite ROLE:MODULE` to qualify a suite. Run as a regular Linux user with `xmllint` available for suite reports. |
| [release-manifest](../packaging/release-manifest) | `packaging/release-manifest --help` shows how to write release metadata and SHA-256 checksums for staged artifacts. Use [release-manifest.ps1](../packaging/release-manifest.ps1) on Windows. |
| [verify-installer](../packaging/debian/verify-installer) | `packaging/debian/verify-installer IMAGE INPUT_DIRECTORY` checks the Linux installer’s prompts, cancellation, failure, and approval paths inside Docker. The input directory contains `zinstall.sh` and a bare `repository.git`. Run on Linux with Node.js and util-linux `script`. |
| [verify-pgxs](../packaging/verify-pgxs) | `packaging/verify-pgxs BUILD_DIRECTORY` tests the staged PostgreSQL extensions using a private local server. Node.js and `xmllint` check that integration tests ran without skips. |

## Shared configuration inputs

Both configuration launchers read [zconfig-help.txt](zconfig-help.txt) for
command-line help, [zconfig-components.txt](zconfig-components.txt) for the
interactive component menu, and [zconfig-profiles.txt](zconfig-profiles.txt)
for the profile menu. The [directory contract](EGM.md) records implementation
details and verification entry points.
