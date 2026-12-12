# Schema and tuple type names

[ZfStruct.hh](../../../zf/src/ZfStruct.hh) exposes `ZfSchema<O, Facet>`
through the shared `ZfAnySchema` interface. [ZfTuple.hh](../../../zf/src/ZfTuple.hh)
defines `ZfTuple<O, Facet>` and its `ZfAnyTuple` base. The base now provides
runtime field addressing and nested tuple assignment. The `ZfTuple_` helper
selects storage for typed tuples.

Updated [runtime allocation and assignment](../../../zf/src/ZfTuple.cc),
[schema tests](../../../zf/test/ZfStructTest.cc),
[tuple tests](../../../zf/test/ZfTupleTest.cc) and the
[reflection guide](../../../docs/framework.md#reflection).

The Clang debug build passed all 407 checks across the 15 Zf unit programs.
