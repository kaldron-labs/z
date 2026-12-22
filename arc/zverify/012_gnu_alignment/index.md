# 012 · Standard alignment syntax

The [C++ verifier](../../../tools/zverify/cpp) reports `gnu_alignment` for
`__aligned__` and `__alignof__`. Use `alignas` and `alignof` respectively.
[Regression tests](../../../tools/zverify/test/cpp-test) check locations and
exclude comments, literals and longer identifiers. Lint and the verifier
test suite passed.
