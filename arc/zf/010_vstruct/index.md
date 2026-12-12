# Runtime schema and tuple compilation

The [draft goal](goal.md) concerns canonical field values.
[ZfStruct.hh](../../../zf/src/ZfStruct.hh) derives owned vector types from
element codes. Typed tuples use the field's concrete UDT type. A bare UDT
code has no fixed size or alignment, so both layout queries return zero.
Keyless schemas skip key extraction. The draft schema builder remains disabled.

Clang syntax checks passed for ZfStruct.cc, ZfStructTest.cc, ZfCSVTest.cc
and ZfVectorTest.cc, plus temporary tuple instantiations covering keyed
and keyless rows, owned strings, bytes, vectors and UDTs.
No link or runtime tests were run.
