# Direct schema assignment

[ZfSchemaData](../../../zf/src/ZfStruct.hh) and
[ZfFactory](../../../zf/src/ZfTuple.hh) accept metadata directly.
[Assignment](../../../zf/src/ZfSchemaData.cc) walks the source graph,
preserves shared children and prepares the replacement before installing it.
A compiled schema retains its original accessors. When a factory
[binds](../../../zf/src/ZfTuple.cc) tuple accessors it also marks each
destination field writable, including getter-only source fields.

[Persistence](../../../zf/README.md#tuple-schemas-and-vector-ownership)
saves a single root. The first occurrence of a nested schema defines it.
Later occurrences refer to the same child by index. Recursive printing
keeps each computed vector alive for the duration of its own call.

[ZfTupleTest](../../../zf/test/ZfTupleTest.cc) exercises assignment,
persistence, shared children, failed replacements and scanning into tuple
fields. [ZfStructTest](../../../zf/test/ZfStructTest.cc) checks that a
reference to a non-movable object uses the selected facet for both printing
and scanning.
