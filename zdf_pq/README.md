# Zdf Parquet

`ZdfPq` loads Parquet observations into a [Zdf store](../zdf/README.md)
and exports a dataframe by key. The adapter uses [Zcomp](../zcomp/README.md)
for Snappy, LZ4_RAW and Zstandard pages. The build selects all three
plugins with `df_pq`. Pass the plugin directory as `libdir` when
initializing the `Zdf::Store`. Compressed imports and exports use that
directory. Uncompressed imports and exports can use an empty `libdir`.
Only the interoperability tests need Apache Parquet C++.

## Load and save

Include `<zof/ZdfPq.hh>` and pass a native `Zi::Path` to `ZdfPq::load`
or `ZdfPq::save`. Keep the store open until the completion callback.
Callbacks, including conversion diagnostics, may run on a frame shard.
After a writer is acquired, the loader reads and decodes pages on the
current frame shard.

For load, set the namespace, application schema version, ID field and
event-time field in `LoadOptions`. List any additional per-frame fields
in `constants`. The footer supplies the source field types and physical
encodings. Column names resolve the application roles. The ID field
selects a frame within the namespace, and the event time selects its
position. The loader holds one writer and drains it before switching
frame keys. Late observations are inserted in event-time order. Equal
timestamps retain the full multiplicity of their rows.

New frames default to 2020-01-01 00:00:00 UTC. Set `LoadOptions::epoch`
to override that default. Existing frames use their stored epochs.
Event times may equal the frame epoch. Every event time must be present,
with a nanosecond offset between zero and `INT64_MAX`.

`LoadReport` gives the number of rows submitted, the number whose saves
completed locally, and the number of decimal conversion errors. A fatal
issue carries a structured event and includes the source row group, row,
field and frame key whenever available. The loader stops at the first
fatal issue and drains outstanding work before invoking completion.
Zdb owns backing-store durability.

Save opens the specified frame key and uses its persisted Zdf schema,
ID, constants, epoch and series. The frame can be created directly in Zdf
or reopened in a process separate from the load. A successful completion
returns the number of rows in the finalized output file.
Frames without a declared ID field export the remaining native fields.

Rebuild callers for the new `save` signature. A four-argument call now
writes Snappy. Pass `Compression::Raw` for uncompressed output. Choose
one of these calls for each export.

```cpp
ZdfPq::save(path, store, key, done); // Snappy
ZdfPq::save(path, store, key, done, ZdfPq::Compression::Raw);
ZdfPq::save(path, store, key, done, ZdfPq::Compression::Zstd);
ZdfPq::save(path, store, key, done, ZdfPq::Compression::Snappy);
ZdfPq::save(path, store, key, done, ZdfPq::Compression::Lz4);
```

The chosen codec applies to every column chunk, even when compression
increases the size of a page. An invalid selection posts one error to the
frame shard before opening the frame or creating a file. On failure,
`SaveResult` carries a `ZeException` and any previous destination stays
intact. The writer replaces it only after syncing and closing the new file.

## Supported Parquet profile

Load supports flat required and optional columns, multiple row groups,
PLAIN values, RLE definition levels and RLE_DICTIONARY IDs. Each column
chunk can use Raw (uncompressed), Snappy, LZ4_RAW or Zstandard for its V1 data
pages and string dictionary. The codec and dictionary can change between
row groups. The reader accepts INT32 and INT64 integers, decimals
on integer or fixed-array carriers, FLOAT and DOUBLE, and UTF-8 ID and
constant fields. The event-time binding accepts raw signed INT64 Unix
nanoseconds and the UTC nanosecond timestamp annotation. Nested and repeated
fields, varying strings, and other page profiles are outside this profile.
The reader permits up to 4096 fields and a 64 MiB footer. Both the stored
and expanded page body must fit within 64 MiB. The reader retains at most
256 MiB of expanded pages, dictionary bytes and entry spans per row group.

Present decimals convert to Zdf's scale 18. A decimal that exceeds the
Zdf range or loses fractional precision becomes null and is counted in
`conversionErrors`. A source null produces a Zdf null. FLOAT promotes
to DOUBLE and follows Zdf's NaN null convention.

Save emits one PLAIN V1 data page per column per row group. A group holds
up to 1,024 rows. The writer reduces the row count for wide rows using a
4 MiB estimate. Every stored and expanded page body must fit within 64 MiB,
including the definition levels and their length for optional columns.
The compact page header is outside the compressed body.

| Zdf field | Parquet output |
| --- | --- |
| Integer | INT32 or INT64 with the field's signedness. Values outside the selected range fail export. |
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
