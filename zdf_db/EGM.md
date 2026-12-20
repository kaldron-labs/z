# ZdfDB

## Overview

Runtime tables with compressed columns, timestamps, historical and live
readers, and statistics over Zdb storage.

## Subdirectories & Boundaries

- [src](./src/EGM.md): storage integration, codecs, readers/writers, and statistical structures.

## Interface

`Store` opens named `Column` and catalogued `Table` instances; `Stats` and `StatsTree` provide incremental aggregation and ordering. [src/ZdfDBStore.hh:Store] [src/ZdfDBColumn.hh:Column] [src/ZdfDBTable.hh:Table] [src/ZdfDBStats.hh:Stats]

## Invariants

- One catalog row identifies a table by namespace and name. A standalone
  name identifies one column on its owning shard across all types and
  predictors. Wait for creation before reopening the name.
  [src/ZdfDBStore.cc:Store::Open] [src/ZdfDBStore.hh:Store::openColumn]
- `Store::dbCf` registers eight tables and returns the `DictLimits` passed
  to `Store::init`. Register the eight block saves with `Store::addSagas`
  before starting `ZdbSagaDB`. Open standalone labels with `openSymColumn` or declare
  a `String` column field in any key. An unkeyed `String` column stores
  direct text. A `Bytes` column stores direct binary. All three reject
  `Index`, `Delta` and `Delta2`. [src/ZdfDBString.hh:SymColumn]
- `openStrColumn` and `openByteColumn` accept `Compression::T` for future
  writes. `Store::init` accepts a plugin directory. Direct values up to
  4,093 bytes use per-value tags and fall back to raw on ties or expansion.
  Dataframe direct fields use raw. Zero length means null for all three
  representations. [src/ZdfDBStore.hh:Store] [src/ZdfDBBytes.hh]
- Each symbol column retains one dictionary through prefix purge. Exceeding its
  entry or text budget rejects a new label before any column advances.
  Reopening under a smaller budget than stored usage fails. Copy borrowed
  text and binary data before the table callback returns, including
  bulk completion. The same lifetime applies to standalone direct spans.
  [src/ZdfDBString.cc:SymColumn::load] [src/ZdfDBRead.hh:RowFn]
- Followers selecting column indexes receive a callback-scoped `ZfVTuple`.
  Followers supplying `ReadCol` buffers receive a `ReadRange` for each
  aligned batch. Series readers receive individual values.
  [src/ZdfDBRead.cc:FollowCtrl::project] [src/ZdfDBRead.hh:BatchFn]
- Each reader and writer retains its own field mapping. Keep any supplied
  schema alive through completion and respect shard affinity.
  [src/ZdfDBTable.hh:Table::Mapping] [src/ZdfDBColumn.hh:Column]
- Scalar signed and unsigned integer fields use signed `int128_t` column and
  ordered keys. Readers map nulls to each field's sentinel and reject
  unrepresentable projections. A non-null `UInt128` greater than 2¹²⁷−1
  fails before any column advances. Once appending starts, a write failure
  can leave column at different logical offsets.
  [src/ZdfDBTable.cc:TblWriter::write] [src/ZdfDBTable.cc:Table::Mapping::populate]
- `locate()` requires nondecreasing values. A successful purge advances
  the logical head while leaving the physical block rows in storage.
  [src/ZdfDBRead.cc:Table::readBy] [src/ZdfDBColumn.hh:Series::purge]

- `WriteColumn` binds physical slots in a borrowed `Zdf::Table` layout to
  destination column and conversion modes. The writer retains input columns
  through use and releases them before completion. Reads publish a common
  prefix into owned spans in table order. [src/ZdfDBTable.hh:TblWriter] [src/ZdfDBRead.cc:ReadJoin]
- Replay a known positional append at its original destination after recovery.
  Each column skips its covered prefix. Unequal ends block joined reads.
  Interrupted edits require operational repair. [src/ZdfTypes.hh:TblWriteContext]
- `TblIOContext` carries conversion counts, row progress and the first
  error. The bulk reader owns `TblReaderContext` with its next undelivered
  offset. Direct payloads and concurrent fills share shard limits.
  [src/ZdfTypes.hh:TblIOContext] [src/ZdfDBRead.hh:FollowCtrl]

## Side Effects

Creates and updates Zdb metadata/payload rows, posts shard work, mutates compressed blocks, and invokes reader/writer callbacks. [src/ZdfDBStore.cc:Store::Open] [src/ZdfDBColumn.hh:Series::saveBlk] [src/ZdfDBColumn.hh:Series::write_notify]

## Verification

From the configured repository root, run `make -j8 && make -C zdf test`. Run `make -C zdf itest` for cross-process SQLite persistence.
