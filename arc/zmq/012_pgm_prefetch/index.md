# 012 · PGM checksum prefetch removal

Removed the private processor header and both pairs of prefetch hints from
the [checksum-copy routines](../../../zmq_pgm/src/ZmqPGMChecksum.cc).
The hints targeted the first bytes immediately before use. The archive
contained no measurements supporting them.

The Linux PGM unit suite passed. Clang compiled the checksum source at
`-O3` for SSE2 and AVX2. Disassembly confirmed the SIMD routines remained
and neither object contained prefetch instructions. Performance was not
benchmarked.
