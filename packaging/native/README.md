# Debian SDK packages

Z uses the `zframework` package name because Debian already uses `zlib` for
its compression library source package. [Debian package tracker](https://tracker.debian.org/pkg/zlib)

Build from the extracted Z source archive in a separate build directory.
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

Each selected library has a runtime package. `zframework-dev` contains the
selected headers and build metadata and depends on the corresponding runtime
packages at the same release. Tools and packet plugins have their own packages.
A fully selected bundle has a metapackage. The corresponding `.ddeb` files
contain debug symbols. Install the desired packages with APT so it resolves their
system and Z dependencies. Use the package manager to remove them.

## Original PCRE fallback

On a distribution without original PCRE, build it from the verified dependency
cache and package it for the target distribution. Run the fetch step while
network access is available. The build and package steps use local inputs.

```sh
./scripts/setup-deps fetch --cache "$PWD/dependency-cache" pcre
./scripts/setup-deps build --cache "$PWD/dependency-cache" \
  --prefix "$PWD/pcre-sdk" pcre
cmake -S packaging/native/pcre -B build-pcre-deb -G Ninja \
  -DCMAKE_INSTALL_PREFIX=/usr -DZ_PCRE_PREFIX="$PWD/pcre-sdk" \
  -DZ_DEBIAN_MAINTAINER='Name <maintainer@example.org>'
cpack --config build-pcre-deb/CPackConfig.cmake -B packages
```

Install the resulting `libzframework-pcre` and `libzframework-pcre-dev` packages
in the Z build environment, then add
`-DZ_DEBIAN_PCRE_DEV_PACKAGE=libzframework-pcre-dev` when configuring Z. The PCRE
runtime package provides Debian shared-library dependency metadata so CPack can
record it in the Z runtime packages that use it.
