# Field alignment

[FieldInfo::bind](../../../zfb/src/ZfbReflect.cc) resolves the forced field
alignment once and combines it with the wire type's alignment and the buffer
minimum. Memory, PostgreSQL and SQLite use these cached values and compute
their own row and key maxima.

[Reflection tests](../../../zfb/test/ZfbReflectTest.cc) cover forced alignment
and rebinding. The [PostgreSQL test](../../../zdb_pq/test/ZdbPQTest.cc) uses
the cached alignment to write a 32-byte aligned byte vector.
Reviewed call sites and checked whitespace. Build and execution deferred by request.
