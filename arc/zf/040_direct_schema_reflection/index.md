# Direct schema reflection

[`ZfSchemaData`](../../../zf/src/ZfStruct.hh) declares the reflected
`schema` field. Compiled views and factories inherit it and use the standard
adapter APIs. The [examples](../../../zf/README.md#tuple-schemas-and-vector-ownership)
show direct JSON output and how to detect rejection when loading fresh metadata.
The checked native text operations continue to return validation errors as values.

[Schema persistence](../../../zf/src/ZfSchemaData.cc) collects nested definitions
in one array. Loading consumes that array and binds the live descriptors as
each child resolves. This avoids allocating temporary bindings on save and
load. Live bindings retain a shared child when names or scan modes differ.

[ZfTupleTest](../../../zf/test/ZfTupleTest.cc) compares output from a compiled
view and its base, checks round trips into metadata and factories, and verifies
that a compiled view retains its fields after an attempted load.

## Verification

Clang Debug passed all 17 enabled unit, integration and interoperability
suites in the dependency chain from zu through zdb and zdb_sl. A standalone
program saved a copied `ZfVSchema` to `std::cout` and the JSON contained the
expected field. Valgrind reported zero errors and no lost bytes for
ZfTupleTest. Running `node tools/zverify/cli --json zf` found no issues
across 53 selected files.
