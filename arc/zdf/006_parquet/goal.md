# Goal
new module `zdf_pq`, to load/save parquet files with `zdf`
- depends on `zdf`
- no dependency on parquet software, but format-interoperable

## Schema mapping
- Start with the Parquet file's footer schema, shared by every row group.
  Map the ordered fields, physical and logical types, nullability and nesting
  to a runtime tuple schema built with `ZfFactory`. Preserve the source
  type information needed for export. Report unsupported mappings explicitly.
- Map Parquet decimals to Zdf `ZuDecimal` at precision 38 and scale 18.
  Preserve Parquet's declared precision and scale in the export mapping.
  On read, use `ZuDecimal::fromScaled` for a present value. If its
  magnitude is at least `10^20` or conversion would lose fractional
  precision, return null for that field and flag a conversion error.
  A source null yields null without a conversion error.
  On export, require exact conversion to the declared Parquet type.
  For `DECIMAL(38,12)`, test both signs of the largest fitting unscaled
  magnitude `10^32 - 1` through store, reopen and export. At both signs
  of the next unscaled magnitude, `10^32`, verify a null field and a
  flagged read error. See the [decimal conversion contract](../../zu/021_i128/plan.md#1-widen-the-decimal-contract).
- Keep field roles stable for the destination dataframe. In the AAPL fixture,
  retain `symbol = AAPL` once with the frame and bind the bar timestamp,
  OHLC prices, volume and trade count as series. A price remains a series
  even if a particular file or row group contains only one price.
- Route mixed-key input to one dataframe per key, preserving source row order
  within each frame across row groups. On export, reconstruct the source
  columns from the stored frame constants and series in frame order.
  Verify this after closing and reopening each dataframe.

## Dataframe identity and non-series values
- The application supplies the namespace. Non-series fields designated as
  primary-key fields form the dataframe ID. For the AAPL fixture the only
  such field is `symbol`, giving the existing Zdf frame key `(namespace, "AAPL")`.
  Retain the field mapping so export can reconstruct typed key columns.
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
- any new external dependencies added to `zconfig` (interop only)
  - both Linux and Windows
- first financial fixture: [AAPL one-minute bars for 2026-11-09](https://stockdataarchive.com/samples/AAPL_2026-11-09_1min.parquet)
  - verify the download against the SHA-256 in the [fixture mapping](mapping.md)
  - compare schema, row order and values through the canonical reader after the Zdf round trip
  - for this single-symbol fixture, treat `symbol` as a frame constant with value `AAPL`; verify that the exported Parquet `symbol` column contains `AAPL` on every row
  - the source timestamp is an integer count of Unix nanoseconds; use a separate fixture for the Parquet logical timestamp type

## Key Z framework facilities
- use the new `ZfFactory` to build schemas and allocate `ZfVTuple` tuples
  - see `ZfLocal`, `ZfLocalTupleCp`, `ZfLocalTupleMv`, `schema->move`, `schema->copy`, `schema->alloc`, etc.
