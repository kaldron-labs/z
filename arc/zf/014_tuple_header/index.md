# Separate tuple reflection from structure metadata

Include [ZfTuple.hh](../../../zf/src/ZfTuple.hh) for `ZfTuple`, `ZfTupleT`
and `ZfTupleSchema`. [ZfStruct.hh](../../../zf/src/ZfStruct.hh) retains
`ZfSchema` and `ZfSchemaT`. The tuple schema implementation moved into
[ZfTuple.cc](../../../zf/src/ZfTuple.cc). The struct and vector tests also
received whitespace fixes for member and field alignment.

All 407 Zf tests passed in the Clang debug build. The source verifier passed
on the changed C++ files. Valgrind reported no errors or lost bytes for
ZfTupleTest, ZfStructTest and ZfVectorTest.
