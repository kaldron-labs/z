# Zdf

## Overview

Runtime dataframes with compressed series, timestamps, historical and live
readers, and statistics over Zdb storage.

## Subdirectories & Boundaries

- [src](./src/EGM.md): storage integration, codecs, readers/writers, and statistical structures.

## Interface

`Store` opens named `Series` and catalogued `DataFrame` instances; `Stats` and `StatsTree` provide incremental aggregation and ordering. [src/ZdfStore.hh:Store] [src/ZdfSeries.hh:Series] [src/Zdf.hh:DataFrame] [src/ZdfStats.hh:Stats]

## Invariants

- One catalog row identifies a dataframe by namespace and name. A standalone
  name identifies one series on its owning shard across all types and
  predictors. Wait for creation before reopening the name.
  [src/ZdfStore.cc:Store::Open] [src/ZdfStore.hh:Store::openSeries]
- `Store::dbCf` registers seven tables and returns the `DictLimits` passed
  to `Store::init`. Open standalone labels with `openStringSeries` or declare
  a `String` field marked `Series`. Applications supply UTF-8 without a BOM.
  Empty means null. Other labels compare byte for byte. String series
  reject `Index`, `Delta` and `Delta2`. [src/ZdfString.hh:StringSeries]
- Each series retains one dictionary through prefix purge. Exceeding its
  entry or text budget rejects a new label before any series advances.
  Reopening under a smaller budget than stored usage fails. Copy borrowed
  text before the callback returns, including the completion callback
  for bulk reads. [src/ZdfString.cc:StringSeries::load] [src/ZdfRead.hh:TupleFn]
- Followers selecting series indexes receive a callback-scoped `ZfVTuple`.
  Followers supplying `ReadSeries` buffers receive a `ReadRange` for each
  aligned batch. Series readers receive individual values.
  [src/ZdfRead.cc:FollowCtrl::project] [src/ZdfRead.hh:BatchFn]
- Each reader and writer retains its own field mapping. Keep any supplied
  schema alive through completion and respect shard affinity.
  [src/Zdf.hh:DataFrame::Mapping] [src/ZdfSeries.hh:Series]
- Scalar signed and unsigned integer fields use signed `int128_t` series and
  ordered keys. Readers map nulls to each field's sentinel and reject
  unrepresentable projections. A non-null `UInt128` greater than 2¹²⁷−1
  fails before any series advances. Once appending starts, a write failure
  can leave series at different logical offsets.
  [src/Zdf.cc:DFWriter::write] [src/Zdf.cc:DataFrame::Mapping::populate]
- `locate()` requires nondecreasing values. A successful purge advances
  the logical head while leaving the physical block rows in storage.
  [src/ZdfRead.cc:DataFrame::readBy] [src/ZdfSeries.hh:Series::purge]

## Side Effects

Creates and updates Zdb metadata/payload rows, posts shard work, mutates compressed blocks, and invokes reader/writer callbacks. [src/ZdfStore.cc:Store::Open] [src/ZdfSeries.hh:Series::saveBlk] [src/ZdfSeries.hh:Series::write_notify]

## Verification

From the configured repository root, run `make -j8 && make -C zdf test`. Run `make -C zdf itest` for cross-process SQLite persistence.
