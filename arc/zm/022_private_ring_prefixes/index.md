# Private ring member prefixes

The benchmark [zmringbench.cc](../../../zm/bench/zmringbench.cc) and
[ZmRingTest3.cc](../../../zm/test/ZmRingTest3.cc) use `m_` prefixes on their
private `App` fields. The focused verifier scan cleared all six prefix
findings. The ring test and a benchmark run passed normally and under
AddressSanitizer.

Memcheck reported the same futex timeout warning for the test before and
after the field renames.
