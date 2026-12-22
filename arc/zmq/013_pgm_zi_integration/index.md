# 013 · PGM connection and packet storage

[ZiIf::mreq](../../../zi/src/ZiIf.cc) selects the local address, membership
and destination on Linux. The [PGM connection](../../../zmq_pgm/src/ZmqPGMCxn.hh)
uses these with ZiMultiplex for UDP and native PGM. Removed the private
interface and translation layers, address wrappers and duplicated settings.

`Cxn` owns the connection state. `PGM` registers the Zi allocators, then
passes them and the configuration to `Cxn::init()`. Once the endpoints are
ready, `Cxn::start()` accepts the output callback. The adapter reads group
membership and message limits through const accessors. The two workers
use one configured window size. The fixed heartbeat schedule and retry
intervals are class constants. On the Linux x86-64 build the connection
shrank from 1,280 to 1,216 bytes and no longer allocates a heartbeat array.

Rx and Tx windows store [packet metadata](../../../zmq_pgm/src/ZmqPGMPacketState.hh)
by value. References keep Zi I/O buffers alive across delivery and repair.
The unit test retains a message while both windows wrap.

The [Tx window](../../../zmq_pgm/src/ZmqPGMTxWindow.hh) lives in the
connection. Its lock protects slot replacement and the repair queue.
Rx retains the buffer while sending without the lock and checks that the
sequence still owns the slot before completing the repair. Atomic sequence
boundaries support source path messages. Rx and Tx share the byte counter.

[Zmq::Protocol](../../../zmq/src/ZmqProtocol.hh) reserves the Hub's workers.
ZmScheduler wakes Rx to process [PGM deadlines](../../../zmq_pgm/src/ZmqPGMTimer.cc).
Tx posts the completion time to Rx for heartbeat scheduling. Each worker
uses ZmRand for random numbers. These changes removed the timer mutex and
the per-connection generator.

NAK, N-NAK and NCF share one packet format. Each address has its own family
and size. The decoder checks the complete option list before a window update.
The sender confirms all requested sequence numbers together. The
[unit tests](../../../zmq_pgm/test/ZmqPGMTest.cc) cover all four address
family combinations, the maximum list, truncation and the 16-option limit.

Renamed the receiver and connection sources, removed trailing underscores
from header names and replaced the aggregate header with direct includes.
TxCounter lives with the connection statistics. Session identifiers use
value construction, comparison and stream output. Initialization and startup
return a union of void and ZeException. Zi logging captures values for
deferred formatting. Zmq::Fixed32 retains the original fast integer width.
Only labeled `#endif` directives retain block comments.

Checked both Linux builds, all 23 headers individually, ZiPlatformTest,
the Hub tests and ten runs of the PGM unit and interoperability suites.
The kernel UDP, native and shared-port fixtures and the AF_PACKET UDP and
native fixtures passed. Strict-aliasing builds produced identical parity
checksums over 5,348 recoveries. A separate single-slot test exercised
eviction during repair and retry after a failed send.

The scoped zverify run reported 55 member alignment findings in eight
unchanged Zi, Zpkt and Zutcp headers. It reported no proven findings in the
changed files.

The C++ cast review included conditional compilation paths. Clang reported
no old-style casts in the 24 module and test translation units with AVX2,
Galois SIMD, histograms and absolute expiry enabled. The SIMD recovery check
matched the scalar checksum. The checksum-copy check covered 2,047 lengths
with different source and destination alignments.
