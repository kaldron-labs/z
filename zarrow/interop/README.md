# Independent Arrow IPC peer

Build the peer as a separate CMake project with an Apache Arrow C++ SDK
that has Zstandard and LZ4 Frame support.

```sh
cmake -S zarrow/interop/peer -B build/zarrow-peer
cmake --build build/zarrow-peer
build/zarrow-peer/zarrowpeer version
```

Select `--interop-modules zarrow` in the Z build. Run from the repository
root with the build directory selected during configuration.

```sh
cmake --build "$Z_BUILD_DIR" --target zarrow-interop-tests
ZARROW_PEER="$PWD/build/zarrow-peer/zarrowpeer" \
  ctest --test-dir "$Z_BUILD_DIR" -L '^zarrow-interop$' --no-tests=error --output-on-failure
```

The driver exchanges IPC files with the peer in both directions for every
stream or file and codec combination. It maps the peer's Arrow file and
reads its last batch by index. The peer checks Arrow values, codec
metadata and the presence of both compressed and raw fallback buffers.
The driver removes its generated files and requires the external peer
and both build-tree codec modules for an explicitly selected run.
