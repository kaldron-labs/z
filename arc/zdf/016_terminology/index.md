# 016 · Zdf terminology audit

A dataframe is a collection of series aligned by logical offset. One
series supplies a value at that offset. A tuple collects the selected
values. A native object described by a `ZfVSchema` and a runtime
`ZfVTuple` are two ways to represent a tuple. A field belongs to a schema.
An identifier or constant can be a field without being a series.

## Changes

The [dataframe API](../../../zdf_db/src/ZdfDBTable.hh) still used relational names
after the [projected tuple change](../015_projected_tuples/index.md).
The names affected public declarations, callback and heap names, failure
messages, examples, native and runtime fixtures, and the reading guide.

| Original name | Current name | Meaning |
| --- | --- | --- |
| `RowView` | `const ZfVTuple &` | Projected callback argument, valid during the callback |
| `RowBinding`, `RowFn`, `OwnedRow` | `TupleBinding`, `TupleFn`, `OwnedTuple` | Bind a schema, receive a tuple or retain it |
| `DataFrame::Column` | `DataFrame::SeriesInfo` | A series descriptor with field, codec, handle and starting offset |
| `Columns`, `columns()` | `SeriesList`, `seriesList()` | Ordered descriptors, distinct from the existing `series(index)` handle |
| `ColumnValue`, `ColumnBuffer`, `ReadColumn` | `SeriesValue`, `SeriesBuffer`, `ReadSeries` | A value, destination buffer and bulk read selection |
| `appendRow`, `onRow`, `rowNotify` | `appendTuple`, `onTuple`, `tupleNotify` | Tuple append and delivery |
| Row number in a standalone series | `offset` | Position of a value |

Update source references and rebuild dependents. The [dataframe
guide](../../../zdf_db/README.md#reading-rows-and-columns) shows the new
names and callback signatures. Earlier links to the reading and writing
sections still work. The [projection example](../../../zdf_db/example/zdfprojection.cc)
reads selected fields through the tuple schema.

The [Parquet load test](../../../zdf_pq/test/ZdfPqLoadTest.cc) now uses
`ReadSeries` and checks that the [writer](../../../zdf_pq/src/ZdfPqWrite.cc)
reports the dataframe offset on export failure. The
[CSV example](../../../zdf_db/example/zdfimport.cc) reports input record
numbers for parse errors and prints `no tuples` for empty input.

## Boundaries

The [storage schema](../../../zdf_db/src/ZdfDBSchema.hh) describes Zdb tables.
Zdb rows include frame records, dictionary entries, block headers and
payloads. A single payload can hold many series values. The changes
preserve Zdb names, stored keys and formats. No data migration is needed.
Parquet row groups and columns retain their file format names.

## Verification

- Built the Clang debug configuration for Zdf, ZdfPq and the Zdf examples.
  All four unit and integration suites passed.
- Ran all four examples and checked both import epoch modes, empty input
  and a malformed timestamp. The error identified record 1 and field `event`.
- Memcheck reported zero errors and zero lost bytes in `ZdfTest`, with
  33,952 bytes still reachable at exit.
- `zverify` passed on the changed Zdf files and shared guides with parser
  recovery diagnostics. Including the two ZdfPq files produced four findings
  in the unchanged vendored `csnappy.h` header, one for its guard and three
  for identifier length. None were in edited files.
