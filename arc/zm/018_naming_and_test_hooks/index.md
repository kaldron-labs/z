# Naming and test hook findings

The [filename checker](../../../tools/zverify/source.mjs) applies the directory
role and permits lowercase program basenames in `src`. The `ZmThread` member
function named `main` no longer changes the classification of its files.

[ZmRing.hh](../../../zm/src/ZmRing.hh) suppresses mixed member access at the
declaration where the functional test hooks are reported. The allocator test
uses a named scope for fixture types and a file-local helper. The ring test
uses an unnamed instruction enum with an alias for its type.

The focused verifier scan cleared all five findings. All 45 verifier tests
passed, and both affected Zm tests passed normally, under AddressSanitizer,
and under Memcheck.
