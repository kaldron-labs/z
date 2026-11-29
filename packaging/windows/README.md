# Windows SDK packages

The x64 Windows SDK recipe produces a ZIP containing the selected Z DLLs,
MinGW-w64 import libraries, public headers, build metadata, and the UTF-8
manifest object. The native UCRT dependency cache supplies the matching
toolchain and third-party libraries. The ZIP ships the Z files and records the
dependency locks in its manifest.

Extract the source release. Provision its pinned Windows toolchain and SDKs
from PowerShell. After the cache is populated, use the same selection in an
offline session.

```powershell
$cache = "$env:LOCALAPPDATA/Z/dependencies"
./scripts/setup-windows-tools.ps1 -Cache $cache -Tools cmake,ninja,gcc -Components http -TestModules zhttp
```

```powershell
./scripts/setup-windows-tools.ps1 -Cache $cache -Tools cmake,ninja,gcc -Components http -TestModules zhttp -Offline
cmake --preset mingw-release -DZ_COMPONENTS=http -DZ_TEST_MODULES=zhttp
cmake --build --preset mingw-release --parallel 1
cmake --build --preset mingw-release --parallel 1 --target zhttp-unit-tests
ctest --preset mingw-release -L '^zhttp-unit$' --output-on-failure
./packaging/windows/package-sdk.ps1 -BuildDirectory "../$(Split-Path -Leaf $PWD)-build/mingw-release" `
    -OutputDirectory ../release
```

Provision the matching dependency cache in the consumer session. Extract the
ZIP into the installation directory, add its `bin` directory to `PATH`, and
point CMake at the installation with `CMAKE_PREFIX_PATH`. For pkg-config,
prepend the installation's `lib/pkgconfig` directory to `PKG_CONFIG_PATH`.
The HTTP and network examples under `packaging/tests` exercise both interfaces.
To remove the SDK, delete the extracted directory and remove its entries from
those environment variables if you saved them in your PowerShell profile or
Windows environment settings.

Verify the HTTP SDK ZIP in a new PowerShell session using the populated cache.
The verifier checks the checksum and dependency locks, then builds and runs the
HTTP, TCP, TLS, and QUIC samples against an extracted SDK in a path containing
spaces. It exercises both CMake and pkg-config.

```powershell
$cache = "$env:LOCALAPPDATA/Z/dependencies"
$release = (Get-Content -Raw ./VERSION).Trim()
./packaging/windows/verify-sdk.ps1 -Archive "../release/zframework-$release-windows-x64-gcc.zip" -Cache $cache
```

The [release workflow](../../.github/workflows/source-release.yml) runs the
HTTP SDK checks on a Windows runner using the checksummed source archive.
Download the verified ZIP and SHA-256 file from the `windows-sdk-x64-gcc` run
artifact. When building from the source archive, pass its SHA-256 digest as
`-SourceSha256` to the packager and verifier to record and check the build input.
Clean-host qualification is required before publishing Windows SDK binaries.
