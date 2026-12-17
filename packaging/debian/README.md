# Debian SDK packages

Run `make pkg` in a configured checkout to build the selected Debian packages
under `packages/`. The maintainer defaults to the project author. Set
`Z_DEBIAN_MAINTAINER` to supply a different contact. For the original PCRE
fallback below, set `Z_DEBIAN_PCRE_DEV_PACKAGE=libzof-pcre-dev`.

To use CPack directly, build from the extracted Z source archive in a separate build directory.
Use a native Debian-family build environment with the selected build
prerequisites and `dpkg-dev`, `file`, and the Binutils debug tools installed.
Supply the maintainer contact used for the packages.

```sh
cmake -S . -B build-deb -G Ninja \
  -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_BUILD_TYPE=Release \
  -DZ_COMPONENTS='foundation;http;pkt_afp' -DZ_DEBIAN_PACKAGES=ON \
  -DZ_DEBIAN_MAINTAINER='Name <maintainer@example.org>'
cmake --build build-deb
cpack --config build-deb/CPackConfig.cmake -B packages
```

Each selected library has a runtime package. `zof-dev` contains the
selected headers and build metadata and depends on the corresponding runtime
packages at the same release. Tools and packet plugins have their own packages.
Select `comp_snappy`, `comp_lz4`, or `comp_zstd` to build the corresponding
`zof-comp-snappy`, `zof-comp-lz4`, or `zof-comp-zstd` runtime package.
Each depends on the same release of `libzof-comp` and includes its codec notices.
A fully selected bundle has a metapackage. The corresponding `.ddeb` files
contain debug symbols. Install the desired packages with APT so it resolves their
system and Z dependencies. Use the package manager to remove them.

For a local check of the `foundation;http;pkt_afp` selection, run
`packaging/debian/verify-sdk PACKAGES SOURCE` as root in a fresh offline
container with the build prerequisites and original PCRE already installed.
The verifier installs the SDK with APT, builds the foundation and HTTP examples
through CMake and pkg-config, then installs the AF_PACKET plugin and initializes
it through `Zpkt::Env`. It also checks the missing-module diagnostic and the
debug packages and removes the SDK packages after the checks pass.

## Original PCRE fallback

On a distribution without original PCRE, build it from the verified dependency
cache and package it for the target distribution. Run the fetch step while
network access is available. The build and package steps use local inputs.

```sh
./scripts/setup-deps fetch --cache "$PWD/dependency-cache" pcre
./scripts/setup-deps build --cache "$PWD/dependency-cache" \
  --prefix "$PWD/pcre-sdk" pcre
cmake -S packaging/debian/pcre -B build-pcre-deb -G Ninja \
  -DCMAKE_INSTALL_PREFIX=/usr -DZ_PCRE_PREFIX="$PWD/pcre-sdk" \
  -DZ_DEBIAN_MAINTAINER='Name <maintainer@example.org>'
cpack --config build-pcre-deb/CPackConfig.cmake -B packages
```

Install the resulting `libzof-pcre` and `libzof-pcre-dev` packages
in the Z build environment, then add
`-DZ_DEBIAN_PCRE_DEV_PACKAGE=libzof-pcre-dev` when configuring Z. The PCRE
runtime package provides Debian shared-library dependency metadata so CPack can
record it in the Z runtime packages that use it.

## Verify interactive onboarding

Build the `installer-bootstrap` target from the [packaging image Dockerfile](../images/Dockerfile).
Provide a fixture directory containing the checkout’s `zinstall.sh` and a bare
`repository.git` for the installer to clone. The check runs on Linux with Docker,
Node.js, and the util-linux `script` command.

```sh
docker build --target installer-bootstrap -t zof-installer-bootstrap -f packaging/images/Dockerfile packaging/images
packaging/debian/verify-installer zof-installer-bootstrap /path/to/fixture
```
