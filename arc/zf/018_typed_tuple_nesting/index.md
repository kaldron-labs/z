# Nested typed tuples

[ZfTupleTest](../../../zf/test/ZfTupleTest.cc) now embeds a summary facet tuple
in a typed envelope. The test checks that the reflected getter returns the
inline tuple and that assigning a replacement through the setter preserves
the sibling flag and copies the string and ID independently of the source.

All six subtests passed in the Clang debug build.
