# Tuple destruction

[ZfVSchema](../../../zf/src/ZfStruct.hh) now uses a single DtorFn for
in-place destruction. Removing finalTuple changes the schema layout.
Rebuild consumers with the library.

[ZfFactory](../../../zf/src/ZfTuple.cc) destroys runtime fields in reverse
order before ending the header lifetime. Inline tuples use their own schema's
dtorFn. Typed tuples rely on C++ to destroy their values.
[ZfVTuple](../../../zf/src/ZfTuple.hh) keeps destroying delete so an owning
base pointer can select the complete tuple's release function while the
schema pointer is live.

[ZfTupleTest](../../../zf/test/ZfTupleTest.cc) checks that destroying a local
copy releases the nested field buffer while preserving the original.

All 437 Clang Debug Zf tests passed after rebuilding the executables.
Memcheck found no errors or lost blocks in ZfTupleTest, ZfStructTest or
ZfVectorTest. The changed sources passed zverify.
