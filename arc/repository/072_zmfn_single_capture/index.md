# ZmFn single capture

The [callback guideline](../../../docs/framework.md#callbacks) shows how to
bind one object pointer or `ZmRef` directly in `ZmFn`. Use the retaining
form for repeated invocation and `mvFn` for one-shot transfer.

The [zverify check](../../../tools/zverify/cpp.mjs) reports non-mutable
lambdas with one by-value object pointer or `ZmRef` capture at unbound
construction and factory calls. The [regression fixture](../../../tools/zverify/test/cpp.test.mjs)
covers implicit conversion, factory calls, named closures, and inline binding.
`ZmFnTest.cc` disables the check because it intentionally exercises a range
of `ZmFn` forms, including deprecated uses.
