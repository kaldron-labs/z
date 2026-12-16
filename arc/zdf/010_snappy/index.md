# 010 · Snappy support and Parquet writer compression

Seven independent reviews completed · 2026-12-16

The [concepts brief](concepts_brief.md) summarizes the findings and proposed
API. Snappy support remains a proposal. The reader repair below applies to
the existing codecs.

## Dictionary memory accounting repair

Moving an expanded dictionary into its own storage left a borrowed view in
the page buffer. The reader counted only the increase over that view's
capacity even though the next page needed a separate allocation. The
[reader now clears the view](../../../zdf_pq/src/ZdfPqRead.cc#L819)
before reserving the next page. The production limit remains 256 MiB.

The [regression test](../../../zdf_pq/test/ZdfPqWireTest.cc#L74) uses a
smaller budget on the private reader. On Linux x86-64, the first column
needs 8 dictionary bytes, a 16-byte span and a 9-byte data page. Before
the fix, 32 bytes let the reader reach the timestamp column. It now rejects
the symbol page at 32 bytes and reaches the timestamp at 33.

The Linux unit, persistence and Apache Parquet interoperability suites
passed with the [pinned AAPL fixture](../006_parquet/mapping.md).
The wire test also passed under AddressSanitizer, LeakSanitizer and
Valgrind Memcheck.

## Compression proposal

The [phase 006 plan](../006_parquet/plan.md) specified uncompressed
PLAIN V1 output. It missed the requirement for callers to select compression
when exporting a dataframe. The current [save API](../../../zdf_pq/src/ZdfPq.hh#L63)
has no compression parameter.

## Requirements

- Use the external Snappy library for Parquet compression and decompression.
- Load Snappy pages alongside the uncompressed and Zstandard pages that
  the [reader](../../../zdf_pq/src/ZdfPqRead.cc#L723) already accepts.
- Expose the compression choice through `ZtEnumNS`. Let the caller select
  uncompressed, Zstandard or Snappy output on save.
- Default to `Compression::Snappy` when the caller omits the codec.
  Callers that need the previous uncompressed output must select
  `Compression::Raw` explicitly.

## Proposed API

Follow the [Zdf OpenMode declaration](../../../zdf/src/ZdfTypes.hh#L65)
and use `ZdfPq::Compression::T` for the caller's selection.

```cpp
ZtEnumNS(ZdfPqAPI, Compression, int8_t, Raw, Zstd, Snappy);
```

Map `Raw` to Parquet `UNCOMPRESSED` (0), `Zstd` to `ZSTD` (6) and
`Snappy` to `SNAPPY` (1). Writing the consecutive enum values directly
would mislabel compressed column chunks.

## Verification priorities

Test the omitted codec separately from each explicit choice. The enum's
zero value is `Raw`, so zero initialization alone would give the wrong
default. Have the [Apache Parquet peer](../../../zdf_pq/interop/README.md)
check each column chunk's codec and compare decoded values and nulls.
Verify that Zdf also reads Snappy data and dictionary pages written by
the peer.
