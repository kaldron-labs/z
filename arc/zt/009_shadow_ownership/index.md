# Owning shadowed arrays and strings

[`ZtArray`](../../../zt/src/ZtArray.hh) and
[`ZtString`](../../../zt/src/ZtString.hh) expose `void own()` before `copy()`.
Both return immediately for mutable storage, preserving the pointer and spare
capacity. Call `own()` before writing through a pointer, span or subscript
when the container may shadow another buffer.

Array growth and splice copy borrowed elements and move owned elements.
Detaching a nonempty shadow requires copyable elements. Bulk shift advances
a borrowed view. [`ZtBuiltin`](../../../zt/src/ZtBuiltin.hh) follows the same
copy rule when transferring a shadow into inline storage. Strings copy the
specified character count and supply their own terminator, using inline
storage whenever the characters and terminator fit.

The [array tests](../../../zt/test/ZtArrayTest.cc) reproduced the original
source mutation. The [string tests](../../../zt/test/ZtStringTest.cc) cover
the inline boundary and unterminated spans. Both check repeated calls.
All 420 Clang debug Zt checks passed across 17 programs. Valgrind reported
no errors or lost allocations in either program. The change review with
`zverify` flagged 18 pre-existing unnamed array heaps in unchanged test
lines. Zt dependents were excluded from the build and tests.
