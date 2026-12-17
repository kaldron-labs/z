# Zarrow integration tests

Select `--integration-modules zarrow` and build
`zarrow-integration-tests`. Run CTest with `-L '^zarrow-integration$'`.
The suite runner provides `ZARROW_LZ4_MODULE` and `ZARROW_ZSTD_MODULE`
to the codec and heap tests from their build targets.

- `ZarrowCodecTest` exercises plain IPC and both plugins, including
  ownership of compressed payloads and borrowed fallback offsets.
- `ZarrowHeapTest` checks oversized buffer accounting, shared backing and
  delayed write cancellation.
- `ZarrowLiveTest` checks bounded file mapping and cleanup. On Linux a
  separate subscriber uses a shared mapping and socket notifications for
  readiness and retirement. The publisher reuses the region only after
  retirement. The test checks retained values after reuse and checks that
  closing a file reader inside its callback defers unmapping.
