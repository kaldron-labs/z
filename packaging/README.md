# Packaging Z

Put platform-specific package recipes in a directory named for the target
operating system or distribution family.

| Directory | Target | Package format |
| --- | --- | --- |
| [`debian/`](debian/) | Debian and Ubuntu | `.deb` packages and `.ddeb` debug symbols |
| [`windows/`](windows/) | Windows x64 with MinGW-w64 UCRT | SDK ZIP |
| [`arch/`](arch/) | Arch Linux | `PKGBUILD` planned |
| [`redhat/`](redhat/) | Red Hat family | RPM planned |

See the [build guide](../docs/build.md) for source archive verification.
The [Conan recipe](conan/) and [contributor images](images/) have their own
directories. The `dependencies/` and `tests/` directories hold shared dependency
locks and installed SDK consumers.
