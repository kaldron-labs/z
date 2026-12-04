# Explicit test captures

[ZmAllocatorTest.cc](../../../zm/test/ZmAllocatorTest.cc) and
[ZmHeapTest.cc](../../../zm/test/ZmHeapTest.cc) use explicit lambda capture
lists at the ten reported sites. Workers copy read-only pointer values and
retain references to shared managers and result state until the owning test
joins them. The synchronous heap lookup callback copies the lookup pointer
and references the state it updates.

Both tests passed in debug, under AddressSanitizer, and under Memcheck. The
focused verifier runs reported zero `default_lambda_capture` findings.
