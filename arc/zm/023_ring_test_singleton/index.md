# Ring test singleton accessor

[ZmRingTest2.cc](../../../zm/test/ZmRingTest2.cc) centralizes each ring test
singleton in `App::instance()`. The verifier compares the enclosing class
with the singleton owner using Clang declaration identities, including when
a template argument contains a scoped type name. Lookups from a different
specialization remain reportable.

All eight `singleton_lookup` findings cleared in the focused verifier run.
All 47 verifier tests passed, and the ring test passed in debug, under
AddressSanitizer, and under Memcheck.
