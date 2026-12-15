# Time defaults in native schemas

The [Time constant getter](../../../zf/src/ZfStruct.hh) constructs a
`ZuTime` from the declared default, using a `ZuCSpan` for date strings.
`Deflt` takes an `auto` parameter, so the two Zdf fixtures retain their
structural string literals.

[ZfTupleTest](../../../zf/test/ZfTupleTest.cc) checks both dates, an absent
default and explicit Unix zero in the native schema, a directly assigned
factory and a factory restored from schema text. The Clang Debug builds of
ZfTupleTest, ZdfStoreTest and ZdfFloatTest passed under zprove.
