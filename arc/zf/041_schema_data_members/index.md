# Schema data members

The former implementation namespace had no callers outside
[ZfSchemaData.cc](../../../zf/src/ZfSchemaData.cc). Schema collection,
copying, persistence and validation now belong to
[ZfSchemaData](../../../zf/src/ZfStruct.hh). Its nested Field owns the
constant accessors, storage types and default value conversion.

The source schema supplies the fields to collect and the graph to copy.
Resolution still uses the destination type to distinguish standalone
metadata from a factory with writable tuple fields.

The [six reflected fields](../../../zf/README.md#tuple-schemas-and-vector-ownership)
appear directly on the root object. Reflected setters populate pending
storage independently of the input format. The application calls `validate()` to consume that storage
and resolve the graph. A failed validation preserves the previous schema.
The adapters retain their existing interfaces.

[ZfTupleTest](../../../zf/test/ZfTupleTest.cc) covers the flat shape,
explicit validation, compiled view protection and invalid references.
The final changes await a build and test run at the user's request.
