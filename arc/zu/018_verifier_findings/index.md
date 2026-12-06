# Zu verifier findings

Moved 130 constraint-only type defaults to integer template parameters so
explicit arguments still have to satisfy the predicates. Updated the
out-of-line array proxy assignments to match their declarations. The two
changes in [`ZuDerive_`](../../../zu/src/ZuDerive.hh) also fix the findings
reported at macro expansion sites.

The [nested array deduction guide](../../../zu/src/ZuArray.hh) now requires
the inner initializer lists to agree on their element type. Clang 21 and
GCC 15 probes accepted uniform lists and rejected mixed lists. The same
probes verified const and mutable array iteration with explicit arguments.

The [union dispatchers](../../../zu/src/ZuUnion.hh) declare that they invoke
callbacks synchronously. Their switch dispatch runs inline, and the callback
used by [`ZuDateTime::scan_`](../../../zu/src/ZuDateTime.cc) stays within the call.

`scripts/zverify --module zu --jobs 5 --json` checked 138 files and exited
successfully with zero findings, analysis errors, or coverage gaps.

All 42 Zu unit tests passed with AddressSanitizer and LeakSanitizer.
Memcheck passed 38 of 42 tests. `ZuCmpTest` reported uninitialized reads
in `libm` and `ZuBoxTest`, `ZuDecimalTest`, and `ZuFPTest` failed numerical
assertions under Memcheck.
