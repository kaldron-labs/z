# MinGW support files

## PowerShell and CMake

Use `./zconfig.ps1` for normal development. It checks `PATH` and the user and
system program directories for compatible native tools. It uses installed
SDKs visible through pkg-config or `CMAKE_PREFIX_PATH`. Setup defaults
to `--scope local` and installs missing dependencies under the checkout's
`deps/` directory. For packages available through WinGet, select `--scope user`
or `--scope system` to install with WinGet. Clang is the
default and `--compiler gcc` selects GCC. Both use MinGW-w64 UCRT. Setup checks
the compiler bundle’s CMake for a known WinLibs patch that breaks SDK paths
containing spaces. Kitware CMake supports those paths. Setup fills missing
foundation packages individually when
the other packages are already installed. The PostgreSQL client can reuse the
matching OpenSSL DLLs on `PATH`. A partial GTK SDK can reuse matching UCRT
libraries such as libpng and Pixman. Setup verifies their DLLs, headers and
libraries against the pinned archive before using the installed files. GTK's
settings schemas, image loaders and MIME database are initialized together.

`zinstall.ps1` also checks the Git for Windows user and machine installer
registrations before provisioning portable Git.

From the repository root, run the dependency setup in the PowerShell session
that will run CMake to provision a pinned toolchain and SDK for release checks.

```powershell
$fixture = Join-Path $env:TEMP 'zof-release-fixture'
./scripts/setup-windows-tools.ps1 -Cache $fixture -FixtureInstallRoot (Join-Path $fixture tools) `
    -Tools cmake,ninja,gcc -Foundation
cmake --preset mingw-release
cmake --build --preset mingw-release
```

Release setup verifies the pinned Windows archives and adds the staged tool
and SDK paths to the current session. Add `-Offline` to reuse the fixture.
Use `-TLS` to provision OpenSSL for the TLS, QUIC and HTTP components.
Use `-Brotli` with `-DZ_TLS_BROTLI=ON` to enable TLS certificate compression.
Alternatively, pass the intended build selection to setup. For example,
`-Components http -TestModules zhttp` provisions the HTTP closure, Node.js,
and the locked zprove TAP runner. `-Components sqlite` provisions the SQLite
SDK for the store and inspection extension. `-Components db_pq` provisions the
PostgreSQL client SDK and its DLLs. For PostgreSQL integration tests, supply the
test server connection using `ZDB_CONNECT`. `-Components gtk` provisions GTK 3
and its image loaders, MIME database, and settings schemas.

The SDK uses native UCRT packages from the MSYS2 package repository and a
standalone WinLibs compiler. `mingw_bfd_dll.ps1` generates the BFD and SFrame
DLLs and matching import libraries from the pinned Binutils archives. The
PowerShell workflow requires neither an MSYS2 installation nor an MSYS2 shell.
The GCC setup adjusts WinLibs' default manifest lookup for paths that
contain spaces and preserves that executable manifest.

To use GNU-mode Clang, configure a separate build directory from the repository
root. The Windows foundation build and Zu suite were verified with WinLibs
Clang 23.1.3 and MinGW-w64 UCRT 14.0.0. The pinned Clang bundle includes
`llvm-windres`, which CMake uses to compile the UTF-8 manifest on Windows.

```powershell
./zconfig.ps1 --compiler clang --components foundation --test-modules zu --build-dir ../z-clang
cmake --build ../z-clang --target zu-unit-tests --parallel 1
ctest --test-dir ../z-clang -L '^zu-unit$' --no-tests=error --output-on-failure
```

See [Windows SDK packages](../packaging/windows/README.md) for the ZIP recipe.
