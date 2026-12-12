# 004 Data member alignment

The [syntax checker](../../../tools/zverify/syntax-rules) now reports
`member_alignment` for C++ data members that violate the
[alignment rule](../../../docs/style.md#compact-layout-and-alignment).
It compares the first declarator of each non-static field declaration on
its own line. Compact one-line records and single declarations have no
vertical comparison. Inline record members share the enclosing layout
with a two-column offset per level.

The [regression tests](../../../tools/zverify/test/cpp-test) cover the
original and corrected declarations in
[ZgrpcHTTP.hh](../../../zgrpc/src/ZgrpcHTTP.hh#L346-L348), spaces at the
correct column, unequal tab stops, nested records, pointers, references,
arrays, bit fields and suppression.
