# Indexed tree paths

[ZfTree](../../../zf/src/ZfTree.hh) records each child's zero-based slot
when the parent appends it. This covers Cf, TOML, YAML and hand-built
trees where construction order can differ from insertion order. The root
has index zero. Path formatting now visits one slot per level, using the
object key or printing the array index directly.

Object deletion updates the shifted suffix. [YAML flattening](../../../zf/src/ZfYAML.cc)
preserves the destination parent and index on replacement and clears both
when detaching a subtree. The [tree construction notes](../../../zf/README.md)
describe the caller's responsibility for direct edits.

The Clang debug build passed 407 Zf tests, 48 Zv tests and ZpktEnvTest.
[ZfTreeTest](../../../zf/test/ZfTreeTest.cc),
[ZfConfigTest](../../../zf/test/ZfConfigTest.cc) and
[ZfYAMLTest](../../../zf/test/ZfYAMLTest.cc) passed Valgrind with no errors
or lost blocks.

After the [guarded member rule update](../../zverify/007_guarded_members/index.md),
the scoped scan found 76 alignment defects across 14 files in Zf, Zm and Zu.
Whitespace changes fixed all 76. Both the original five files with 135
dependencies and the 14 repaired files with 125 dependencies passed zverify.
The Clang debug rebuild passed all 407 Zf tests and 102 targeted Zu and Zm
tests.
