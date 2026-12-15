# Zdf

## Overview

Runtime dataframes with compressed columns, time series, historical/live readers, and statistics over Zdb storage.

## Subdirectories & Boundaries

- [src](./src/EGM.md): storage integration, codecs, readers/writers, and statistical structures.

## Interface

`Store` opens named `Series` and catalogued `DataFrame` instances; `Stats` and `StatsTree` provide incremental aggregation and ordering. [src/ZdfStore.hh:Store] [src/ZdfSeries.hh:Series] [src/Zdf.hh:DataFrame] [src/ZdfStats.hh:Stats]

## Invariants

One catalog row identifies a dataframe by namespace and name. Readers and
writers bind the schema of the objects they use. Keep the frame or a retaining
handle alive through callbacks and respect shard affinity. Ordered lookup
requires nondecreasing values. A failed append can leave series at different
logical offsets. [src/ZdfStore.cc:Store::Open] [src/Zdf.hh:Binding]

## Side Effects

Creates and updates Zdb metadata/payload rows, posts shard work, mutates compressed blocks, and invokes reader/writer callbacks. [src/ZdfStore.cc:Store::Open] [src/ZdfSeries.hh:Series::saveBlk] [src/ZdfSeries.hh:Series::write_notify]

## Verification

From the configured repository root, run `make -j8 && make -C zdf test`. Run `make -C zdf itest` for cross-process SQLite persistence.
