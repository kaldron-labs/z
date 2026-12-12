# Member and ZfStruct alignment

The [alignment checker](../../../tools/zverify/syntax-rules) now excludes
columns that leave no room for a hard tab after the longest declaration,
accounting for the indentation of nested members. It checks typecodes in
multiline `ZfStruct` field lists separately for each invocation. The scanner
counts parentheses in masked source so commas inside accessors, properties
and string literals do not split fields.

The installed verifier flags the three [Config typecodes](../../../zf/test/ZfConfigTest.cc#L25)
for alignment at column 73. In [EndpointArrays](../../../zf/test/ZfConfigTest.cc#L65)
it flags `list` for alignment at column 25 with `tables`.
The final pointer or reference marker stays with the member name. For
callbacks the alignment point is the opening parenthesis of `(*name)`.
Padding before a return-type marker no longer inflates the minimum column.
The same 140-file scan now reports 80 findings. In the two callback groups
in [ZfStruct.hh](../../../zf/src/ZfStruct.hh#L555), only the two `id`
declarators need to move to column 17.

The [fixtures](../../../tools/zverify/test/cpp-test) cover competing columns,
nested fields, compact calls, callback return types and multiple pointer
and reference markers. Lint passed and Vitest reported 133 passes and one skip.
