# Embedded zverify tags and parameter contracts

The [directive scanner](../../../tools/zverify/directives.mjs) reads
`@z{...}` tags anywhere in C++ line and block comments and in Markdown
HTML comments. Each tag can contain semicolon-separated commands. Tags
in one comment execute in source order. Repository directives and fixtures
use the new syntax.

`@z{nr}` declares that a callback parameter is used only during the call.
The [callback check](../../../tools/zverify/cpp.mjs) reads trailing
parameter tags on resolved declarations, including prior redeclarations.
It uses the contract when body analysis leaves the effect unresolved.

Indexed `nr` also identifies completion arguments by zero-based position.
The single-call [ZmBlock overloads](../../../zm/src/ZmBlock.hh) use `nr(0)`
for `l(wake)`, and the counted overloads use `nr(1)` for `l(i, wake)`. The
callable can queue the wake callback. Each invocation owes one semaphore post.
The verifier recognizes the completion on a direct or forwarded invocation
of the annotated callable. It resolves the known `ZmBlock<>{}` receiver when
its arguments depend on a template parameter. The six wake callbacks and
the blocking calls in `ZmCache` and `ZmPolyCache` pass the borrow check.

[Directive reference](../000_new_environment/plan.md#intentional-code-and-lint-suppressions)
and [callback tests](../../../tools/zverify/test/cpp.test.mjs).
