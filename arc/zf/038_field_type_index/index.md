# Required field type index

A missing or misspelled `type` key used to select the first saved type.
[Field](../../../zf/src/ZfStruct.hh) now starts with an invalid index so
[resolution](../../../zf/src/ZfSchemaData.cc) rejects the record through
the field type bounds check. Explicit zero remains valid.

The [fieldTypeIndex regression](../../../zf/test/ZfTupleTest.cc) reproduced
both failures in standalone schema data and a factory. It checks that failed
loads preserve the prior storage and field types, and that an unrelated key
does not prevent a valid load.
