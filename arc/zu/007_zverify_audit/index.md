# Zu zverify audit

`scripts/zverify --module zu --jobs 6 --json` selected 138 files and
reported 79 findings marked proven across 30 files, plus four callback
findings marked for review. The proven counts were 44 in tests, 30 in
library sources, and five in benchmarks. The verifier reported zero findings
in [ZuDateTime.hh](../../../zu/src/ZuDateTime.hh).

| Check | Proven findings |
| --- | ---: |
| Line width | 38 |
| Public fields below member functions | 14 |
| Private member prefix | 9 |
| Repeated pure reads | 5 |
| Identifier length | 4 |
| Filename casing | 3 |
| Named or scoped enums | 3 |
| Friend access to private fields | 2 |
| Returned local borrow | 1 |

The two friend access reports refer to `Elem<Array>::get()` in
[ZuVArray.hh](../../../zu/src/ZuVArray.hh), which reads `Array::m_getFn`
and `Array::m_ptr` directly. The local-borrow report in
[ZuTraits.hh](../../../zu/src/ZuTraits.hh) is a false positive.
`data(U &a)` returns a pointer into the caller-owned array. The four
callback warnings in [ZuSearch.hh](../../../zu/src/ZuSearch.hh) and
[ZuUnion.hh](../../../zu/src/ZuUnion.hh) concern callbacks invoked
synchronously by the search functions and
[ZuSwitch::dispatch](../../../zu/src/ZuSwitch.hh).

The module run exited with status 2 because the Clang AST analysis reported
`Invalid string length` for [ZuMatchTest.cc](../../../zu/test/ZuMatchTest.cc).
A single-file retry reproduced the error. Declaration, binding, and
control-flow checks remain uncovered for that file.
