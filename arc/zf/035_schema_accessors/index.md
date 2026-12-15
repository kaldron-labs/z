# Schema serialization accessors

[ZfSchemaData::schemas()](../../../zf/src/ZfStruct.hh) takes a child-first
snapshot using the existing `Storage` type. Serialization accessors expose
enum and flag lists as arrays and nested schemas as indexed references.
Snapshots omit the live ID hash and the published field and key views.

[Loading](../../../zf/src/ZfSchemaData.cc) moves each snapshot into place,
resolves references and rebuilds the index and views. A factory binds
the fields to tuple slots before publication.
[ZfTupleTest](../../../zf/test/ZfTupleTest.cc) checks shared children,
edited references, map defaults, JSON round trips and native scan and print.

The Clang debug `zf-unit` suite passed after rebuilding all test binaries.
