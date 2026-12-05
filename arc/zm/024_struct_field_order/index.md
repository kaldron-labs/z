# Struct field order

The Zm audit reported 51 `struct_field_order` findings across library code,
unit tests, and benchmarks. Shared struct fields now precede the member
functions. Fixtures with encapsulated state use classes with trailing private
fields. The test review restored the cache fixture's explicit constructor and
updated callback, comparison, and counter callers to use member functions.

The library changes preserve the scheduler overflow queue's callable interface
and place both priority queue flag printers' fields before their constructors.
The benchmark changes preserve the timed workloads and the ring message
alignment.

The module-wide verifier scan reported zero `struct_field_order` findings.
Focused runs supplied the system header for `ZmRingMirror.cc` and the test
configuration for `ZmHeapTest.cc`, closing the two default scan coverage gaps
with zero findings for the rule in either file.

All 13 targeted unit tests passed in debug and under AddressSanitizer. All seven
changed benchmarks built and completed smoke workloads normally and under
AddressSanitizer. Memcheck passed 11 tests and reported the same futex timeout
diagnostic in both scheduler tests on the baseline and on the repaired tree.
