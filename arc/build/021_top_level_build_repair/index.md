# Repair the top-level build

The Protobuf adapter now deduces the heap ID from the dynamic bitmap type.
This keeps Protobuf bitmap mapping compatible with the heap-tagged bitmap
implementation. The memory, SQLite and PostgreSQL stores explicitly mark
their lifecycle and table-opening overrides, resolving Clang's
`-Winconsistent-missing-override` diagnostics.

- [Protobuf bitmap mapping](../../../zpb/src/Zpb.hh)
- [Memory store](../../../zdb/src/ZdbMemStore.hh)
- [SQLite store](../../../zdb_sl/src/ZdbSL.hh)
- [PostgreSQL store](../../../zdb_pq/src/ZdbPQ.hh)

The top-level `make` completed without compiler warnings in
`build/clang-debug`. `ZpbTest`, `ZpbReflectTest`, `ZdbTelTest` and
`ZtcDBTest` passed.
