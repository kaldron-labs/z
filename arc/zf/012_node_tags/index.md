# Signed byte node tags

[ZfTree](../../../zf/src/ZfTree.hh), [ZfJSON](../../../zf/src/ZfJSON.hh),
[ZfCLI](../../../zf/src/ZfCLI.hh) and [ZfURI](../../../zf/src/ZfURI.hh)
store `AnyNode::type` as `int8_t`, matching the existing `ZfTree` scalar tag.
The constructors accept `int` and narrow the tags during initialization.
The type list indices and dispatch logic are unchanged.

The tests check the declared tag types at compile time. The existing
[tree size check](../../../zf/test/ZfTreeTest.cc) still holds because
alignment absorbs the three bytes freed by the narrower tag. Rebuild
consumers with the updated headers because `scalarType` moved.

All 404 Zf unit tests passed in the Clang debug build. Valgrind reported
zero errors or lost blocks in ZfTreeTest, ZfStructTest, ZfCLITest and
ZfURITest. The change-scoped zverify run reported findings elsewhere
in the scanned files. None fell on the changed lines.
