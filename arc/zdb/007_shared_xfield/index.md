# Shared store field metadata

[Zdb_::XField](../../../zdb/src/ZdbStore.hh) owns the cached wire metadata
used by the [memory](../../../zdb/src/ZdbMemStore.hh),
[PostgreSQL](../../../zdb_pq/src/ZdbPQ.hh) and [SQLite](../../../zdb_sl/src/ZdbSL.hh)
stores. Each store derives its field descriptor from this type.

[Binding](../../../zdb/src/Zdb.cc) copies metadata from BFBS at open and
reopen. The [reflection helpers](../../../zfb/src/ZfbReflect.hh) use
argument-dependent lookup for field IDs, required flags and defaults.
[ZdbFBTest](../../../zdb/test/ZdbFBTest.cc) checks alignment, rebinding
and field access after releasing the schema.

Clang Debug unit tests passed for Zdb, Zfb and both SQL stores, along with
SQLite integration tests and native and portable PostgreSQL integration
tests. The native PGXS checks also passed. The cache test uses a separate
row so its required payload does not affect the frame test. After that
fixture fix, Valgrind reported zero errors in ZdbFBTest.
