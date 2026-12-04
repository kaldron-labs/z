# Test struct field order

The Zu test fixtures now declare public data before member functions, as
required by the [struct layout rule](../../../docs/style.md#class-and-struct-shape).
The edits address 11 findings across seven test programs. Field order relative
to other data and constructor behavior are preserved. The public character
array in [ZuCmpTest.cc](../../../zu/test/ZuCmpTest.cc) uses the name `data`.

All seven affected tests passed in debug and under AddressSanitizer with
leak detection enabled. Six passed Memcheck. ZuCmpTest reproduced the
existing uninitialized-value reports at its `log(int(...))` call.

The Zu verifier scan covered 138 files with zero `struct_field_order`
findings and no coverage gaps.
