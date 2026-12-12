# Cached wire fields

[FieldInfo](../../../zfb/src/ZfbReflect.hh) copies the numeric ID, scalar
default, required flag and float width from BFBS. The [memory](../../../zdb/src/ZdbMemStore.hh),
[PostgreSQL](../../../zdb_pq/src/ZdbPQ.hh) and [SQLite](../../../zdb_sl/src/ZdbSL.hh)
stores inherit it in their field descriptors and refresh it on reopen.
The memory store matches key components by wire ID. Table schema ownership
and record vtable lookups are unchanged.

[Reflection tests](../../../zfb/test/ZfbReflectTest.cc) and the
[PostgreSQL float round trip](../../../zdb_pq/test/ZdbPQTest.cc) overwrite
the schema buffer after binding. Source review and whitespace checks only.
Build and test execution deferred by request.
