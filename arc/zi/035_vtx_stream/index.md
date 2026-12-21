# Type-erased transmit stream

[ZiVTxStream](../../../zi/src/ZiTxStream.hh) binds allocation and send callbacks
at run time. The base stream handles rollover, explicit flush, finish and
sticky failure. The sender receives the buffer and flags together. Destruction
discards pending output without calling the sender.

[ZiTxStreamTest](../../../zi/test/ZiTxStreamTest.cc) exercises the adapter
with bound member functions and a captured lambda. It checks moves, explicit
completion, rejection, and destruction with pending output.

The Linux Clang release build passed all 181 Zi unit checks with loopback
access. Valgrind reported no errors or lost memory in ZiTxStreamTest.
The source verifier reported existing alignment findings on unchanged lines.
