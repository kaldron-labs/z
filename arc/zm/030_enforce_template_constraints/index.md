# Enforce template constraints

Replaced 98 constraint-only type defaults in Zm with defaulted integer
parameters whose types enforce the existing predicates. The two private
[red-black tree iterator helpers](../../../zm/src/ZmRBTree.hh) accept every
integer direction, so their always-true predicates were removed.
Reports at derive macro invocations came from the shared
[`ZuDerive` implementation](../../../zu/src/ZuDerive.hh), which already
uses the constrained parameter form on this branch.

The tree lookup helper marks both comparison callbacks `@z{nr}` because it
uses them inline and returns only a node pointer.

Clang 21 and GCC 15 probes confirmed that explicit integer arguments satisfy
the callable and ring operation constraints only when the predicates hold.
All 41 Zm unit tests passed. The updated linear hash benchmark built and ran
with two worker threads.

The fresh module scan reported zero findings across 153 selected files.
The separate `ZmHeapTest.cc` scan with its CMake target flags covered the
module scan's only gap and reported zero findings.
