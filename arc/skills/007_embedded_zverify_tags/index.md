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

The [ZmBlock overloads](../../../zm/src/ZmBlock.hh) use `@z{nr}` for the
callables they invoke. A callable may queue its wake callback. Each overload
waits for one semaphore post per invocation before returning. A `push` after
the includes saves the check state before disabling `escaping_callback_borrow`
for the implementation. The closing `pop` restores that state.

[Directive reference](../000_new_environment/plan.md#intentional-code-and-lint-suppressions)
and [callback tests](../../../tools/zverify/test/cpp.test.mjs).
