# Local tuple copy and move

[`ZfLocalTupleCp` and `ZfLocalTupleMv`](../../../zf/src/ZfTuple.hh)
take the schema from the source tuple. They reuse the existing
[local object macros](../../../zf/src/ZfStruct.hh) for stack storage,
heap fallback and destruction.

[ZfTupleTest](../../../zf/test/ZfTupleTest.cc) checks that the copy
retains independent string storage, moving clears the source field,
and the counting heap releases every allocation after fallback.

All 435 Zf tests passed in Clang Debug. Memcheck reported zero errors and
no lost blocks in ZfTupleTest. The changed sources passed zverify.
