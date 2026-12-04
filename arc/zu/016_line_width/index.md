# Line-width cleanup

The remaining 36 Zu width findings were reflowed using the
[multiline layout guidance](../../../docs/style.md#multiline-layout). The
changes group output arguments, wrap test assertions, and split long
diagnostic comments. Program tokens, test values, and output strings are
preserved.

All four affected unit tests passed in debug and under AddressSanitizer. The
search benchmark ran in both modes. Valgrind reproduced the baseline
long-double assertions in ZuBoxTest and floating-point assertions in
ZuDecimalTest.

The full Zu verifier scan covered 138 files with zero findings and no
coverage gaps.
