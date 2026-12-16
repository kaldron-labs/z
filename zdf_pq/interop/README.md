# Zdf Parquet interoperability

Select `--interop-modules zdf_pq` to build the Apache Parquet C++ peer alongside
the cross-process test driver. The peer writes Zstandard V1 fixtures with
per-row-group symbol dictionaries and reads the files that Zdf exports. The
driver opens SQLite in separate processes and never links the canonical
library.

The suite verifies native frames with and without a currency constant, plus
mixed symbols, late rows, duplicate times and exact duplicate rows. It also
checks that a null timestamp or conflicting currency stops a file before
the following valid row is submitted. The independent reader compares typed
values, nulls and signed zero. The mixed fixture includes the entire signed
64-bit trade-count range.

Set `ZDF_PQ_AAPL` to the absolute path of the pinned file after checking its
SHA-256 against the [fixture mapping](../../arc/zdf/006_parquet/mapping.md).
With this fixture the peer compares all 846 exported rows, verifies timestamp
and integer carriers, and checks that the five decimal columns use 16-byte
DECIMAL(38,18).

```sh
./zconfig.sh --non-interactive --components df_pq --interop-modules zdf_pq
cmake --build build/clang-release --target zdf_pq-interop-tests
ZDF_PQ_AAPL=/path/to/AAPL.parquet ctest --test-dir build/clang-release \
  -L '^zdf_pq-interop$' --output-on-failure
```

On Windows, use `zconfig.ps1` with the same selectors and put the compatible
MSYS2 UCRT64 dependency binaries on `PATH`.
