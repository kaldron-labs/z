# FIXP receive buffers

The FIXP TCP integration fixture intermittently lost the first reports after
establishment or timed out during outbound replay. The same failures occurred
with the headers from before the [receive slice removal](../../zi/034_remove_rx_slice/index.md).
Both raw peers already used ordinary extraction.

## Cause

The client peer supplied its output allocator to the receive framer. The
server peer supplied its transmit allocator directly. Both produced
`ZiIOBuf` objects. The receive queue needs `ZiRxQueue::Node` objects with
space for two intrusive list pointers. [Transport buffer types](../../../ztcp/src/Ztcp.hh)

When a frame fills its buffer, `extract()` returns that buffer directly.
When the frame is larger than a coalesced suffix, it copies the suffix to
a new buffer and puts it at the front of the queue. On the Linux x86-64
Clang 21 build, the queue wrote its links at offsets 64 and 72. The
transmit buffer's data began at 64, so those writes overwrote the first
16 bytes of the next frame. The receive buffer's data began at 128.
[Extraction](../../../zi/src/ZiRxStream.hh) · [Queue insertion](../../../zm/src/ZmList.hh)

One traced TCP read delivered a 50-byte `EstablishmentAck` and a 22-byte
`Sequence` together. The peer signalled readiness on the acknowledgment,
then closed before the first reports could arrive. Replaying the same
72 bytes in memory with the transmit allocator turned the queued
`Sequence` header into zeros. The replay peer also received a 50-byte
`Retransmission` and a 16-byte order in one read. In both live cases,
the second extraction failed with `Status::Encoding` after queue insertion
cleared the SOFH encoding identifier. In-memory checks with a 22-byte
sequence, one 16-byte order and two 16-byte orders all preserved the
suffix with the receive allocator.

## Correction

Both raw peers now obtain split and gather buffers from their link's
registered receive allocator. [Client peer](../../../zfix/itest/fixp_io_test.cc) ·
[Server peer](../../../zfix/itest/fixp_initiator.hh)

## Verification

The corrected TCP fixture passed 50 consecutive runs with the headers
from `796a1828a` and another 50 with those from `be4d29dea`. After the
Clang 21 release rebuild, the repository's TCP executable passed 100
consecutive runs. The full Zfix integration suite passed all 16 programs
and 279 TAP checks, including FIXP over TCP and TLS. The change verifier
reported zero findings on the two edited lines.
