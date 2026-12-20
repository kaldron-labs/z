# Separate native tables from time-series storage

* **Author:** hrogers-kaldron
* **Status:** Final implementation plan
* **Date:** 2026-12-20

## Overview

An Arrow application should be able to exchange batches without installing
a database. A Parquet application should control which tables it opens
or creates. Today Arrow pulls in the database through `zdf`, and Parquet
opens tables itself through the caller's store.

Keep the storage-independent facilities needed by either adapter in `zdf`.
Move [ZfArray.hh](../../../zdf/src/ZdfTable.hh) into `zdf` as `ZdfTable.hh`.
Both adapters use `Zdf::Table` for a batch of rows in memory.
Move the rest of today’s `zdf` to `zdf_db`, including the
`zdb`-backed time-series database. Parquet may use the public
`ZdfDB::Table` API in `zdf_db`. Neither adapter manages the store.

## The Problem

The [component graph](../../../cmake/ZComponents.cmake) makes `db` a
public dependency of `df`. Both adapters expose `df` to their callers.
Removing the build dependency alone would leave a public header dependency.
[ZdfTypes.hh](../../../zdf/src/ZdfTypes.hh) imports `ZdbTypes.hh` for
identifier types and sizes. An Arrow caller using only the I/O counters
still needs those database headers.

The adapters differ in where they use the store.

* [Arrow](../../../zdf_arrow/src/ZdfArrow.hh) already works with batches.
  Its [table round-trip test](../../../zdf_db/test/ZdfArrowTableTest.cc)
  opens a store to exercise the two libraries together. That test does
  not establish a storage requirement for Arrow.
* [Parquet](../../../zdf_pq/src/ZdfPq.hh) takes a `Zdf::Store &` in both
  `load` and `save`. The [reader](../../../zdf_pq/src/ZdfPq.cc) and
  [writer](../../../zdf_pq/src/ZdfPqWrite.cc) include `ZdfStore.hh`.
  Keeping the store in core on that evidence would preserve the coupling
  this split is meant to remove.

## Goals

* Limit changes to the split, requested renames, removal of the adapters' store
  dependencies and the changes those require in callers, builds, tests
  and documentation. Preserve existing resilience, integrity, performance
  and correctness. A regression in any of these blocks the split.
* Build, install and use `zdf_arrow` with `zdf` while `zdf_db` and
  `zdb` are absent. Verify this with a consumer of the installed headers
  and libraries. Keep database-backed tests outside that build.
* Neither adapter library may include `ZdfDBStore.hh` or use `ZdfDB::Store`,
  even in test-only entry points. Keep store setup in callers.
* Have Parquet export an already-open table. On import, let the caller
  supply an open table for each key encountered in the file. Preserve
  multi-table imports, including creation from the decoded schema and
  constants and resumption when a key recurs.
* Keep coverage for the Arrow table round trip and Parquet import and
  export, including [null padding for shorter columns](../024_logical_extent/index.md).
* Identify the adapter use that justifies each facility retained in core.
  Parquet's use of an open database table does not pull the database
  implementation into core. Move facilities unused by either adapter to
  `zdf_db` even if they have no direct `zdb` dependency.

## Non-Goals

* Improving resilience, integrity, performance or correctness. Leave
  pre-existing issues outside this refactor. Fix only regressions caused
  by the split.
* Changing the database schema, stored column encoding, Arrow or Parquet
  formats, or the semantics of time-series reads and writes.
* Maintaining the old source or binary interfaces through compatibility
  wrappers. Update affected callers, tests and documentation together.
* Adding another storage backend or a general database abstraction.
* Making Parquet independent of `zdf_db` or adding a standalone Parquet
  API as part of the split.

## Critical User Journeys

### Exchange an Arrow batch

* Given an installation with `df_arrow` and its dependencies but no `db`,
  a consumer includes `ZdfArrow.hh` and links `Z::df_arrow`.
* When it writes and reads a native batch, the existing Arrow tests
  should observe the same values, nulls and conversion counts.

### Import and export multiple tables

* Given a Parquet file with successive runs of keys A, B and A, the
  caller supplies tables as the importer encounters each key.
* When the last run arrives, writing resumes at A's saved position.
  Exporting open table A must yield the same retained rows, nulls,
  diagnostics and counts as the existing key-based export.

## Technical Plan

### Library dependencies

Arrows point from each library to the libraries it uses. The diagram
shows the module dependencies and the underlying database.

```text
zdf_arrow ─────────────────────────► zdf
                                      ▲
zdf_pq ──────────► zdf_db ────────────┘
   │                  │
   └──► zdf           └──► zdb
```

Split the shared libraries and their exports so a Windows consumer
imports each symbol from the library that defines it. Give each installed
header one owner. Split mixed headers at the declaration level.

| Component | Contents and reason |
| --- | --- |
| `df` (`Zdf`) | `ZdfTable.hh`, `ZdfLib.hh`, `ZdfLib.cc` and the storage-independent part of [ZdfTypes.hh](../../../zdf/src/ZdfTypes.hh). Both adapters report adjustments through `ColIOContext` and row counts and errors through `TblIOContext`. |
| `df_db` (`ZdfDB`) | The public [database table API](../../../zdf_db/src/ZdfDBTable.hh), bound reads, writers, followers, columns, blocks, indexes, dictionaries, codecs, schema, store and database test hooks. Statistics and the order statistics tree also move here because neither adapter uses them. |
| `df_arrow` (`ZdfArrow`) | Existing Arrow views, conversions, IPC, files and streams. Keep its direct foundation and codec dependencies. Its only table library dependency is `df`. |
| `df_pq` (`ZdfPq`) | Existing Parquet reader, import mapping, export and file encoding. Use `df` for shared values and `df_db` for open tables, writers and bound reads. |

### Namespace and declaration ownership

Keep core declarations in `Zdf`. Define the database module's types and
functions in the new `ZdfDB` namespace. Inside `ZdfDB`, use
`using namespace Zdf` to refer to shared types. Keep that directive
scoped to the database namespace in public headers. Add no aliases for
moved names in `Zdf`.

Move the [schema](../../../zdf_db/src/ZdfDBSchema.hh) from `Zdf::DB` to
`ZdfDB::DB` with its matching reflection definitions. Update forward
declarations, friend declarations, explicitly qualified template names,
enum definitions and test hooks with their owners. Preserve stored table
names, field identifiers and heap IDs.

Update callers, tests, examples, installed consumers and documentation
to use `ZdfDB::Store`, `ZdfDB::Table`, `ZdfDB::Column` and the other
moved declarations. Qualify shared types such as `Zdf::TableKey` and
`Zdf::TblIOContext` with their defining namespace in adapter signatures.

Keep these additional declarations in `ZdfTypes.hh` for Parquet.

* `TableString`, `TableKey`, `Offset`, `MaxOffset` and `BlkOffset`
  identify the import destination, starting positions and failure location.
* `OpenEpoch` and `DefltEpoch` describe the epoch for imported timestamps.
  `ConvMode`, `WriteColumn` and `ColIndex` describe column bindings.
  Move the `ConvMode` enum implementation from `ZdfStore.cc` to `ZdfLib.cc`.
* `TblReaderContext` and `TblWriteContext` describe completed ranges and
  writes. Keep their supporting `Starts` and `NoCol` declarations,
  and the `Event` alias used by import diagnostics.

Move the remaining declarations to `zdf_db/src/ZdfDBTypes.hh`, including
the `ZdbTypes.hh` aliases, shard and column identities, block limits,
dictionary storage, open policy and database read results. Keep the
test-only positional lookup in the database API. Give moved declarations
the `ZdfDBLib.hh` export definitions. The core never includes a database
header. A Parquet translation unit can include the public database table header
without seeing the definition of `Store`.

### Native and stored tables

The two tables serve different purposes. A `ZdfDB::Table` binds a read
into a `Zdf::Table`. Its stored `ZdfDB::Column<Decoder>` can fill a
`Zdf::Column<T>`. Qualify native names even inside `ZdfDB` because the
local declarations hide imported names. Do the same in adapters that
also have a `Wire::Table` or a decoder named `Column`.

Move the native header with its span union, type-erased base, typed
columns, dictionaries, traits, owners and retain operation. Keep the
row count, capacity, published prefix and borrowed payload rules.
Arrow’s `BatchView` describes Arrow buffers. Parquet’s private `Batch`
keeps row-group coordinates and conversion outcomes alongside the native
table. Leave these format details in the adapters.

The [historical reader](../../../zdf_db/src/ZdfDBRead.hh) bundles database
cursors with scratch space in `ReadBatch`. Move those internals to
`zdf_db`. Extract the 32-row capacity that the Parquet writer uses from
`ReadBatch::Size` into `Zdf::ReadBatchSize` in `ZdfTypes.hh` and use it in both places. Leave the Parquet
decoder's independent page and batch limits unchanged. No additional
batch, row copy or change in buffer lifetime is needed.

### Parquet import

The first rows for a key supply constants. An existing table may also
determine the field order. Opening all tables before decoding would
lose this information. Keep the two existing asynchronous decisions in
[Import](../../../zdf_pq/src/ZdfPq.cc) and let the caller supply the
result of each one.

```text
decode next key ─► caller looks up table ─► check layout and constants
                                               │
                         compatible table ─────┤
                         missing or changed    │
                           └─► caller opens    │
                               with schema ────┘
                                               ▼
                         bind writer ─► write run ─► drain on key change
```

In [ZdfPq.hh](../../../zdf_pq/src/ZdfPq.hh), replace the store parameter
of `load` with a caller-supplied table callback and pass the codec
directory explicitly. Retain `LoadOptions`, `LoadReport` and the final
completion. Use a `ZmFn` callback whose completion supplies a
`ZmRef<ZdfDB::Table>`. The caller owns the store for the operation.

1. At the current lookup point, request the key without a schema. The
   caller returns the open table or a null reference on the key's shard.
   The importer runs its existing field matching and reuse checks.
2. If reuse fails, preserve the existing constant checks and release the
   old table. Request the same key with the version, assembled schema,
   effective epoch and first-row values. The caller performs the existing
   create-if-missing open. A null result here takes the existing
   incompatible-table error path.
3. Each request completes once. Retain the import job through the
   completion using the existing [ZmFn capture convention](../../../docs/framework.md#callbacks).
   Its schema, row and decoded spans remain valid until completion.
   Do not advance the reader while the caller or writer borrows them.
4. Keep writer admission, range submission, diagnostics, progress and
   stop order intact. Drain before switching keys. Keep the same cursor
   map for the entire file, including when a key recurs. Invoke the
   callback only where the importer previously opened a table.

### Parquet export

Replace the store and key in `save` with an open `ZmRef<ZdfDB::Table>`
and the codec directory. Keep the path, modes, completion and compression
default. The caller obtains the table and enters export on its shard.
Callers that already have the table can use it directly. A caller opening
by key reports a failed open through the existing completion before
starting export. Preserve invalid-option error delivery on the owning
shard without opening an output file.

Start [Export](../../../zdf_pq/src/ZdfPqWrite.cc) with that reference.
Keep the retained head calculation, captured logical end, schema binding,
range movement checks, page encoding and file completion unchanged.
Continue using `ZdfDB::Table::run` for subsequent reads and deferred errors.
Release the bound reader before reporting completion. Apply the same
API changes to `Test::measure` and `Test::saveAcrossEdit`.

### Build and test boundaries

The core exports its event and container dependencies. The native table
header uses foundation types directly. Removing its old library include
leaves no dependency from `zf` back to `zdf`. Move the native column test
with the header. Keep the Arrow round trip with a stored table in the
database test suite, so Arrow-only tests need no database. Parquet
callers own the codec path, lookup and creation.

## Alternatives Considered

* Keeping `Store` in core would preserve Parquet’s old signatures but
  would force Arrow users to install the database. The author excluded
  store access from both adapters.
* Making Parquet independent of `zdf_db` would require separating its
  file encoder from the existing bound reader. The author chose open
  tables so the existing read and write paths can stay in place.
* Leaving the native table in `zf` would reduce file moves. The author
  placed it in `zdf` with the shared table API. No other production
  header in `zf` requires it.

## Detailed Implementation Plan

Paths below start at the repository root. A destination path means
move the file, remove its old build entry and update all includes, links
and registrations. A split retains the source path for its core portion.
The rename tables and file lists form one implementation checklist.

### 1. Apply the rename inventory

Before editing, record the current test selection and baseline described
in step 7. Capture the inputs for the persistence and workload comparisons
before any targets or test names change.

The left column gives current names. All database declarations formerly
under `Zdf` move to `ZdfDB` unless the core list above retains them.
Qualify uses in other modules. Do not leave aliases or forwarding headers.

#### Native tables and columns

| Current | Destination | What moves |
| --- | --- | --- |
| `ZfArray<T>` | `Zdf::Column<T>` | Typed span, constructors, assignment, traits and indexing |
| `ZfVArray` | `Zdf::VColumn` | Type-erased base, owner, dictionary, capacity and retain operation |
| `ZfVArrayData` | `Zdf::VColumnData` | Span union with the existing alternative order |
| `ZfVColumns` | `Zdf::Columns` | Array of references to type-erased columns |
| `ZfVBatch` | `Zdf::Table` | Row count and native columns |
| `ZfArray_HH` | `ZdfTable_HH` | Header guard, with `ZdfLib.hh` replacing `ZfLib.hh` |

Apply these names to `ZmHeap` bases, `ZmHeapID` arguments, `ZuTraitsType`,
`ZuBaseTraits`, spans, union indices, owner references and dictionary
references. Keep the heap ID strings, including `ZfVArray`, `ZfVColumns`
and `ZfVBatch`, so existing tuning and heap accounting continue to work.
The only affected names in [zdf_arrow/itest/zdfarrowheaptest.cc](../../../zdf_arrow/itest/zdfarrowheaptest.cc)
are these string literals. Leave the test unchanged and run it against
the moved types.

#### Shared results, keys and bindings

| Current in `Zdf` | New in `Zdf` |
| --- | --- |
| `DFIOContext`, `DFReaderContext`, `DFWriteContext` | `TblIOContext`, `TblReaderContext`, `TblWriteContext` |
| `SeriesIOContext`, `SeriesIndex`, `NoSeries` | `ColIOContext`, `ColIndex`, `NoCol` |
| `FrameString`, `FrameKey` | `TableString`, `TableKey` |
| `WriteSeries` | `WriteColumn` |

Keep `Zdf::Offset`, `MaxOffset`, `BlkOffset`, `Starts`, `OpenEpoch`,
`DefltEpoch`, `ConvMode` and `Event`. Rename the per-column error position
in `TblWriteContext` from `series` to `column`. Keep the type widths,
sentinels, field order, defaults and operators. `ZdfDB::ReadCol` is the index
and destination buffer pair. The existing internal `ReadColumn` is a
different type that holds bound read operations.

#### Stored tables, columns and readers

Use `Table` and `Column` as full nouns. Use `Tbl` for `DF` and `Col`
for abbreviated column qualifiers. These choices distinguish the typed
`TableWriter<O>` from its underlying `TblWriter`.

| Current in `Zdf` | Destination in `ZdfDB` |
| --- | --- |
| `DataFrame`, `Series<Decoder>` | `Table`, `Column<Decoder>` |
| `DFWriter`, `FrameWriter<O>`, `DFReadFn` | `TblWriter`, `TableWriter<O>`, `TblReadFn` |
| `SeriesID`, `SeriesType`, `SeriesBlk` | `ColID`, `ColType`, `ColBlk` |
| `ReadSeries` | `ReadCol` |
| `SeriesValue`, `SeriesBuffer`, `SeriesOwner` | `ColValue`, `ColBuffer`, `ColOwner` |
| `SeriesTraits`, `SeriesTraits_`, `IsSeries` | `ColTraits`, `ColTraits_`, `IsColumn` |
| `SeriesInfo`, `SeriesRef`, `SeriesList` | `ColInfo`, `ColRef`, `ColList` under `Table` |
| `TimeSeries`, `SymSeries`, `StrSeries`, `ByteSeries` | `TimeColumn`, `SymColumn`, `StrColumn`, `ByteColumn` |
| `OpenDFFn`, `OpenSeriesFn` | `OpenTblFn`, `OpenColumnFn` |
| `DFTask`, `DFActiveMap`, `DFActiveMaps` | `TblTask`, `TblActiveMap`, `TblActiveMaps` |
| `FrameValueCode`, `FrameTimeFormat` | `TableValueCode`, `TableTimeFormat` in the store implementation |
| `FrameRow`, `FrameRef` | `TableRow`, `TableRef` within the existing scope |
| `Callbacks<O>::Tuple`, `TupleFn` | `Callbacks<O>::Row`, `RowFn` |
| `DB::Frame`, `DB::Series` | `DB::Table`, `DB::Column` with stable serialized names |
| `DB::FrameTable`, `DB::SeriesTable` | `DB::TableCatalog`, `DB::ColumnCatalog` for the derived Zdb table types |

The namespace move also applies to declarations whose short names stay
the same. Carry nested classes, friend declarations, out-of-line definitions,
reflection implementations, enum implementations and explicit
instantiations with the defining type.

* Storage includes `Store`, `StoreState`, `OpenMode`, `OpenFn`, `Shard`,
  `DictLimits`, `IDSize`, `IDSize_`, `IDString`, `DictString`, `CArray`,
  `BArray`, `BlkSize`, `MaxBlkCount`, `BlkCount` and `Float0`.
* Reads and writes include `Reader`, `Writer_`, `Writer__`, `RdrNode`,
  `RdrState`, `BoundRead`, `ReadBatch`, `ReadJoin`, `ReadSource`,
  `ReadLookup`, `ReadColumn`, `ReadColumns`, `ReadRange`, `ReadResult`,
  `LocateResult`, `FollowCtrl`, `BatchFn`, `ReadDoneFn`, `ErrorFn`,
  `CaughtUpFn`, `StopFn` and delivery pins.
* Storage internals include `Blk`, `BlkT`, `BlkCache`, `BlockIndex`,
  `Compression`, all encoder and decoder families, `Scale`, `Stats`,
  `StatsTree` and the test state, counts and callbacks. Keep the existing
  third-party tree specializations in their required namespaces.

#### Methods, members and local names

| Scope | Current | Replacement |
| --- | --- | --- |
| Store, all overloads | `openDF`, `openDF_`, `activeDF`, `publishDF`, `retireDF` | `openTbl`, `openTbl_`, `activeTbl`, `publishTbl`, `retireTbl` |
| Column lifecycle | `openSeries`, `openSeries_`, `makeSeries`, `insertSeries` | `openColumn`, `openColumn_`, `makeColumn`, `insertColumn` |
| Typed opens | `openTimeSeries`, `openSymSeries`, `openStrSeries`, `openByteSeries` | `openTimeColumn`, `openSymColumn`, `openStrColumn`, `openByteColumn` |
| Identifiers | `allocSeriesID`, `m_lastSeriesID`, `m_dfActive` | `allocColID`, `m_lastColID`, `m_tblActive` |
| Catalog access | `frameTbl`, `seriesTbl`, `m_frameTbl`, `m_seriesTbl` | `tblCatalog`, `colCatalog`, `m_tblCatalog`, `m_colCatalog` |
| Column access | `series(i)`, `series<S>(i)`, `dbSeries`, `m_dbSeries` | `column(i)`, `column<S>(i)`, `dbColumn`, `m_dbColumn` |
| Table access | `seriesIndex`, `seriesList`, `indexSeries`, `frameValues` | `colIndex`, `columns`, `indexColumns`, `tableValues` |
| Column operations | `dispatchSeries`, `editSeries`, `locateSeries`, `searchSeries` | `dispatchColumn`, `editColumn`, `locateColumn`, `searchColumn` |
| Table helpers | `frameDirect`, `frameID`, `framePrefix`, `checkedFrames`, `trustedFrames` | `tableDirect`, `tableID`, `tablePrefix`, `checkedTables`, `trustedTables` |
| Row delivery | `tupleFn`, `onTuple`, `beginTuple`, `appendTuple`, `rejectTuple` | `rowFn`, `onRow`, `beginRow`, `appendRow`, `rejectRow` |
| Ownership | `frameOwner`, `m_frameOwner`, `m_frameIndex`, `m_seriesIndex` | `tableOwner`, `m_tableOwner`, `m_tblIndex`, `m_colIndex` |
| Locals and members | `frame`, `frames`, `df`, `series`, `tuple`, `tuples` | `table`, `tables`, `tbl`, `column` or `columns` by cardinality, `row`, `rows` |
| Adapter roles | `Role::Series`, `isSeries`, `Test::Tuple` | `Role::Column`, `isColumn`, `Test::Row` |

Apply the local rule to member prefixes, template parameters and test
helpers. For instance, `m_frame` becomes `m_table`, `m_tuple` becomes
`m_row`, `Series_` becomes `Column_`, `openTestSeries` becomes
`openTestColumn`, `CheckedTuple` becomes `CheckedRow` and `DecimalFrame`
becomes `DecimalTable`. Distinguish a database table from an existing
Zdb table variable with `catalog` or `dbTable`. Use qualified native
types in templates and callbacks to avoid lookup ambiguity.

#### Test helpers and generated names

| Scope | Current | Replacement |
| --- | --- | --- |
| Fixture types | `DF`, `FrameValues`, `FrameTuple`, `DirectFrame`, `LegacyFrame` | `Tbl`, `TableValues`, `TableRow`, `DirectTable`, `LegacyTable` |
| Column fixtures | `DecimalSeries`, `IntSeries`, `TestSeries`, `LastSeriesID` | `DecimalColumn`, `IntColumn`, `TestColumn`, `LastColID` |
| Row fixtures | `ConstantTuple`, `ExtendedTuple`, `HistoricalTuple`, `IDTuple`, `IntegerTuple` | `ConstantRow`, `ExtendedRow`, `HistoricalRow`, `IDRow`, `IntegerRow` |
| Row assertions | `SourceTuple`, `TimedCheckedTuple`, `WrongTuple`, `TupleData`, `TupleField`, `TupleResult` | `SourceRow`, `TimedCheckedRow`, `WrongRow`, `RowData`, `RowField`, `RowResult` |
| Helpers | `openFrame`, `checkFrame`, `appendSeries`, `followSeries`, `nextTuple`, `writeFaultTuple` | `openTable`, `checkTable`, `appendColumn`, `followColumn`, `nextRow`, `writeFaultRow` |
| Generated catalog rows | `FrameTable_Row`, `SeriesTable_Row` | `TableCatalog_Row`, `ColumnCatalog_Row` via `ZdbTableDerive` |
| Guards | `Zdf_HH`, `ZdfSeries_HH`, `ZdfStore_HH` | `ZdfDBTable_HH`, `ZdfDBColumn_HH`, `ZdfDBStore_HH` |
| Database exports only | `ZdfAPI`, `ZdfExplicit`, `ZdfExtern`, `Zdf_EXPORTS` | `ZdfDBAPI`, `ZdfDBExplicit`, `ZdfDBExtern`, `ZdfDB_EXPORTS` |
| Store includes and log category | `<zof/ZdfStore.hh>`, `ZdfStore` | `<zof/ZdfDBStore.hh>`, `ZdfDBStore` |
| Store test and registration | `ZdfStoreTest` | `ZdfDBStoreTest` |
| Test targets and registrations | `ZfArrayTest`, `ZdfSeriesTest`, `ZdfWriteSeriesTest`, `ZdfArrowFrameTest` | `ZdfTableTest`, `ZdfColumnTest`, `ZdfWriteColumnTest`, `ZdfArrowTableTest` |

Use the same replacements in test initialization strings, log categories
and selectors. Update store callers, including the installed storage
consumer, to include `<zof/ZdfDBStore.hh>` and use `ZdfDB::Store`.
Remove the old header from the install list.
Keep the Arrow test's handle alias distinct from both table classes by
renaming its local `Frame` alias to `TableRef`.

#### Names that carry a different contract

* Preserve stored table IDs including `zdf.frame` and `zdf.series`,
  reflection names such as `Zdf.DB.fbs.Frame` and `Zdf.DB.fbs.Series`,
  schema field names including `seriesID`, saga identifiers, schema JSON,
  codec names, existing configuration and heap IDs. Keep reflected fields
  and their accesses spelled consistently. Check generated metadata before
  accepting any internal rename.
* Keep `ZfVFieldProp::Series()` and the `(Series)` reflection attribute,
  `ZfVTuple`, `ZfTupleAccess`, `ZuTuple`, `ZuFwdTuple`, `ZuStructTuple`
  and `ZdbTable<T>::Tuple`. These belong to other libraries. Preserve
  actual Arrow record batches, IPC frames and Parquet row groups.
* Keep `Zdf`, `ZdfDB`, `ZdfArrow`, `ZdfPq`, the module selectors,
  `Z_DF_TEST`, `Zdf_TEST` and `ZDF_*` environment names. Match identifier
  components, so `hasIDField` is unaffected. Preserve the time-series
  database term where it describes the workload.

### 2. Move the native table and its test

Make this the first working slice. Keep the existing database library
working during the move. Update every consumer of the old native types
in steps 3–5 in the same change. Do not keep a temporary copy in `zf`.

| Current path | Destination or action | Reason |
| --- | --- | --- |
| `zf/src/ZfArray.hh` | `zdf/src/ZdfTable.hh` | Move the native table and column definitions using the first rename table. |
| `zf/src/CMakeLists.txt` | Edit in place | Remove the old header from the installed SDK. |
| `zf/test/ZfArrayTest.cc` | `zdf/test/ZdfTableTest.cc` | Rename the test target to `ZdfTableTest`. Retain capacity, lifetime, dictionary and assertion cases. |
| `zf/test/CMakeLists.txt` | Edit in place | Remove the moved test so `zf` stays independent. |
| `zf/test/README.md` | Edit in place | Transfer coverage notes to the core test guide. |
| `zf/README.md` | Edit in place | Move the native array examples into the core table guide and update the reference. |
| `zdf/src/CMakeLists.txt` | Edit in place | Install the new header. After the split compile only `ZdfLib.cc` and publish `ZdfLib.hh`, `ZdfTypes.hh` and `ZdfTable.hh`. |
| `zdf/test/CMakeLists.txt` | Edit in place | Register the moved test against `Zdf`. Transfer database targets and backend setup to step 4. |
| `zdf/test/README.md` | Edit in place | Describe the database-free native test. Transfer existing storage coverage to the database module. |

Stage the native header and all current users together. During this first
slice only, the old stored types still have their original names. Apply
the database and context renames after the native test passes.

**Handoff.** Compare the old and new native test cases. Check header
ownership and all direct users. Build the native test incrementally in
the current configuration. Confirm the `zf` target graph has no `df` edge.

### 3. Split the libraries and migrate the database implementation

Complete steps 3–5 as one coordinated change before rebuilding dependents.
Apply the namespace and symbol inventory while moving each file. Update
guards, component library includes, constructors, destructors, template
qualifiers, ADL hooks, export attributes and direct includes together.
Keep a single definition of every exported object.

Every C++ source and header in `zdf_db/src` uses the `ZdfDB` prefix,
including the private `ZdfDBTest.hh`. Derive each guard from the new
basename, for example `ZdfDBRead_HH`. Update guarded includes, source
lists, installed paths, test fixtures, examples and documentation links
to use the exact destination names below. Include `ZdfDBLib.hh` for
database exports. Keep `ZdfTable.hh` and `ZdfTypes.hh` for native tables
and shared types owned by the core.

| Current path | Destination or action | Reason |
| --- | --- | --- |
| `zdf/src/ZdfTypes.hh` | Edit in place | Keep the core list above and remove `ZdbTypes.hh`. Include the direct dependencies for events, enums, strings, arrays, dates and unions. |
| `zdf/src/ZdfLib.hh` | Edit in place | Retain `ZdfAPI` and its companion macros for core symbols only. |
| `zdf/src/ZdfLib.cc` | Edit in place | Keep the version marker, define `ConvMode` here and move database test state out. |
| New | `zdf_db/src/ZdfDBTypes.hh` | Include core types and own the database vocabulary and Zdb identifier aliases. |
| New | `zdf_db/src/ZdfDBLib.hh` | Define `ZdfDBAPI`, `ZdfDBExtern`, `ZdfDBExplicit` and the export switch `ZdfDB_EXPORTS`. |
| New | `zdf_db/src/ZdfDBLib.cc` | Define the database version marker and the existing conditional `ZdfDB::testState()`. |
| New | `zdf_db/src/CMakeLists.txt` | Build `ZdfDB` with the moved sources, public headers and private test header. Install the notices with the runtime. |
| `zdf/src/Zdf.hh` | `zdf_db/src/ZdfDBTable.hh` | Declare the stored table, row callbacks, typed writer and bulk writer. Include the native table directly. |
| `zdf/src/Zdf.cc` | `zdf_db/src/ZdfDBTable.cc` | Migrate table mapping, column bindings, row writes and insertion while preserving batch admission. |
| `zdf/src/ZdfSeries.hh` | `zdf_db/src/ZdfDBColumn.hh` | Move stored column templates, readers, writers, retention and time conversion. |
| `zdf/src/ZdfSeries.cc` | `zdf_db/src/ZdfDBColumn.cc` | Move block submissions, enum definitions and all explicit instantiations with their templates. |
| `zdf/src/ZdfStore.hh` | `zdf_db/src/ZdfDBStore.hh` | Own store opens, catalogs and stored column template definitions. Include the new database table header. |
| `zdf/src/ZdfStore.cc` | `zdf_db/src/ZdfDBStore.cc` | Update catalog operations, shard dispatch, table lifetime and reflection definitions. Remove the core conversion enum definition. |
| `zdf/src/ZdfRead.hh` | `zdf_db/src/ZdfDBRead.hh` | Use the new read bindings, native columns and callbacks. Keep database cursors and use the shared 32-row capacity. |
| `zdf/src/ZdfRead.cc` | `zdf_db/src/ZdfDBRead.cc` | Update historical reads, joins and live projections without changing delivery or release order. |
| `zdf/src/ZdfString.hh` | `zdf_db/src/ZdfDBString.hh` | Rename dictionary, text and byte columns and their references. |
| `zdf/src/ZdfString.cc` | `zdf_db/src/ZdfDBString.cc` | Migrate dictionary row access and label handling. |
| `zdf/src/ZdfSchema.hh` | `zdf_db/src/ZdfDBSchema.hh` | Move the catalog declarations and reflection bindings together, preserving storage identifiers. |
| `zdf/src/ZdfBlk.hh` | `zdf_db/src/ZdfDBBlk.hh` | Keep block caches, pins and typed endpoints with the database. |
| `zdf/src/ZdfBytes.hh` | `zdf_db/src/ZdfDBBytes.hh` | Move direct byte encoding with stored columns. |
| `zdf/src/ZdfCompress.hh` | `zdf_db/src/ZdfDBCompress.hh` | Keep the existing integer, decimal and floating codecs in the database library. |
| `zdf/src/ZdfScale.hh` | `zdf_db/src/ZdfDBScale.hh` | Move scale conversion and its test hooks with those codecs. |
| `zdf/src/ZdfStats.hh` | `zdf_db/src/ZdfDBStats.hh` | Move statistics and include the tree from its installed header path. |
| `zdf/src/ZdfStatsTree.hh` | `zdf_db/src/ZdfDBStatsTree.hh` | Update the file annotation and guard while preserving the adapted tree implementation. |
| `zdf/src/ZdfTest.hh` | `zdf_db/src/ZdfDBTest.hh` | Keep database probes private and export them from the instrumented database library. |
| `zdf/src/LICENSE.GPL-3.0` | `zdf_db/src/LICENSE.GPL-3.0` | Ship the existing license with the tree. |
| `zdf/src/LICENSE.GCC-exception-3.1` | `zdf_db/src/LICENSE.GCC-exception-3.1` | Ship the existing exception with the tree. |
| `zdf/src/NOTICE.txt` | `zdf_db/src/NOTICE.txt` | Update the referenced filename to `ZdfDBStatsTree.hh` and retain the attribution. |

Keep `ZdfDBTable.hh` usable from Parquet without including `ZdfDBStore.hh`.
Store-dependent template definitions remain with store users. If a
Parquet call instantiates one, put that specific instantiation in the
database library. Do not expose store internals to solve an include error.

**Handoff.** Inspect the public include graph, enum and DLL ownership,
reflection names, stored field order and template instantiations.
Compare database operations and reference lifetimes with the old code.
Resolve changes introduced by the split before continuing.

### 4. Move database exercises with their targets

Keep the database examples, test fixtures, integration programs and
make entry points together. Target names follow renamed test basenames.
Retain current invocation names for unrenamed programs.

| Current path | Destination or action | Reason |
| --- | --- | --- |
| Copy `zdf/Makefile` | `zdf_db/Makefile` | Keep module-local make selection in both modules. |
| Copy `zdf/test/Makefile` | `zdf_db/test/Makefile` | Keep both unit suites selectable from their own directories. |
| Split `zdf/test/CMakeLists.txt` | `zdf_db/test/CMakeLists.txt` | Link stored table, column, stats and codec cases to `ZdfDB` and preserve serial and plugin settings. Register the Arrow table client here. |
| Split `zdf/test/README.md` | `zdf_db/test/README.md` | Document the transferred cases, new target names and store setup. |
| `zdf/test/ZdfCompressTest.cc` | `zdf_db/test/ZdfCompressTest.cc` | Use the database codecs and existing byte fixtures. |
| `zdf/test/ZdfFloatTest.cc` | `zdf_db/test/ZdfFloatTest.cc` | Exercise floating columns and projected table reads. |
| `zdf/test/ZdfOpenFailureTest.cc` | `zdf_db/test/ZdfOpenFailureTest.cc` | Preserve failed open, allocation and recovery coverage. |
| `zdf/test/ZdfSeriesTest.cc` | `zdf_db/test/ZdfColumnTest.cc` | Exercise stored column reads, writes, purge and cancellation. |
| `zdf/test/ZdfStatsTest.cc` | `zdf_db/test/ZdfStatsTest.cc` | Exercise statistics under their new owner. |
| `zdf/test/ZdfStoreTest.cc` | `zdf_db/test/ZdfDBStoreTest.cc` | Update catalog and typed table callers and assertions. |
| `zdf/test/ZdfTest.cc` | `zdf_db/test/ZdfTest.cc` | Migrate native table bindings, retention and notifications. |
| `zdf/test/ZdfTestBatch.hh` | `zdf_db/test/ZdfTestBatch.hh` | Construct native tables and columns for database and Arrow tests. |
| `zdf/test/ZdfTestCf.hh` | `zdf_db/test/ZdfTestCf.hh` | Share database configuration with the moved tests and Parquet. |
| `zdf/test/ZdfWriteSeriesTest.cc` | `zdf_db/test/ZdfWriteColumnTest.cc` | Exercise column bindings, positional writes, replay and null padding. |
| `zdf/itest/CMakeLists.txt` | `zdf_db/itest/CMakeLists.txt` | Link the persistence test to `ZdfDB` and retain plugin paths, test properties and SQLite prerequisites. |
| `zdf/itest/zdffailingcodec.cc` | `zdf_db/itest/zdffailingcodec.cc` | Keep the injected failure module with the persistence test. |
| `zdf/itest/zdfpersistencetest.cc` | `zdf_db/itest/zdfpersistencetest.cc` | Migrate open, save, recovery and cross-process assertions without changing fixtures. |
| `zdf/example/CMakeLists.txt` | `zdf_db/example/CMakeLists.txt` | Link all four example targets to the database and memory backend. |
| `zdf/example/README.md` | `zdf_db/example/README.md` | Update module paths, prerequisites and table terminology. |
| `zdf/example/zdfexample.hh` | `zdf_db/example/zdfexample.hh` | Migrate shared store setup and schema bindings. |
| `zdf/example/zdffollow.cc` | `zdf_db/example/zdffollow.cc` | Use the renamed live row callbacks. |
| `zdf/example/zdfimport.cc` | `zdf_db/example/zdfimport.cc` | Migrate the import example to open tables and column bindings. |
| `zdf/example/zdfprojection.cc` | `zdf_db/example/zdfprojection.cc` | Use the new names for projected row reads. |
| `zdf/example/zdfread.cc` | `zdf_db/example/zdfread.cc` | Use the renamed stored table and column readers. |

**Handoff.** Verify that each old database test is registered once,
including its test data, failure plugins and backend. The core suite
must select only the native test. Keep the original persistence data
available for the final comparison.

### 5. Update adapters and their callers

#### Arrow

Keep the existing public operation names, batch sizes, conversion logic,
buffer ownership and IPC layout. Migrate the following files in place
except for the stored table round trip.

| Current path | Destination or action | Reason |
| --- | --- | --- |
| `zdf_arrow/src/ZdfArrow.hh` | Edit in place | Include `ZdfTable.hh` and use the native table, column and result types in the public interface. |
| `zdf_arrow/src/ZdfArrow_.hh` | Edit in place | Update internal native column parameters. |
| `zdf_arrow/src/ZdfArrowConvert.cc` | Edit in place | Use the renamed type-erased columns and per-column conversion counts. |
| `zdf_arrow/src/ZdfArrowDictionary.cc` | Edit in place | Migrate label owners and native output tables without changing dictionary lifetime. |
| `zdf_arrow/src/ZdfArrowFile.cc` | Edit in place | Migrate file reader and writer table signatures and results. |
| `zdf_arrow/src/ZdfArrowIPC.hh` | Edit in place | Migrate IPC binding types and result references. |
| `zdf_arrow/src/ZdfArrowStream.hh` | Edit in place | Update stream state and native table references. |
| `zdf_arrow/src/ZdfArrowStream.cc` | Edit in place | Update stream definitions, completion and counts. |
| `zdf_arrow/src/ZdfArrowWire.hh` | Edit in place | Use qualified native types alongside the wire table alias. |
| `zdf_arrow/src/ZdfArrowWire.cc` | Edit in place | Use the moved span union in layout and dictionary checks. |
| `zdf_arrow/test/ZdfArrowTest.hh` | Edit in place | Build native test tables and typed columns through `Zdf`. |
| `zdf_arrow/test/ZdfArrowConvertTest.cc` | Edit in place | Use `TblIOContext` for expected adjustments. |
| `zdf_arrow/test/CMakeLists.txt` | Edit in place | Remove the stored table case and its database and Zi test setup. |
| `zdf_arrow/test/ZdfArrowFrameTest.cc` | `zdf_db/test/ZdfArrowTableTest.cc` | Rename the executable to `ZdfArrowTableTest`. Update fixture paths, table opens, writer bindings and row counts. Include the Arrow test helper from its original directory. |

#### Parquet

The following argument lists specify the changed API. Keep current
passing conventions for unchanged arguments. Pass the codec directory
as `Zi::Path` and the open table as `ZmRef<ZdfDB::Table>`. Use the existing
`ZmFn` single-object capture form for the resolver and completion.

| Operation | New arguments in order |
| --- | --- |
| `load` | path, codec directory, `ResolveFn`, load options, completion |
| `ResolveFn` | table key, version, nullable schema, epoch, borrowed first-row values, table completion |
| `save` | path, codec directory, open table, modes, completion, compression (default Snappy) |
| `Test::measure` | path, codec directory, `ResolveFn`, load options, probe, completion |
| `Test::saveAcrossEdit` | path, codec directory, open table, edit callback, completion |

Use a null schema for lookup. The caller passes the key and completion
to `Store::openTbl`. For a supplied schema, use the versioned overload
with `OpenMode::CreateIfMissing`, epoch and values. Reuse the database
table completion type by defining `ZdfDB::OpenTblFn` at namespace scope
in the public database table header and using it in `Store`. Never
include the store header to obtain a nested alias. Pass the key by
value, the schema as `ZfVSchema *` and values as `const void *`. The
importer owns both borrowed objects. A completion consumes one request.
Keep the caller's store alive until final completion.

| Current path | Destination or action | Reason |
| --- | --- | --- |
| `zdf_pq/src/ZdfPq.hh` | Edit in place | Include `ZdfDBTable.hh` for the public table and completion. Declare the new signatures, remove store declarations and migrate diagnostics, keys, modes and test bindings. |
| `zdf_pq/src/ZdfPq.cc` | Edit in place | Replace the stored reference with the caller resolver. Keep both request sites, per-key positions, write completion and error order. Use `result.column` for diagnostic mapping. |
| `zdf_pq/src/ZdfPqWire.hh` | Edit in place | Include the new native header and expose the same borrowed native table in the private batch. |
| `zdf_pq/src/ZdfPqRead.cc` | Edit in place | Publish the renamed typed columns and native table over the same backing arrays. |
| `zdf_pq/src/ZdfPqWrite.cc` | Edit in place | Remove store access and key-based reopen. Retain the open table, call the existing start path on its shard, and use the shared capacity and renamed results. |
| New | `zdf_pq/test/ZdfPqTestStore.hh` | Share store-backed resolution and table opens across the unit and persistence test callers. |
| `zdf_pq/test/ZdfPqLoadTest.cc` | Edit in place | Use `ZdfDBTest.hh` for probes and `zdf_db/test/ZdfTestCf.hh` for configuration. Supply lookup and creation from the fixture, pass codec paths and export open tables. Retain recurring keys, failures, resume, conversion and test probe cases. |
| `zdf_pq/itest/zdfpqpersistencetest.cc` | Edit in place | Include `ZdfDBTest.hh` for probes and update all load, save and edit callers. Preserve SQLite process boundaries and measurement intervals. This driver also serves interoperability tests. |
| `zdf_pq/README.md` | Edit in place | Document the resolver, key changes, borrowed values, open-table export and completion obligations. |
| `zdf_pq/itest/README.md` | Edit in place | Update persistence cases and table vocabulary. |
| `zdf_pq/interop/README.md` | Edit in place | Update the database side of the peer workflow without changing the peer. |

**Handoff.** Inspect preprocessed adapter dependencies for store headers,
including instrumented code. Check that the resolver is called only at
the previous lookup and creation sites. A run that spans batches retains
its writer. A change of key drains it before another request. No database
work is introduced into Arrow or the Parquet page decoder.

The reader continues to use the same codec lookup directory as the
writer. For calls that used to save by key, the caller starts the same
lookup on the same shard. Enter the existing export path directly in the
open callback. Keep the invalid-mode and invalid-codec checks before
file creation. Preserve failure precedence for callers that validate
before lookup. Test both null lookup and failed creation separately.

### 6. Register targets, install files and document usage

Apply these graph changes when moving each target. The database test
suite may depend on Arrow. The production database library has no such
dependency.

| Selector | Library and installed target | Public dependencies | Private or role dependencies |
| --- | --- | --- | --- |
| `df` | `Zdf`, `Z::df` | `e` | Native table test only |
| `df_db` | `ZdfDB`, `Z::df_db` | `df`, `db` | Private `comp`. Unit tests use `df_arrow`, `db_mem` and the three codecs. Integration uses `db_sl` and the codecs. Examples use `db_mem`. |
| `df_arrow` | `ZdfArrow`, `Z::df_arrow` | `df`, `i` | Keep private `fb` and `comp` and current codec roles. Remove the unit dependency on `db_mem`. |
| `df_pq` | `ZdfPq`, `Z::df_pq` | `df`, `df_db` | Retain private `comp`, runtime codec plugins and existing backend test roles. |

Keep the public `-fwrapv` option and pkg-config flag on `df` so both
adapters and the database inherit the existing flag. Keep `Z_DF_TEST`
on the core build interface because both adapters have conditional
instrumentation. The private test header and state belong to `df_db`.

| Current path | Destination or action | Reason |
| --- | --- | --- |
| `cmake/ZComponents.cmake` | Edit in place | Add `df_db` after `df`, before Parquet. Apply the graph and role dependencies above. |
| `cmake/ZTests.cmake` | Edit in place | Place `df_db` after `df` in the explicit make suite order. |
| `scripts/zconfig-components.txt` | Edit in place | Describe the core, database and adapter choices using table terminology. |
| `packaging/LinuxSDK.cmake` | Edit in place | Select the tree license metadata only for `df_db`. |
| `packaging/source-archive` | Edit in place | Collect the three notice files from the new source paths. |
| `packaging/debian/verify-sdk` | Edit in place | Verify notices under `libzof-df-db` against `zdf_db/src`. |
| `packaging/windows/verify-sdk.ps1` | Edit in place | Use the new manifest selector and notice directory. |
| `packaging/tests/storage/CMakeLists.txt` | Edit in place | Select `df_db`, link `ZdfDB` through both discovery modes and update the backend link and test timeout. |
| `packaging/tests/storage/df.cc` | `packaging/tests/storage/df_db.cc` | Exercise the installed database store, typed columns and codec APIs under the database selector. |
| `zdf/README.md` | Edit in place | Describe the core, table ownership and I/O results. Split out the database guide. |
| New | `zdf_db/README.md` | Carry over storage setup, persistence, reads, writes, column types, statistics and examples. |
| `zdf/EGM.md` | Edit in place | Describe native tables and shared adapter dependencies. |
| `zdf/src/EGM.md` | Edit in place | Keep only core declarations, owners and results. |
| New | `zdf_db/EGM.md` | Transfer database boundaries and lifecycle rules. |
| New | `zdf_db/src/EGM.md` | Transfer persistence, cursor, shard and writer invariants with updated references. |
| `zdf/TODO` | `zdf_db/TODO` | Keep existing database notes with their owner. No TODO item becomes implementation scope. |
| `README.md` | Edit in place | Separate the module entries and correct database and adapter descriptions. |
| `docs/framework.md` | Edit in place | Update the native table and database usage guide, links and API names. |
| `docs/z_stl_boost_folly_bde_rust.md` | Edit in place | Update the comparison table and links to the new header owners. |
| `docs/dependencies.md` | Edit in place | Explain the different adapter dependency graphs. |
| `docs/zconfig.md` | Edit in place | Document the selectors for native tables, stored tables and adapters. |
| `docs/testing.md` | Edit in place | Direct database round-trip users to the database suite and distinguish Arrow-only checks. |
| `docs/rebuilding.md` | Edit in place | Refer to the database module for storage rebuilds. |
| `zdb/src/Zdb.hh` | Edit in place | Update the explanatory comment on stored columns only. Keep the reflection contract intact. |
| `zdf_arrow/README.md` | Edit in place | Update native signatures and counter links in the existing local guide. This path is ignored in the current checkout. |

Install the three notice files under `libzof-df-db` in component
`runtime-df_db`. Keep the core and database export sets separate. The
existing target machinery supplies installed CMake and pkg-config entries.
Check both rather than adding a parallel registration mechanism.

### 7. Verify the split

Use the [current build configuration](../../../skills/build-and-test/SKILL.md)
and its existing artifacts. Capture the relevant existing test results,
persistence fixtures and workload counters before changing code. Use
[the build guide](../../../docs/build.md) and [test guide](../../../docs/testing.md).
Batch incremental work at the native and final milestones. Select missing
components through `zconfig.sh` with the same compiler and flags. Defer
dependent rebuilds to this final milestone. Do not introduce another
compiler, platform or optimization profile.

1. **Ownership and names.** Compare the manifests with tracked sources
   and installed headers. Search live code, tests and guides for the old
   header, qualified types, callbacks and open calls. Classify remaining
   hits against the explicit exceptions above. Check that every database source and header starts with `ZdfDB`
   and that no old database header is installed. Check both exported and
   imported symbols. Neither adapter may call the store, including its
   test hooks. Use the current include graph and linked libraries to
   verify the boundary.
2. **Installation.** Stage a fresh prefix with only the Arrow production
   dependency closure. Compile, link and run an external consumer of
   `ZdfArrow.hh` and `ZdfTable.hh` using only that prefix. Exchange a
   native table. Check for stale headers, `db` and `df_db` in the exported
   targets, pkg-config requirements and loaded libraries. Exercise
   `packaging/tests/storage` in both discovery modes with a combined
   installation. Verify the notices against the moved originals.
3. **Tests.** Run selected `zf`, `zdf`, `zdf_db`, `zdf_arrow` and `zdf_pq`
   unit suites, the database and adapter integration suites, both existing
   interoperability suites with their peers and the four database examples.
   Use `make test` and `make itest` for the configured selection. Check the
   suite manifest and report any unavailable peers or skipped cases.
   Preserve existing checks for dictionaries, borrowed spans, repeated
   keys, missing tables, schema changes, conversion counts, insertions
   during export, null padding and restart. Read pre-split data with the
   moved database code. Compare values, catalog metadata and file output.
4. **Regression limits.** Compare like-for-like timings and existing
   allocation, copy, binding, range and progress counters on identical
   data. Include table lookup in end-to-end measurements on both sides.
   Inspect completion order, shard affinity and release after failures.
   Investigate any regression before acceptance. Use Valgrind only for
   memory debugging or the final leak and corruption check. Leave
   unrelated findings outside this refactor.
5. **Review.** At each handoff review the changed declarations against
   [engineering priorities](../../../docs/guidelines.md),
   [C++ rules](../../../docs/cpp.md), [naming](../../../docs/style.md),
   [framework conventions](../../../docs/framework.md),
   [I/O lifetime](../../../docs/io.md) and [audit flags](../../../skills/audit/SKILL.md).
   Repair violations introduced by the slice. Run `scripts/zverify` on
   changed paths and `git diff --check`. Record which checks ran, their
   results and any missing verification in the phase index.

*Drafted with EGM*
