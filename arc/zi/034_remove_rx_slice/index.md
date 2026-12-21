# Remove receive slices

Removed `Zi::RxSlice` and shared extraction. Managed FIX and FIXP now use
`ZiRxStream::extract()`. It detaches an exact head buffer directly and copies
the smaller side at a coalesced frame boundary, leaving the suffix queued
for the next frame. Fragmented frames continue to be gathered into a pooled
buffer. [Receive stream](../../../zi/src/ZiRxStream.hh) ·
[FIX framers](../../../zfix/src/ZfixRxFramer.hh)

FIXP retained-byte accounting uses the ordinary buffer charge. Pending
handshake responses choose the send path from the server link's transport
encryption flag. [FIXP link](../../../zfix/src/ZfixFIXPLink.hh)

The Zi extraction test now detaches the queued successor while retaining
the first frame and checks that the successor requires no further allocation.
[ZiRxStreamTest](../../../zi/test/ZiRxStreamTest.cc)

## Verification

Clang 21 release builds completed. The Zi and Zfix unit suites passed
658 TAP checks. The Zfix integration suite passed 15 of 16 programs,
including FIXP over TLS. The FIXP TCP fixture failed in the replay
scenarios. Rebuilding that fixture against the pre-change headers with
the same compiler and libraries reproduced the post-reconnect delivery
and initiator replay-completion failures. The source verifier reported
zero findings on edited lines, and `git diff --check` passed.
The [FIXP fixture investigation](../../zfix/013_fixp_receive_buffers/index.md)
traced the failures to the two test peers' buffer allocators.
