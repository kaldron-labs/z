# Local object alignment

[ZfLocal](../../../zf/src/ZfStruct.hh) asks [ZuAlloca](../../../zu/src/ZuLib.hh)
for the concrete object's alignment. A factory needs only the alignment of
the tuple header because [the factory](../../../zf/src/ZfTuple.hh) aligns
the payload separately.

When the object type is erased, `ZfVSchema` still supplies its alignment
at run time. If that exceeds `alignof(max_align_t)`, the stack allocation
reserves padding and rounds the address because the compiler requires
a constant alignment argument.
All three constructors pass the storage directly to the schema callbacks.
A null pointer still selects the schema's heap.

[ZfTupleTest](../../../zf/test/ZfTupleTest.cc) checks 64-byte alignment
for construction, copy and move through both `ZfSchema<ScratchRow> *`
and `ZfVSchema *`.
All 435 Zf tests passed in Clang Debug. Memcheck reported zero errors and
no lost blocks in ZfTupleTest, ZfStructTest and ZfVectorTest. The changed
sources passed zverify.

An x86-64 probe also checked [ZmLocal](../../../zm/src/ZmLocal.hh),
[ZtBuiltin](../../../zt/src/ZtBuiltin.hh) and
[ZtScratch](../../../zt/src/ZtScratch.hh) with a ZtBuiltin array. Each
preserved 64-byte type alignment on the stack and heap. Byte elements
could start partway through a cache line. ZtScratch supplied its own
buffer even when the request fit inside the array's inline capacity.
