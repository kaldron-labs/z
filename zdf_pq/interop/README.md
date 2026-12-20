# Zdf Parquet interoperability

Select `--interop-modules zdf_pq` to build the Apache Parquet C++ peer alongside
the cross-process test driver. The peer writes V1 pages using Snappy for
`late` and LZ4_RAW for `base`, `numeric`, `bad` and `conflict`. It checks the codec
of each column chunk in the footer and inspects the actual page encodings.
The `numeric` fixture repeats the base data with dictionaries enabled on
every column. The other fixtures use dictionaries only on `symbol`. Groups
hold at most two rows, so the symbol dictionary changes within `late`. The driver opens SQLite in separate
processes and leaves all Apache Parquet calls to the peer.

The suite verifies native frames with and without a currency constant, plus
mixed symbols, late rows, duplicate times and exact duplicate rows. It also
checks that a null timestamp or conflicting currency stops a file before
the following valid row is submitted. The independent reader compares typed
values, nulls and signed zero. The mixed fixture includes the entire signed
64-bit trade-count range. Its minimum becomes absent on re-export. The
peer compares duplicate timestamps in wire order, including counts 8, 8
and 3, without sorting them.

The `initial`, `part` and `append` files exercise a positional retry.
AAPL starts at one row and MSFT at two. After loading the first two
interleaved rows and reopening SQLite, the full four-row file changes
only two positions. A second complete replay changes none. The `crossed`
fixture places AAPL times 10 and 5 in one group, followed by MSFT and
another AAPL at 20. Reopening verifies the three AAPL times in order.

The peer reads the same 2,049-row frame saved with the default (Snappy)
and explicit Raw, Zstd, Snappy and LZ4_RAW selections. It checks the schema and
every row in order, including alternating nulls, negative zero and an
all-null decimal column. The footer must describe groups of 1,024, 1,024
and one row. Each chunk must carry the selected codec and count nulls in
its value count. Stored sizes must place the chunks back to back from
byte 4 to the footer. Expanded sizes must sum to each group's byte total.
Raw sizes must match, and each compressed file must have a chunk that
grew in the last group.

The peer checks chunk offsets, dictionary markers and page order. In Raw
output the full groups use dictionaries for the two repeated labels.
Unique and all-null columns and the final one-row group use PLAIN.
Additional checks exercise both export modes with signed and unsigned
logical widths, nulls, required timestamps, repeated decimal coefficients,
positive and negative zero, and a repeated out-of-range constant. The
reader checks each decoded value independently of Zdf's null conventions.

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
