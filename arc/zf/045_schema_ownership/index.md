# Schema ownership

[ZfVSchema](../../../zf/src/ZfStruct.hh) holds field and key views and a
nullable reference to ZfSchemaData. Compiled schemas borrow static descriptors.
A dynamic view keeps its descriptors alive through that reference. A copy of
the view shares its owner, while assign() copies a dynamic graph independently.

[Schema persistence](../../../zf/src/ZfSchemaData.cc) collects a snapshot in
one traversal, including references to shared children. ZfSchemaData owns
the descriptors and declares the six reflected fields. An adapter decodes
a fresh instance. Loading consumes it, resolves indexes and constants,
and installs it only on success. Native text scanning performs the same
operation. The [examples](../../../zf/README.md#tuple-schemas-and-vector-ownership)
and [dataframe catalog](../../../zdf_db/src/ZdfDBStore.cc) use this API.

[Tuple tests](../../../zf/test/ZfTupleTest.cc) cover borrowed compiled
views, shared ownership across replacement, adoption of a decoded owner,
missing and empty arrays, and invalid nested references.
