# Goal
new module `zdf_pq`, to load/save parquet files with `zdf`
- depends on `zdf`
- preserve the existing Zdb backend store contract throughout ordered insertion and Parquet import/export
- uses the Z foundation dependency `libzstd` to decompress Parquet pages on Linux and Windows
- no dependency on parquet software, but format-interoperable

## Schema mapping
- Start with the Parquet file's footer schema, shared by every row group.
  Map the ordered fields, physical and logical types, nullability and nesting
  to a native runtime tuple schema built with `ZfFactory`. Use the footer
  to decode that file. Save from the native Zdf schema and values.
- Map Parquet decimals to Zdf `ZuDecimal` at precision 38 and scale 18.
  On save, integer values use Parquet integer types, decimals use
  DECIMAL(38,18), and doubles use DOUBLE.
  On read, use `ZuDecimal::fromScaled` for a present value. If its
  numeric magnitude after applying the source scale is at least `10^20` or conversion would lose fractional
  precision, return null for that field and flag a conversion error.
  A source null yields null without a conversion error.
  On export, write the Zdf decimal mantissa at scale 18.
  For `DECIMAL(38,12)`, test both signs of the largest fitting unscaled
  magnitude `10^32 - 1` through store, reopen and export. At both signs
  of the next unscaled magnitude, `10^32`, verify a null field and a
  flagged read error. See the [decimal conversion contract](../../zu/021_i128/plan.md#1-widen-the-decimal-contract).
- Keep field roles stable for the destination dataframe. In the AAPL fixture,
  retain `symbol = AAPL` once with the frame and bind the bar timestamp,
  OHLC prices, volume and trade count as series. A price remains a series
  even if a particular file or row group contains only one price.
- Use the source bar timestamp as the primary time of a historical observation.
  The default frame epoch is 2020-01-01 00:00:00. An application that needs
  another epoch supplies it explicitly at frame creation. A timestamp equal
  to the frame epoch is valid. A timestamp before it is a file import error.
  Loading the same file on different days must yield identical timestamps.
- Route mixed-key input to one dataframe per key. Export each frame in
  nondecreasing primary event time, including late rows from later row groups
  or files. Save the ID, frame constants and series from each reopened frame.
  Keep both rows when a symbol and event time coincide. Equal timestamps
  have no relative-order guarantee. Reproducing arrival order within or
  across frames is a non-goal.

## Dataframe identity and non-series values
- The application supplies the namespace. A single UTF-8 field supplies
  the dataframe ID. For the AAPL fixture `symbol` gives the existing Zdf frame key `(namespace, "AAPL")`.
  Use the native key field and frame ID to emit the symbol on save.
- Extend Zdf to persist the remaining non-series field values as JSON on
  the dataframe record. A separate column on `zdf.frame` is the proposed
  storage layout. The existing JSON column holds the schema definition.
- The application supplies the dataframe schema version (`ZuSemVer`) on
  import. Map the file schema and apply Zdf's existing compatibility checks
  when opening the frame. The catalog stores the version on the row keyed
  by namespace and ID.

## Interoperability testing
- interoperability tools can depend on canonical parquet C/C++ libraries (`interop`)
- interoperability testing in `itest`, using `interop`
- provision production `libzstd` through `zconfig` on Linux and Windows
- provision the canonical Parquet library for interop tests only
- first financial fixture: [AAPL one-minute bars for 2026-11-09](https://stockdataarchive.com/samples/AAPL_2026-11-09_1min.parquet)
  - verify the download against the SHA-256 in the [fixture mapping](mapping.md)
  - compare the specified output types, complete row values and nulls in event-time order through the canonical reader
  - use `symbol` as the frame ID and verify that the exported column contains `AAPL` on every row
  - the source timestamp is an integer count of Unix nanoseconds; use a separate fixture for the Parquet logical timestamp type

## Key Z framework facilities
- use the new `ZfFactory` to build schemas and allocate `ZfVTuple` tuples
  - see `ZfLocal`, `ZfLocalTupleCp`, `ZfLocalTupleMv`, `schema->move`, `schema->copy`, `schema->alloc`, etc.
