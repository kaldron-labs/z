# Factories from typed tuples

[`ZfMkFactory<O, Facet>()`](../../../zf/src/ZfTuple.hh) starts a runtime
factory with the writable fields of the selected tuple. Callers can
[append fields before finishing the schema](../../../zf/README.md#tuple-schemas-and-vector-ownership).
The factory owns its ID hash through `ZuPtr` so moving the factory keeps
the hash nodes and field IDs stable.

[ZfTupleTest](../../../zf/test/ZfTupleTest.cc) covers moving and extending
the factory, key membership, optional and renamed fields, default constants,
and scanning and copying nested records and vectors.

The Clang debug Zf suite passed all 426 tests. The tuple test passed
with AddressSanitizer and LeakSanitizer. Valgrind reported zero errors
and no lost allocations. The targeted `zverify` checks passed.
