# MinGW support files

## PowerShell and CMake

From the repository root, run the dependency setup in the PowerShell session
that will run CMake.

```powershell
./scripts/setup-windows-tools.ps1 -Cache "$env:LOCALAPPDATA/ZFramework/cache" -Foundation
cmake --preset mingw-release
cmake --build --preset mingw-release
```

Setup verifies the pinned Windows archives and adds the tool and SDK paths to
the current session. Add `-Offline` to reuse a populated cache.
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
The GCC setup adjusts WinLibs' default manifest lookup for cache paths that
contain spaces and preserves that executable manifest.

To use GNU-mode Clang, configure a separate build directory from the repository
root. The Windows foundation build and Zu suite were verified with WinLibs
Clang 23.1.3 and MinGW-w64 UCRT 14.0.0.

```powershell
./zconfig.ps1 --compiler clang --components foundation --test-modules zu --build-dir ../z-clang
cmake --build ../z-clang --target zu-unit-tests --parallel 1
ctest --test-dir ../z-clang -L '^zu-unit$' --no-tests=error --output-on-failure
```

See [Windows SDK packages](../packaging/windows/README.md) for the ZIP recipe.

## Autotools baseline

MSYS2/Mingw64 ships `libbfd.a` and related headers through the
`mingw-w64-x86_64-binutils` package, but it does not provide `libbfd.dll`.
Z uses BFD for backtracing, so `mingw_bfd_dll.sh` builds local DLLs and import
libraries from the static MinGW archives:

- `/mingw64/bin/libsframe.dll`
- `/mingw64/lib/libsframe.dll.a`
- `/mingw64/bin/libbfd.dll`
- `/mingw64/lib/libbfd.dll.a`

The script must be run from the MSYS2 `MINGW64` shell. It asserts the x86_64
Mingw64 environment before doing any work, installs
`mingw-w64-x86_64-binutils` if `libbfd.a` is missing, and uses the `.def` files
from this directory regardless of the current working directory.

Usage:

```sh
/path/to/z/mingw/mingw_bfd_dll.sh
```

From the repository root:

```sh
./mingw/mingw_bfd_dll.sh
```

The script is idempotent. Re-running it leaves current DLLs/import libraries in
place and rebuilds only when an output is missing or older than its static
archive or `.def` input.
