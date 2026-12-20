# Zdf Parquet

`ZdfPq` loads Parquet observations into a [ZdfDB table](../zdf_db/README.md)
and exports an open table. The adapter uses [Zcomp](../zcomp/README.md)
for Snappy, LZ4_RAW and Zstandard pages. The build selects all three
plugins with `df_pq`. Pass the codec plugin directory to each operation. Raw operations can
use an empty directory.
Only the interoperability tests need Apache Parquet C++.

## Load and save

Include `<zof/ZdfPq.hh>` and pass a native `Zi::Path` to `ZdfPq::load`
or `ZdfPq::save`. Keep the store open until the completion callback.

Supply a `ResolveFn` to load. With a null schema, look up the key. With
a schema, use the supplied version, epoch and first-row values to open
or create the table. Finish each request on the owning shard with the
open table or a null reference. The importer keeps the borrowed schema
and values alive through the request.
Callbacks, including conversion diagnostics, may run on a table shard.
After a writer is acquired, the loader reads and decodes pages on the
current table shard.

For load, set the namespace, application schema version, ID field and
event-time field in `LoadOptions`. List any additional per-table fields
in `constants`. The footer supplies the source field types and physical
encodings. Column names resolve the application roles. The ID field
selects a table within the namespace, and the event time selects its
position. The loader decodes at most 32 rows into typed columns, stopping
at the first page or row group boundary. It submits contiguous ranges
for one key through `WriteColumn` and drains the writer before switching
keys. Every occurrence of a key must agree on its normalized constants.
Input order matters. An observation matching the tail time appends. A
late observation goes before the first time greater than or equal to it.

New tables default to 2020-01-01 00:00:00 UTC. Set `LoadOptions::epoch`
to a `ZuDateTime` to override that default. Existing tables use their stored epochs.
Event times may equal the table epoch. Every event time must be present,
and Zdf clamps its offset to the inclusive range from zero through
`INT64_MAX` nanoseconds. Each adjustment contributes to `clamped`.
`LoadOptions::modes` takes one `Zdf::ConvMode` per footer column,
including routing fields and constants. An empty list selects `Clamp`.
The mapping follows source ordinals even when stored fields are reordered.

### Load progress and restart

The completion callback receives a `LoadReport`. Check `report.io.error`
for failure. The shared `Zdf::TblIOContext` in `report.io` includes the
validated input count in `inRows`, fully accepted rows in `outRows` and
the conversion counts described below. If a later page fails to decode,
the loader keeps completed batches and reports the first fatal event.
It never submits a partially decoded batch.
`report.rowsSubmitted` counts rows dispatched for mutation, including
an interrupted write. `report.rowsCompleted` counts successful local
saves through final drain. A failed drain can leave this count below
`outRows`. Zdb owns backing-store durability.

`report.issue` identifies the source path, row group, row, field and
table key when known. For delayed errors, check the block and field.
Unknown rows and groups use `Zdf::MaxOffset` and `unsigned(-1)`.

Each load starts at the current extent of each table by default. For
append-only input, record each table's starting position on its shard
before the first attempt. Supply these same positions on every attempt,
including the first. For a new table use zero. Duplicate keys fail.

```cpp
ZdfPq::LoadPosition start{table->key(), table->count()};
// Keep start with the application import record.
options.positions.push(start);
ZdfPq::load(path, codecDir, resolve, ZuMv(options), done);
```

After recovery, load the same file from the beginning with unchanged
routing. Zdf skips covered positions independently for each column.
A complete replay reports full coverage in `outRows` and zero mutations.
Late inserts change positions and cannot use this replay protocol.

### Save options and completion

Pass an open `ZmRef<ZdfDB::Table>` to save on its owning shard. Save uses its schema,
ID, constants, epoch and column. The table can be created directly in Zdf
or reopened in a process separate from the load. The completion callback receives a
`Zdf::TblIOContext`.
Frames without a declared ID field export the remaining native fields.
Text IDs and constants use `String`. Parquet stores their UTF-8 bytes
with an explicit length. The adapter does not accept `CString`.

Pass one conversion mode per emitted column, including IDs and constants.
An empty array selects `Clamp` throughout. The default codec is Snappy.

```cpp
ZdfPq::save(path, codecDir, table, {}, done);
ZdfPq::save(path, codecDir, table, ZuMv(modes), done, ZdfPq::Compression::Raw);
```

For present integers outside the usable logical output range, `Clamp`
writes the nearest usable endpoint. `Null` writes an absent optional
value. Required fields always clamp. The usable range excludes the
Z null sentinel. For example, a present signed 128-bit value of −2⁶³
would collide with the signed 64-bit null sentinel. Clamping writes
−(2⁶³−1). Each adjustment increments [`clamped` or `nulled`](../zdf/README.md#conversion-results)
according to the actual result, including each occurrence of a repeated
constant. Existing optional nulls remain
absent and contribute nothing. Missing required values fail the save.
The source table stays unchanged.

The codec applies to every chunk. Pass `Compression::Raw`, `Snappy`,
`Lz4` or `Zstd`. Invalid selections fail before opening an output file.
`inRows` counts the retained range captured at startup. Save binds its
Zdf destinations once and fills them in batches of up to 32 rows. The
export stops at the captured end even if appends follow. A change that
shifts positions or removes unread rows fails the export. `outRows`
counts fully processed rows even if a later flush fails. After setup, the writer
creates or truncates the requested path. An interrupted export may
leave an incomplete file. Check `error` before reading the result.

## Supported Parquet profile

Load supports flat required and optional columns, multiple row groups,
PLAIN values and RLE definition levels. Each column chunk can use Raw
(uncompressed), Snappy, LZ4_RAW or Zstandard for its V1 data pages and
optional dictionary. Every supported carrier can use RLE_DICTIONARY
or legacy PLAIN_DICTIONARY pages and switch to PLAIN within a chunk.
A dictionary precedes the first data page and expires at the chunk
boundary. Only present cells consume indices. The reader accepts INT32 and INT64 integers, decimals
on integer or fixed-array carriers, FLOAT and DOUBLE, and UTF-8 ID and
constant fields. The event-time binding accepts raw signed INT64 Unix
nanoseconds and the UTC nanosecond timestamp annotation. Nested and repeated
fields, varying strings, and other page profiles are outside this profile.
The reader permits up to 4096 fields and a 64 MiB footer. Both the stored
and expanded page body must fit within 64 MiB. The reader retains at most
256 MiB of expanded pages, dictionary bytes and entry spans per row group.

Typed batch storage and per-cell outcomes use at most another 4 MiB.
Text borrows the underlying page or dictionary until submission completes.

Integers retain logical width and sign. Unannotated integers use the
signed physical width. A present integer matching its own Z sentinel
becomes null before widening. Event times bind as `DateTime`.
FLOAT promotes to DOUBLE and follows Zdf's NaN null convention.

Decimals convert to scale 18. Discarded nonzero digits count once in
`rounded` when truncation toward zero leaves a nonzero value, or in
`zeroed` when the result is zero. Overflow produces null, increments
both `io.nulled` and `LoadReport::conversionErrors` and invokes the
optional diagnostic callback. Counts and diagnostics apply to each
referenced value in source order. Exact conversions and source nulls
add nothing.

Save selects the encoding independently for each chunk after conversion.
All-null and unique columns use PLAIN. For repeated present values the
writer compares one PLAIN V1 page against a PLAIN dictionary followed
by one RLE_DICTIONARY V1 page. It uses the dictionary only when the
stored pages including headers are smaller. Entries use first occurrence
order and compare exact bytes, keeping signed zeros distinct. A group holds
up to 1,024 rows. The writer reduces the row count for wide rows using a
4 MiB estimate. Every stored and expanded page body must fit within 64 MiB,
including the definition levels and their length for optional columns.
The compact page header is outside the compressed body.

| Zdf field | Parquet output |
| --- | --- |
| Integer | INT32 or INT64 with logical width and sign. A 128-bit field uses 64 bits of the same sign. |
| Decimal | DECIMAL(38,18) on 16-byte FIXED_LEN_BYTE_ARRAY, with the signed mantissa in big-endian order. |
| Double | DOUBLE with definition levels for nulls. |
| Event time | INT64 TIMESTAMP(NANOS, adjusted to UTC). |
| Frame ID and constants | The persisted field names and native types. |

## Build and test

Select `df_pq` as the build component. The unit and integration suites
exercise Z's reader, writer and store. To add the independent Apache
Parquet C++ peer, select the interoperability suite explicitly.

```sh
./zconfig.sh --non-interactive --components df_pq \
  --test-modules zdf_pq --integration-modules zdf_pq
```

Use the same selectors with `./zconfig.ps1` on Windows. Add
`--interop-modules zdf_pq` to either command to enable the peer.
[Peer dependencies and SDK discovery](../docs/dependencies.md).

Build `zdf_pq-unit-tests`, `zdf_pq-integration-tests` and, when selected,
`zdf_pq-interop-tests`. Use the matching CTest labels `zdf_pq-unit`,
`zdf_pq-integration` and `zdf_pq-interop`. The peer writes the late rows
with Snappy and the other input fixtures with LZ4_RAW. Set `ZDF_PQ_AAPL`
to the verified local AAPL fixture path to include its 846 rows in the
integration and interoperability runs.
[Fixture source and SHA-256](../arc/zdf/006_parquet/mapping.md).
