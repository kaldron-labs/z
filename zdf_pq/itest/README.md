# Zdf Parquet persistence tests

The integration suite creates native frames through Zdf, saves them
after reopening SQLite in another process, imports the saved files in a
third process, and reopens the imported frames in a fourth. It needs the
SQLite store and ZdfPq. AAPL has a USD constant, and MSFT has only its ID
and series.

The `CODEC` frame has 2,049 rows. The driver saves it four times, once
with the codec omitted and once each with Raw, Zstd and Snappy. Each file
loads into its own namespace. After reopening SQLite the test checks the
schema, ID, USD constant, timestamps, high-entropy trade counts, alternating
price nulls, negative zero and an entirely null decimal series. The log
reports submission-to-completion time in nanoseconds and output bytes for
the three explicit choices. These measurements have no pass threshold.

The native scenario also attempts to export an integer wider than INT64 to
an existing output path. It passes `Compression::N` over the default export,
checks that exactly one error arrives on the frame shard and compares the
file bytes before and after the call. The next process must still read
both original outputs.

Set `ZDF_PQ_AAPL` to the absolute path of the pinned AAPL file to also test
its 846-row import and export across processes. A typed scan checks the
imported timestamps, signed counts and all five scale-18 decimal columns
against a checksum computed independently from the pinned file. Verify the
download SHA-256 against the [fixture mapping](../../arc/zdf/006_parquet/mapping.md).

```sh
./zconfig.sh --non-interactive --components df_pq --integration-modules zdf_pq
cmake --build build/clang-release --target zdf_pq-integration-tests
ZDF_PQ_AAPL=/path/to/AAPL.parquet ctest --test-dir build/clang-release \
  -L '^zdf_pq-integration$' --output-on-failure
```

The tests use a private SQLite file under their CTest working directory and
remove it after the scenario.
