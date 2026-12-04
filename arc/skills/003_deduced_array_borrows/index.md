# Deduced array borrows

Clang can print a deduced array reference as `T &[N]` or
`T &&[N][M]`. The [reference matcher](../../../tools/zverify/cpp.mjs)
recognizes this spelling so the verifier traces the lifetime to the
caller's array.

Before the fix, the [regression test](../../../tools/zverify/test/cpp.test.mjs)
reported two caller-owned arrays as local borrows. It now reports only the
genuine return of a pointer into a local array. All 41 verifier tests
passed. The full Zu scan covered 138 files and cleared the false positive
from the original [ZuHexTest](../../../zu/test/ZuHexTest.cc) instantiation.
All other findings matched the baseline scan.
