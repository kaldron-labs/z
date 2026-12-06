# Callback parameter contracts

[`ZtRegex`](../../../zt/src/ZtRegex.hh),
[`ZtString`](../../../zt/src/ZtString.hh),
[`ZtArray`](../../../zt/src/ZtArray.hh), and
[`ZtEnum`](../../../zt/src/ZtEnum.hh) declare synchronous callable
parameters with `@z{nr}`. A regex replacement visitor may use its splice
callback during that visitor invocation. The splice callback borrows match
offsets and, for global replacement, the replacement length for that match.

The remaining call sites are bracketed with `push` and `pop` where the
verifier cannot resolve a synchronous contract through a template or macro.
These suppressions cover the regex visitor calls and the affected test scopes.

The 48-file module scan cleared all 16 callback-borrow findings with full
coverage. All six affected unit tests passed.
