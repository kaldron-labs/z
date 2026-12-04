# Callback lifetime analysis

[`zverify`](../../../tools/zverify/cpp.mjs) now checks how callees use a
reference-capturing callback. It follows direct invocation and forwarding
through resolved declarations or the candidates Clang exposes for a dependent
call. For dependent static calls, it checks the owning template's visible
definitions in the caller's namespace. A call with mixed or opaque candidates
remains a review finding. A call that stores a callback in a function-local
static can produce a proven finding when the captured storage is automatic.

The [regression tests](../../../tools/zverify/test/cpp.test.mjs) cover direct
invocation, forwarding, overload sets, retention, opaque calls, and recursion.

All 42 verifier tests passed. The Zu scan covered 138 files with no coverage
gaps and cleared the two callback findings in [ZuSearch.hh](../../../zu/src/ZuSearch.hh)
and two in [ZuUnion.hh](../../../zu/src/ZuUnion.hh). The other 61 findings
matched the baseline.
