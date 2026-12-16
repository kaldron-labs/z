# Parquet to dataframe mapping

## The AAPL input

The fixture has 846 rows, one row group and eight optional fields. The
download is 25,673 bytes. Its SHA-256 is
`4c71b06b49a83c964db738632b9e6c96243e3c1df4f07558ab3618a252fe8c4d`.
The footer identifies DuckDB v1.4.1 as the writer. The types below come from
the footer. The dataframe roles are the proposed import mapping.
[AAPL fixture](https://stockdataarchive.com/samples/AAPL_2026-11-09_1min.parquet)

| Source field in file order | Parquet declaration | Dataframe mapping | Export after reopen |
| --- | --- | --- | --- |
| `symbol` | UTF-8 byte array | Frame ID, e.g. `AAPL`. | Emit the ID as a string for every row. |
| `timestamp` | Signed INT64 | Event-time series. The fixture mapping supplies the Unix-nanosecond unit. | Emit the original signed integer in nanoseconds. |
| `open`, `high`, `low`, `close`, `volume` | 16-byte fixed array, DECIMAL(38,12) | Five separate Decimal series. Decode the signed big-endian mantissa and call `ZuDecimal::fromScaled(mantissa, 12)`. | Convert each value back to scale 12 and emit exactly 16 bytes. |
| `trade_count` | Signed INT64 | Integral series. A Decimal tuple slot can carry every INT64 value and distinguish a source null from the most negative integer. | Convert exactly to signed INT64. |

The timestamp mapping is explicit because the same Parquet integer declaration
also describes the trade count. A locally generated write-time index, when
configured, is a separate dataframe field and has no source column to export.
For decimals, preserve precision and scale even when the entire column is null.
[Parquet logical types](https://parquet.apache.org/docs/file-format/types/logicaltypes/)

## Binding and persistence

1. Read the footer and resolve one mapping per source field before opening
   a writer. Use the file schema for names, types, field IDs when present,
   optionality and order. Use the destination mapping to designate the
   frame ID, other frame constants and series. An existing frame supplies
   the stored roles on append. A constant price over one batch still belongs
   to the price series.
2. Build the runtime schema with `ZfFactory`, mark the series fields,
   call `finish()` and bind the schema once. Zdf already walks the reflected
   fields marked `Series`. Each column supplies values for the same batch
   of row offsets, even when Parquet page boundaries differ. Reuse the tuple
   layout across batches. [Tuple factory](../../../zf/src/ZfTuple.hh) ·
   [Dataframe binding](../../../zdf/src/Zdf.cc)
3. Persist the ordered export mapping with the frame schema/version. Record
   the source declaration and the destination slot, frame ID or
   constant for each field. Persist extra frame constant values in the
   proposed JSON column on the frame record. Use the declared type to encode
   exact numeric constants as decimal text and distinguish a null constant
   from a missing field. On append compare typed constants, including nulls,
   against the stored frame values before appending affected rows.
   [Frame catalog](../../../zdf/src/ZdfSchema.hh)
4. On export, reopen the frame using its key and version, project the series,
   and fill key and constant columns from the frame for the same row offsets.
   Write the retained field order, annotations and nullability. A decimal
   read error leaves a null at the affected frame offset and identifies the source
   column and row. If that field was required, flag the export error before
   emitting a file that claims a required field contains nulls.

## Export after reopening a frame

Zdf reloads the catalog schema JSON directly into a `ZfFactory`. That
restores the tuple fields and their Zdf types. In the AAPL mapping, both
`close` and `trade_count` can occupy Decimal slots. Export needs their
original declarations to write `close` as a 16-byte DECIMAL(38,12) and
`trade_count` as INT64. [Catalog schema reader](../../../zdf/src/ZdfStore.cc)

Use the proposed additional JSON column on the frame record for both the
ordered Parquet mapping and the values of non-key constants. Each entry
in the mapping identifies the source field and its stored role. A series
entry names its Zdf field so the exporter can resolve the slot against the
reopened factory. The entry for `symbol` selects the frame ID. Store its
Parquet declaration once and take its value from the catalog name, `AAPL`.
Constant entries get their values from the JSON object. Include the new
column in the catalog's existing record-size check and commit it with the
tuple schema and application-supplied version.

For append, bind incoming columns to the saved mapping before writing.
For example, a second file can place `volume` before `close`. Bind each
by field path and retain the stored export order. Different compression,
dictionary contents or page sizes only affect decoding. A change from
signed INT64 nanoseconds to signed INT64 milliseconds would change the
meaning despite an identical footer type. Apply the timestamp unit from
the supplied mapping and surface any conflict with the stored mapping.

Exercise reopening with a fresh store instance and the source file closed.
Export using only the frame key, then inspect the resulting file with the
canonical reader. Check all eight field declarations and their order,
the repeated symbol, timestamp units via the original integer values,
and the precision, scale and values of the five decimal columns.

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
partial-write semantics. [Dataframe writes](../../../zdf/README.md#writing-rows)

## First interoperable reader and writer

The inspected file uses Zstandard compression on every column chunk and V1
data pages. The symbol chunk has a PLAIN dictionary page and an
RLE_DICTIONARY data page. All seven numeric data pages use PLAIN values.
The reader needs Compact Protocol metadata and page headers, definition
levels for optional fields, and those value encodings. A dictionary entry
alone cannot establish a frame key because a row can still be null.
[Parquet metadata](https://parquet.apache.org/docs/file-format/metadata/) ·
[Definition levels](https://parquet.apache.org/docs/file-format/nulls/) ·
[Page and codec definitions](https://github.com/apache/parquet-format/blob/master/src/main/thrift/parquet.thrift)

The proposed first writer uses PLAIN values and uncompressed V1 pages.
The interoperability test compares schema, validity, row order and values
with the canonical C++ reader. Different page boundaries and compressed
bytes are valid. Add a multi-row-group fixture with nulls, a changing
dictionary, and a non-key constant to exercise cases absent from the
single-group AAPL example. Test a varying string series and a repeated
field as unsupported mappings until Zdf has a representation for them.

## Mixed keys

Route each input row to the frame identified by its key. Append rows for
each key in source order across batches and row groups. The ordering
guarantee applies within each frame. Each frame can be exported independently
using its own row offsets.

Test with two row groups whose `(symbol, trade_count)` pairs are
`[(AAPL, 7), (MSFT, 4)]` and `[(MSFT, 2), (AAPL, 3)]`. After closing
and reopening both frames, the canonical reader should see trade counts
`[7, 3]` in the AAPL export and `[4, 2]` in the MSFT export.
