# Source verification

The first directory scan found 13 alignment issues in D-Bus, TOML and XML.
The [new array check](../../zverify/008_array_heap_id/index.md) also covers
[factory storage](../../../zf/src/ZfTuple.hh), [schema records](../../../zf/src/ZfFactoryData.hh),
the [load indexes](../../../zf/src/ZfFactoryData.cc) and XML location storage.
The updated `scripts/zverify zf/src` passed 6,011 checks across 159 files.

`ZfFactory::Nested` owns the loaded child schemas and field metadata.
`ZfFactoryData::NestedValues` owns the tuples for one field's nested default.
Each has a separate heap ID.

The [factory test](../../../zf/test/ZfTupleTest.cc) replaces a loaded factory
that owns two levels of children. Parents release their default tuples before
the child schemas are destroyed. Teardown uses
[`ZtArray::pop()`](../../zt/008_move_only_pop/index.md) to do this in reverse
load order. All 427 Clang debug Zf tests passed.
