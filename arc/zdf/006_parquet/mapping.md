# Parquet to dataframe mapping

## The AAPL input

The fixture has 846 rows, one row group and eight optional fields. The
download is 25,673 bytes. Its SHA-256 is
`4c71b06b49a83c964db738632b9e6c96243e3c1df4f07558ab3618a252fe8c4d`.
The footer identifies DuckDB v1.4.1 as the writer. The types below come from
the footer. The dataframe roles are the application’s import mapping.
[AAPL fixture](https://stockdataarchive.com/samples/AAPL_2026-11-09_1min.parquet)

| Source field in file order | Parquet declaration | Dataframe mapping | Export after reopen |
| --- | --- | --- | --- |
| `symbol` | UTF-8 byte array | Frame ID, e.g. `AAPL`. | Emit the ID as a string for every row. |
| `timestamp` | Signed INT64 | Convert Unix nanoseconds to the bar event time and bind it as the primary Zdf `Time` series. | Emit a UTC logical timestamp in nanoseconds from the stored epoch and offset. |
| `open`, `high`, `low`, `close`, `volume` | 16-byte fixed array, DECIMAL(38,12) | Five separate Decimal series. Decode the signed big-endian mantissa and call `ZuDecimal::fromScaled(mantissa, 12)`. | Emit the Zdf mantissa as DECIMAL(38,18) in 16 bytes. |
| `trade_count` | Signed INT64 | Native integer series with an `Int128` tuple slot. Widen each present INT64 before assigning the slot. Use the Int128 null only for a missing value. | Range-check each present value and emit signed INT64. |

The timestamp mapping is explicit because the same Parquet integer declaration
also describes the trade count. Historical bars take their time from the
source file. Loading a 09:30 bar at 11:00 retains 09:30 for analysis and export.
A decimal column exports at precision 38 and scale 18 even if every value is null.
[Parquet logical types](https://parquet.apache.org/docs/file-format/types/logicaltypes/)

## Timestamp decision for the first import

Create each frame with the application-supplied epoch, defaulting to
2020-01-01 00:00:00. On append, use the epoch stored in the frame catalog.
Bind the historical bar time as `Time` with `Series` and `Index`. Its
stored offset is the event time minus the frame epoch in nanoseconds.
Check the offset before appending any part of the row. An offset below
zero fails the file import. Report the source row, field, event time and
frame epoch. Zdf's upper offset limit is `INT64_MAX` nanoseconds.
[Time-series contract](../../../zdf_db/README.md#timestamp-columns)

Test the exact epoch (offset zero) and one nanosecond before it (import
error), with both the default and an explicit epoch. Import a 2019 bar
with an explicit 2010 epoch, reopen by frame key, and verify the exported
Unix nanoseconds. Importing that same bar into a frame with the default
epoch must fail. Keep the INT64 extrema and null round-trip tests on
`trade_count`, which uses a native integer series.

The source declares the timestamp optional. A null event time fails import
at the source row because the bar has no primary-index position. Preserve
all complete rows at equal event time, in either relative order.

## Binding and persistence

1. Read the footer and resolve one mapping per source field before opening
   a writer. Use the file schema for names, types, field IDs when present,
   optionality and order. Use the destination mapping to designate the
   frame ID, other frame constants and series. On append, check the mapped roles against
   the native frame schema. A constant price over one batch still belongs
   to the price series.
2. Build the runtime schema with `ZfFactory`, mark the series fields,
   call `finish()` and bind the schema once. Zdf already walks the reflected
   fields marked `Series`. Each column supplies values for the same batch
   of row offsets, even when Parquet page boundaries differ. Reuse the tuple
   layout across batches. [Tuple factory](../../../zf/src/ZfTuple.hh) ·
   [Dataframe binding](../../../zdf_db/src/ZdfDBTable.cc)
3. Store the frame ID in the existing key and the other non-series values
   as JSON on the frame record. Use the native field types when encoding
   constants, including exact decimals and integer extrema. A null constant
   is distinct from an absent field.
4. On save, emit the frame ID, constants and series using their Zdf names
   and types. Integer values use integer types, decimals use DECIMAL(38,18)
   and doubles use DOUBLE.

## Export after reopening a frame

A key-only open restores the Zdf tuple schema, epoch, constants and series.
The saver builds a new Parquet footer from those native fields. For example,
the input footer tells the loader to interpret `close` at scale 12. The
saver emits the reopened Decimal at scale 18. An ordinary Zdf frame can
take the same save path. [Frame catalog reader](../../../zdf_db/src/ZdfDBStore.cc)

In a fresh process, use a canonical reader to compare the eight AAPL
fields by name and logical value, including all 846 bar times, the repeated
symbol and every trade count. Assert the five output decimal annotations
are (38,18). For a nullable DOUBLE fixture, check output type, finite
values, signed zero and validity.

## Frame identity and append checks

For the financial fixture, use the value of `symbol` directly as the frame
ID. A row containing `AAPL` goes to `(namespace, "AAPL")`. The application
supplies the namespace and schema version. Resolve `symbol` against the
footer before reading pages. A missing column is a schema error. Its optional
declaration is valid, but a null symbol leaves that row's destination
unknown. Report the source row and field before handing it to a writer.

Compare non-key constants within each destination frame. For example, with
`currency` mapped as a constant, an AAPL row carrying `EUR` conflicts with
an AAPL frame created with `USD`. Report the frame, source row and field
before appending the conflicting row. An MSFT frame can independently carry
`EUR`. A decimal overflow in an ordinary price series still produces a null
price and a flagged conversion error at that row. These checks happen before
handing the row to Zdf. A later storage failure follows Zdf's existing
partial-write semantics. [Dataframe writes](../../../zdf_db/README.md#writing-rows)

## First interoperable reader and writer

The inspected file uses Zstandard compression on every column chunk and V1
data pages. The production reader will use the foundation SDK's `libzstd`
on Linux and Windows. The symbol chunk has a PLAIN dictionary page and an
RLE_DICTIONARY data page. All seven numeric data pages use PLAIN values.
The reader needs Compact Protocol metadata and page headers, definition
levels for optional fields, and those value encodings. A dictionary entry
alone cannot establish a frame key because a row can still be null.
[Parquet metadata](https://parquet.apache.org/docs/file-format/metadata/) ·
[Definition levels](https://parquet.apache.org/docs/file-format/nulls/) ·
[Page and codec definitions](https://github.com/apache/parquet-format/blob/master/src/main/thrift/parquet.thrift)

The proposed first writer uses PLAIN values and uncompressed V1 pages.
The interoperability test compares the save types, validity and rows in event-time order
with the canonical C++ reader. Different page boundaries and compressed
bytes are valid. Add a multi-row-group fixture with nulls, a changing
dictionary, and a non-key constant to exercise cases absent from the
single-group AAPL example. Test a varying string series and a repeated
field as unsupported mappings until Zdf has a representation for them.

## Mixed keys

Route each complete row to its symbol's frame at its primary event time.
Export reads each frame independently in increasing row offset.

Test with two row groups of `(symbol, event_time, trade_count)` tuples.
The first contains `(AAPL, 09:32, 7)` and `(MSFT, 09:30, 4)`. The second
contains `(MSFT, 09:31, 2)` and `(AAPL, 09:31, 3)`. After reopen, the
canonical reader should recover AAPL counts `[3, 7]` at 09:31 and 09:32,
and MSFT counts `[4, 2]` at 09:30 and 09:31.
