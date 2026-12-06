# Zu Memcheck diagnosis

The four results from [phase 018](../018_verifier_findings/index.md) reproduced
with the existing Clang 21.1.8 debug binaries, Valgrind 3.26.0, and glibc 2.43
on x86-64. All four binaries passed when run natively.

- `ZuCmpTest` deliberately reads index 1 after setting only indexes 0 and 2
  of a `ZuArray<int, 3>`. Raising its length leaves primitive elements
  uninitialized by default. Overload resolution selects the integer `std::log`
  overload. glibc reports three branches that depend on the undefined input.
  A temporary build that initialized index 1 passed Memcheck with zero errors.
  With the opt-in suppression, the existing binary passed with three reports
  suppressed, zero remaining errors, and all heap blocks freed.
  [Test](../../../zu/test/ZuCmpTest.cc#L400) ·
  [Array length](../../../zu/src/ZuArray.hh#L617) ·
  [Suppression](../../../.valgrind/zu.valgrind.supp)
- `ZuBoxTest` fails four `long double` subtests. The formatting cases emit
  `100` and `1,100.1000000000010459` for two inputs whose native output is
  `100.00000000000000001` and `1,100.100000000001`. In both six-place cases,
  the native scan-back difference equals the tolerance `0xd.6bf94d8p-27`.
  Under Valgrind, it grows to `0xd.6bfap-27` and exceeds the tolerance.
  [Round-trip assertion](../../../zu/test/ZuBoxTest.cc#L180) ·
  [Inputs](../../../zu/test/ZuBoxTest.cc#L425)
- `ZuDecimalTest` produces the exact signed 128-bit fixed-point products in
  both runs. The cast to `long double` and division by `10^18` in `as_fp()`
  run at reduced precision under Valgrind. The resulting `double` differs
  from each expected value by one representable step toward zero. The
  positive case gives `0x1.38a1999999999p+11` against `0x1.38a199999999ap+11`.
  [Assertions](../../../zu/test/ZuDecimalTest.cc#L54) ·
  [Conversion](../../../zu/src/ZuDecimal.hh#L432)
- `ZuFPTest` adds five to the extended-precision significand at `1.0L` and
  subtracts the original value. The native difference is `5 × 2^-63`, which
  decodes to `{-63, 5}`. The two operands both round to `1.0` in binary64,
  so the subtraction yields zero and decode returns `{0, 0}`.
  [Assertion](../../../zu/test/ZuFPTest.cc#L51) ·
  [Epsilon calculation](../../../zu/src/ZuFP_.hh#L98)

Memcheck with origin tracking and full leak checks reported zero memory errors
in the three numerical tests. `valgrind --tool=none` produced the same failing
assertions. Both tools use Valgrind's instruction translator, which carries
x87 values in binary64 with 53 significand bits, compared with 64 bits in
the native 80-bit format.
[Valgrind core manual](https://valgrind.org/docs/manual/manual-core.html)
