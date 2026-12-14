# Factory persistence

[`ZfFactory`](../../../zf/src/ZfTuple.hh) exposes a compiled schema for
[native print and scan and JSON](../../../zf/README.md#tuple-schemas-and-vector-ownership).
The [saved records](../../../zf/src/ZfFactoryData.hh) represent shared
children with indexes and enum and flags maps with vectors of named ordinals.
Derived field descriptors own typed defaults and range bounds. A nested
default owns runtime tuples, so destruction releases parents before their
child schemas.

[Loading](../../../zf/src/ZfFactoryData.cc) builds a replacement using the
destination's allocator callbacks. It rebuilds the ID index and tuple layout
and calls `finish()` for schemas that were finished when saved. The single
`fieldPtrs` array backs the published field and key views.

[ZfTupleTest](../../../zf/test/ZfTupleTest.cc) exercises both round trips,
allocator selection, shared child schemas, defaults and bounds, map lookups,
extension after loading, and rejection of invalid references. The Clang debug
Zf suite passed all 427 tests. The tuple test passed AddressSanitizer and
LeakSanitizer. Valgrind reported zero errors and no lost allocations.
The targeted `zverify` checks passed.
