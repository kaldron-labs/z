# Packaging Z

Put platform-specific package recipes in a directory named for the target
operating system or distribution family.

| Directory | Target | Package format |
| --- | --- | --- |
| [`debian/`](debian/) | Debian and Ubuntu | `.deb` packages and `.ddeb` debug symbols |
| [`windows/`](windows/) | Windows x64 with MinGW-w64 UCRT | SDK ZIP |
| [`arch/`](arch/) | Arch Linux | `PKGBUILD` planned |
| [`redhat/`](redhat/) | Red Hat family | RPM planned |

See the [build guide](../docs/BUILD.md) for source archive verification.
The [Conan recipe](conan/) and [contributor images](images/) have their own
directories. The `dependencies/` and `tests/` directories hold shared dependency
locks and installed SDK consumers.

## Source release qualification

The Linux x86-64 SDK checks use GCC 15.2.0 on Ubuntu 26.04 LTS. The Windows
GCC pilot uses WinLibs GCC 16.2.0 with MinGW-w64 UCRT 14.0.0. The local
qualification runs use CMake 4.2.3 and Ninja 1.13.2 on both platforms. The
Linux debug check used GNU Binutils 2.46 and GDB 17.1 to verify
Zstandard-compressed DWARF. The release records the toolchain and the installed
dependency versions.

Run the [source release workflow](../.github/workflows/source-release.yml) on
the candidate commit. It compares two archives byte for byte and verifies
the archive in separate offline consumer and contributor containers with Git
and Autotools removed. The Linux installer job exercises piped and downloaded
onboarding in a minimal Ubuntu container, including approval, declined and
unavailable package installation, and unattended setup.
The workflow builds and verifies the [Debian SDK](debian/) in
separate containers. The [contributor image](images/) runs the D-Bus, TLS,
HTTP, REST, and QUIC integration suites. It also runs D-Bus, Secret Service,
REST, and HTTP/2 interoperability, QIR fixtures, and both Go gRPC peers over
HTTP/2 and HTTP/3.
The workflow builds the FIX benchmark and exports the images with their
package inventories. It keeps those artifacts and checksums for 30 days.
The optional SDK job runs the GTK and SQLite suites offline and checks the
staged PostgreSQL extensions with both PGXS regression suites and ZdbPQ.
The HTTP sanitizer job runs the unit suite under Clang ASan and LSan, then
checks that Ninja reuses the separate GCC release build.
The FIX interoperability job builds the pinned QuickFIX SDK from its cache
and runs the native integration and independent peer suites offline.
The Windows job checks the PowerShell installer's system-wide installation
and verifies that a second invocation reuses the installed dependencies.
It also verifies the HTTP SDK from the source archive and keeps the verified
ZIP and checksum in the `windows-sdk-x64-gcc` run artifact for 30 days.
The Debian, Windows, and contributor image manifests record the digest of the
source archive they used. The Debian manifest also identifies its build
container.

A `v<version>` tag must match `VERSION`. The tagged workflow also signs a
GitHub build provenance attestation for the source archive, Debian packages,
Windows SDK ZIP, contributor image archives, and the external manifests.
Download the run artifact and verify the checksum and provenance before
promoting it.

```sh
sha256sum --check SHA256SUMS
gh attestation verify ./zof-*.tar.xz --repo kaldron-labs/z
```

Publish the source archive, its checksum, and the build provenance with the
qualified release. Keep those records with the release for as long as it is
available. The [Windows SDK](windows/) requires clean-host qualification
before publication.
