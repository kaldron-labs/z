# `zmcp` interoperability tests

This directory contains the explicitly invoked, pinned
`github.com/mark3labs/mcp-go` v1.0.0-beta.1 client/server interoperability
matrix.  It exercises both peer directions over stdio and Streamable HTTP for
the `2026-07-28` and `2025-11-25` revisions, including structured-only tool
results.  The Go fixture is not a runtime dependency of `libZmcp`.

For CMake, populate the pinned Go module cache explicitly and select the interop
role on Linux:

```sh
(cd zmcp/interop && GOTOOLCHAIN=local go mod download)
cmake --preset gcc-release -DZ_INTEROP_MODULES=zmcp
cmake --build --preset gcc-release --target zmcp-interop-tests -j8
ctest --preset gcc-release -L '^zmcp-interop$' --output-on-failure
```

```sh
make -C zmcp/interop -j8
make -C zmcp/interop test
```
