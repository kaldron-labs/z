# Contributor images

The Ubuntu 26.04 base contains GCC, CMake, Ninja, GNU Make, and dependencies
for foundation, REST, FIX, and AF_PACKET. The fixtures image adds TAP, the
Go modules for the REST and gRPC peers, the gRPC protobuf generators, and the
network benchmark tools. Both images record their installed distribution
packages in `/usr/share/zframework/packages.tsv`.

Build from the source archive and the matching PCRE runtime and development
`.deb` packages. Put only those two files in the image context's `pcre/`
directory. See [Debian SDK packages](../debian/README.md) for the PCRE recipe.

```sh
version=$(cat VERSION)
mkdir -p image-context/pcre
cp "release/zframework-$version.tar.xz" image-context/zframework.tar.xz
cp packages/libzframework-pcre_*.deb packages/libzframework-pcre-dev_*.deb image-context/pcre/
docker build -f packaging/images/Dockerfile --build-arg "Z_VERSION=$version" \
  --target base -t "zframework-contributor:$version" image-context
docker build -f packaging/images/Dockerfile --build-arg "Z_VERSION=$version" \
  --target fixtures -t "zframework-fixtures:$version" image-context
```

Build selected suites offline in a directory outside the source tree. The
release workflow builds the targets serially.

```sh
docker run --rm --network none "zframework-fixtures:$version" sh -ec '
  cmake -S . -B /tmp/build -G Ninja "-DZ_COMPONENTS=foundation;rest;fix;packet;utcp" \
    -DZ_TEST_MODULES=zu -DZ_INTEGRATION_MODULES=zrest "-DZ_INTEROP_MODULES=zrest;zgrpc" \
    -DZ_BENCHMARK_MODULES=zfix
  cmake --build /tmp/build --parallel 1 --target zu-unit-tests zrest-integration-tests \
    zrest-interop-tests zgrpc-interop-tests zfix-benchmark
  ctest --test-dir /tmp/build -L "^zu-unit$|^zrest-(integration|interop)$|^zgrpc-interop$" \
    --no-tests=error --output-on-failure
'
```

The command builds the FIX benchmark. Running its packet backends requires a
suitable host and network fixture. See [Z networking tests](../../docs/TESTING.md).

## Export and load the release images

Export the tested image tags with the source archive used to build them.
The manifest records each image's Docker configuration digest and package
inventory, and the SHA256 file covers the exports and metadata.

```sh
packaging/images/export "release/zframework-$version.tar.xz" release/contributor-images
cd release/contributor-images
sha256sum --check SHA256SUMS
docker load --input "zframework-contributor-$version-linux-amd64.tar.gz"
docker load --input "zframework-fixtures-$version-linux-amd64.tar.gz"
```

Use `docker image inspect --format '{{.Id}}' IMAGE` to compare a loaded image
with the configuration digest in `manifest.json`.
The release workflow loads the uploaded images in a separate job, checks their
source digest and package inventories, and configures the foundation offline.
