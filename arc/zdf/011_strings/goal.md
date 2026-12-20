# Dictionary-compressed string series in Zdf

The request is to add string series with dictionary compression. A trade
feed, for example, can record a venue on each observation. A reader should
get the original venue even if the feed has closed and the database has
reopened in a different process.

The proposed representation stores each distinct value once within a
dictionary and compresses its integer identifiers with the existing
[integer codec](../../../zdf_db/src/ZdfDBCompress.hh). Repeated identifiers can
then use the codec's run-length encoding. The identifier is meaningful
only with the dictionary that assigned it.

## Approved scope

Cover standalone series and reflected dataframe fields, including native
and runtime rows, bulk reads, history and live following, late insertion,
retention and reopen. Keep Arrow interchange and Parquet import and
export separate. The [Arrow discussion](../../zdf_arrow/000_init/goal.md)
motivates this work. Zdf must be usable independently of Arrow.

Data migration and backward compatibility are non-goals. Verify persistence
by reopening fresh stores in separate processes running the same build.

## Design constraints

- [DataFrame::describe](../../../zdf_db/src/ZdfDBTable.cc#L122) currently rejects a
  varying string field marked `Series`. The [catalog](../../../zdf_db/src/ZdfDBStore.cc#L737)
  already handles a string frame ID. A varying column must coexist with
  that ID and with frame constants.
- [Integer blocks](../../../zdf_db/src/ZdfDBSchema.hh#L63) record the last
  integer in each block. Assigning codes in arrival order does not give
  them lexical order. Specify which searches and field properties apply.
- [Block saves](../../../zdf_db/src/ZdfDBColumn.hh#L1520) can overlap rollover.
  [Zdb commit](../../../zdb/README.md#ordinary-operations) reports local acceptance.
  Submit each new dictionary entry before any block that uses its code.
  Zdb owns durability and recovery.
- [Purge](../../../zdf_db/src/ZdfDBColumn.hh#L1665) advances a logical head.
  A dictionary that keeps every new label in memory would grow even
  under steady retention. Keep one resident, persistent dictionary per
  series and apply the application's entry and byte limits to each one.
- Empty text represents null. Document the lifetime of borrowed strings.
  Check that a failed conversion cannot advance earlier columns in the row.
