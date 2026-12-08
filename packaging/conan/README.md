# Conan 2 packages

The Z recipe builds the source archive using the selected CMake component
graph. Its default foundation package uses the pinned PCRE recipe and the
system CK, hwloc, c-ares, BFD, and libiberty development packages.
The dependency recipe also supports the pinned Binutils and OpenSSL inputs.

Install Conan 2, Ninja, CMake, and a suitable GCC or Clang toolchain. Set up
Conan host and build profiles for that toolchain. Z needs a GNU C++23 host
profile. Fetch the dependency archives while networking is available.

```sh
pnpm --dir packaging install --frozen-lockfile --ignore-scripts
archive=$(packaging/source-archive "$PWD/release")
scripts/setup-deps fetch --cache "$PWD/dependency-cache" pcre
Z_CONAN_DEPENDENCY_CACHE="$PWD/dependency-cache" \
  conan export packaging/conan/dependency --name=z-pcre
Z_CONAN_SOURCE_ARCHIVE="$archive" conan export packaging/conan/zof
```

Use the exported cache to build and run the installed consumer offline.

```sh
version=$(cat VERSION)
conan install --requires="zof/$version" --build=missing --no-remote \
  -s compiler.cppstd=gnu23 -c tools.build:jobs=1
conan test packaging/conan/zof/test_package "zof/$version" --no-remote \
  -s compiler.cppstd=gnu23 -c tools.build:jobs=1 \
  -c 'tools.cmake.cmake_layout:test_folder=$TMP'
```

Select a different library closure with `-o 'zof/*:components=http'` in
both commands. Use `-o 'zof/*:pcre_provider=system'` to use a compatible
distribution PCRE. To use pinned Binutils or OpenSSL, fetch their archives and
export the corresponding recipe as `z-binutils` or `z-openssl`. Select the
providers with `binutils_provider=conan` or `openssl_provider=conan`.
The Windows recipe uses the native MinGW-w64 SDK provisioned by
`scripts/setup-windows-tools.ps1`.

The recipe metadata lists the licenses for the supported component selections.
Each binary package carries the root license and the installed notices of its
selected libraries in `licenses/`.
