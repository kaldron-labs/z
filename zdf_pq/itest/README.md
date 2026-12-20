# Zdf Parquet persistence tests

The integration suite creates native tables through Zdf, saves them
after reopening SQLite in another process, imports the saved files in a
third process, and reopens the imported tables in a fourth. It needs the
SQLite store and ZdfPq. AAPL has a USD constant, and MSFT has only its ID
and column.

The `CODEC` table has 2,049 rows. The driver saves it five times, once
with the codec omitted and once each with Raw, Zstd, Snappy and LZ4_RAW. Each file
loads into its own namespace. After reopening SQLite the test checks the
schema, ID, USD constant, timestamps, high-entropy trade counts, alternating
price nulls, negative zero and an entirely null decimal column. The log
reports submission-to-completion time in nanoseconds and output bytes for
the four explicit choices. These measurements have no pass threshold.

The `PADDED` table adds an optional decimal column after writing 65 rows.
Its export reads two full fills and a one-row tail. Reopening the file
through Zdf checks the original values and the new column's implicit nulls.
With `Z_DF_TEST`, the test counts one destination binding per stored
column. It also rejects a budget below the bound descriptor charge and
one that covers the descriptors alone. The test checks that every charge
has cleared when each save completes.

The native scenario saves the same signed and unsigned 128-bit columns in
both `Clamp` and `Null` mode. Three rows exercise the excluded 64-bit
sentinels, a larger signed value, null and usable endpoints. Another 1,026
rows repeat this sequence across a group boundary. The suite checks the
conversion counts and reopens both outputs after importing them into
separate namespaces. A second table combines an out-of-range constant,
a wide value in an Int32 field, and a required timestamp one nanosecond
above the signed 64-bit Unix limit. Across 1,025 rows, `Clamp` reports 1,027 clamped
values. `Null` reports one clamped timestamp and 1,026 nulled values.

The driver rejects an invalid mode and codec. With `Z_DF_TEST` it also
injects failure after writing a dictionary page, using a separate output path.
A separate 64-row fixture inserts at rank zero after the exporter has
processed the first 32 rows. The save must fail before returning the
shifted boundary row a second time. The driver checks callback counts,
shard and processed rows. The DICT fixture exercises 256 and 257 distinct
values with nulls and verifies 8-bit and 9-bit dictionary widths. The last four timing samples in this
configuration use PLAIN encoding as a control. Set `ZDF_PQ_MEASURE=1` to
log preparation time through encoding selection for each full chunk,
excluding the file write. Scratch bytes sum live scratch capacities and
the retained page header and compressed buffers. In the CODEC fixture
slots 0 and 1 repeat text, slots 2 and 3 are unique, slot 4 has repeated
and distinct floating values and slot 5 is all null.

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
