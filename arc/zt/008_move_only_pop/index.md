# Move-only array pop

[`ZtArray::pop()`](../../../zt/src/ZtArray.hh) move-constructs its result
from owned storage. It returns the comparator's null value for an empty
array. A shadow borrows immutable elements, so popping a nonempty shadow
requires a copyable element.

[ZtArrayTest](../../../zt/test/ZtArrayTest.cc) checks move and copy counts,
the borrowed source and the empty sentinel for a move-only element.
[ZfTupleTest](../../../zf/test/ZfTupleTest.cc) exercises reverse teardown
with move-only factories. All 399 Clang debug Zt tests passed.
