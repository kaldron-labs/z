# Field descriptor spans

Renamed `ZfVFieldArray` to `ZfVFieldSpan` and `ZfVKeyFieldArray` to
`ZfVKeyFieldSpan` in [ZfStruct.hh](../../../zf/src/ZfStruct.hh).
Both aliases retain their existing `ZuSpan` types and borrowing semantics.

Updated tuple metadata, the [store interface](../../../zdb/src/ZdbStore.hh),
the memory, SQLite and PostgreSQL stores, tests and
[reflection documentation](../../../zf/README.md).

The Clang debug build passed all 540 checks across 22 unit programs in Zf,
Zdb, ZdbSL and ZdbPQ.
