# Explicit schema errors

Factory persistence introduced throwing validation in `a47772ccc`.
The same checks reached runtime schema loading through shared metadata.
The [steady-operation error contract](../../../docs/framework.md#errors-and-events)
requires a result that callers can inspect without unwinding.

[Schema operations](../../../zf/src/ZfSchemaData.cc) now propagate a
`ZeException` in the error alternative of a `ZuUnion`. [Factory creation](../../../zf/src/ZfTuple.hh)
returns a factory or an error. Use [the checked APIs](../../../zf/README.md#tuple-schemas-and-vector-ownership)
for metadata assignment, native text and JSON. Reflected setters return
void, so adapters decode a detached record before the destination validates
and installs its graph. An invalid record leaves existing metadata intact.

[ZfTupleTest](../../../zf/test/ZfTupleTest.cc) exercises missing indexes,
duplicate map entries, cycles, invalid defaults and failures within child
schemas. The vector scanner can stop on a rejected element while returning
successful framing, so the nested default visitor tracks rejection separately.

All 15 Zf unit programs passed under zprove in Clang Debug. Memcheck reported
zero errors for ZfTupleTest, ZfStructTest and ZfVectorTest. Source verification
reported the same four findings as the baseline.
