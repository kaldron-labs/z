# Zcomp interoperability

Select `Z_INTEROP_MODULES=zcomp`. Build `zcomp-interop-tests` and run
`ctest -R '^zcomp-interop$' --output-on-failure` from the configured build
directory.

This role builds the pinned upstream C implementations for the separate
`ZcompPeer` process. CMake fetches and checks the SHA-256 of the upstream
archives on first configuration. For offline configuration, provide
unmodified source trees using `FETCHCONTENT_SOURCE_DIR_ZCOMP_PEER_SNAPPY`,
`FETCHCONTENT_SOURCE_DIR_ZCOMP_PEER_LZ4` and
`FETCHCONTENT_SOURCE_DIR_ZCOMP_PEER_ZSTD`. The benchmark role uses the
same references.

The driver exchanges empty, repetitive and high-entropy multi-block
streams in both directions and checks decoded bytes and counts. Upstream
frames also cover linked LZ4 blocks with content size and both checksums,
and Zstandard frames with a checksum and no content size. Fixture files
are removed at the end of the test.
