# 047 · Shorter facet render names

The [public macros](../../../zf/src/ZfStruct.hh) are now `ZfRender` and
`ZfRenderWith`. The private expansion is `ZfRender_`. This is a source
break with no compatibility aliases. Argument order, field selection,
properties and matcher registration are unchanged. See the [facet
examples](../../../zf/README.md#composing-a-facet).

A byte comparison with `c6baf8620` confirmed that the 76 edited files
changed only in macro spellings and related Markdown anchors. A
case-insensitive tracked search found no remaining old spellings.
`scripts/zverify --json --change HEAD` covered all 60 edited C++ files.
It reported no errors and no findings on renamed lines. The other
findings were outside the rename.

## Verification

The existing Linux x86-64 Clang 21.1.8 Debug build used temporary component
and test selectors. The D-Bus GetId example and FIX framing fuzz source
compiled separately with the build's flags because neither has a CMake
target.
