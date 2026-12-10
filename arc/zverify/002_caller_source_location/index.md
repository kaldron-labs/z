# 002 Caller source location

[`builtin_source_location`](../../../tools/zverify/cpp) checks authored
C and C++ tokens for the prohibited compiler builtins. The source matcher
covers inactive preprocessor arms and macro bodies, and ignores comments,
literals, and longer identifiers. The
[regression fixture](../../../tools/zverify/test/cpp-test) exercises both
builtins, the accepted call-site macros, and a line suppression.

The [C++ guideline](../../../docs/cpp.md#caller-source-location) describes
caller capture, and the [framework guide](../../../docs/framework.md#errors-and-events)
describes the diagnostic macros. The source repair is recorded in the
[Zfix archive](../../zfix/011_failure_diagnostics/index.md).

Verifier lint passed. Vitest passed 122 tests with one skip. A repository-wide
run checked 1,755 authored C and C++ files and found zero violations of this
rule. The source sweep also found zero matches in tracked C and C++ files.
