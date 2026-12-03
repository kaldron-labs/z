# Send TCP FIN with the final ZiTxStream buffer

For a connection-backed TCP stream, `out << payload << Zi::finish()` should
send the payload and gracefully disconnect. The TCP implementation of
`ZiTxStream::sendBuf_(buf, flags)` must carry `Zi::SendFlags::Finish()` with
that buffer to the physical Tx owner. As soon as that buffer becomes current,
call **`io.disconnect()` before its first send attempt**. Each TCP backend
consumes that signal at transmission. An explicit `io.close()` may abandon
the unsent remainder.

| Backend | Final nonempty buffer |
| --- | --- |
| Linux epoll | Call `sendmsg(fd, &msg, MSG_MORE)` for the final range, then shut down once all bytes are accepted. Linux can attach FIN to the queued tail. |
| Windows IOCP | Submit the final memory range with overlapped `TransmitPackets(..., TF_DISCONNECT)`. Winsock queues the bytes and initiates disconnect in one operation. TCP controls segment layout. |
| zutcp | Set FIN in the TCP header of the packet carrying the final payload byte when the send window allows it. Track that FIN in sequence space through acknowledgement. |

## Tx contract

| Request | While bytes remain | When the current send ends |
| --- | --- | --- |
| `io.disconnect()` | Keep the buffer, callback and offset live. Resume the same send after a short write or a writable notification. | After the transport accepts the final byte, finish local Tx completion and dispatch graceful disconnect once. An idle request can dispatch immediately. |
| `io.close()` | Abandon the unaccepted suffix, disarm the callback and release the context's buffer reference. Close takes precedence over a pending disconnect. | Dispatch immediate connection close once, including when called from setup with no buffer. The transport still owns any bytes or backing it already accepted. |

The drain boundary is the current final buffer. A producer with more output
queued should mark its actual last buffer when it installs it. During a drain,
`sync()` waits for local acceptance of that buffer or for an explicit close or
terminal error to end the operation. Peer acknowledgement and provider buffer
retirement have their own lifetimes. [Zi buffer contract](zi/README.md#buffers-and-streams)

## Implementation sequence

1. **Wire stream finish to the physical Tx context.** `Zi::TxStream::flush(true)`
   already delivers `Flush | Finish` to the concrete `sendBuf_` implementation,
   and `Zi::TxLayer` forwards finish through the stack. Start at
   `Ztcp::Link::TxStream_::sendBuf_()`, which currently rejects `Finish`.
   Carry the finish bit through both `txStream()` and `txStream_()`, through
   the link's send handoff, and into the physical connection's `ZiTx` queue.
   Apply the same mapping in the connection-backed TCP examples.
   [Stream and layer dispatch](zi/src/ZiTxStream.hh) · [Ztcp send path](ztcp/src/Ztcp.hh) · [TCP example](zi/example/zimxclient.cc)

   Associate finish with the final queue entry. For an idle sender, install
   the buffer with `io.init(...)`, then call `io.disconnect()` before returning
   to the send loop. For a busy sender, let earlier entries drain normally.
   When the completion callback promotes the final entry into `io.buf` and
   resets its offset, call `io.disconnect()` there, before control returns to
   the loop. A finish received with a null buffer marks the last pending entry
   in submission order, or requests graceful disconnect immediately if the
   queue is empty. It requires no dummy buffer. Reject later output for that
   connection after finish is admitted. Rollover, ordinary flush and destructor
   flush remain ordinary sends. [ZiTx queue admission and promotion](zi/src/ZiTx.hh)

2. **Represent the two requests in the Tx context.** Reuse the existing
   `Disconnect` bit for graceful intent and add a distinct close indication in
   the packed state. Make repeated requests idempotent and give close priority.
   Set the terminal intent before any call to `complete()` that can release a
   sync waiter. Keep the receive context's existing disconnect semantics.
   Document the Tx state, callback and ownership rules alongside the declarations.
   [ZiIOContext.hh](zi/src/ZiIOContext.hh) · [I/O ownership](docs/IO.md)

3. **Consume the request on the Tx owner.** In `ZiConnection::send_()` and the
   send loop, handle requests from setup and completion callbacks, including
   setup returning false or leaving an empty context. Check close before any
   further send or callback invocation. For graceful disconnect, use the
   accepted byte count and existing callback-managed offset to distinguish a
   partial send from a drained buffer. Keep the request across retries. Cover
   both explicit callback completion and the loop's automatic completion at
   end of buffer. A fatal send error must end the drain and release waiters
   through the existing error path.

   Completion callbacks can replace the buffer, call `init()` (which resets
   state), or synchronously start another send. Preserve terminal intent across
   callback dispatch and prevent another setup from replacing or extending a
   marked final send. Check this at the reentrant entry point as well as after
   the callback returns. Consume the terminal request once and hand off through
   the existing connection teardown functions, preserving Tx/Rx ownership and
   the peer/local disconnect cause. [ZiMultiplex.cc](zi/src/ZiMultiplex.cc)

4. **Pass the final range to the native socket backend.**

   - **Linux epoll.** The current TCP branch calls `::send()`. Use `::sendmsg()`
     for the final TCP send, with one iovec over the unsent suffix and
     `MSG_MORE` as the syscall's flags argument. Rebuild the range after a
     short write and retain the hint on retry. Ordinary TCP sends and UDP
     datagrams use zero flags. After full acceptance, dispatch the existing
     `shutdown(SHUT_RDWR)` promptly so the kernel can attach FIN to any queued
     tail. [Native send and shutdown](zi/src/ZiMultiplex.cc)
   - **Windows IOCP.** Resolve `WSAID_TRANSMITPACKETS` through the existing
     Winsock extension loader. Describe the final unsent range with one
     `TP_ELEMENT_MEMORY` element and submit it with `TF_DISCONNECT`. Retain
     the backing and overlapped operation until IOCP retirement. Handle
     immediate success and pending completion exactly once, dispatch the byte
     count and status to the Tx owner, then finish Rx teardown without issuing
     a second `DisconnectEx`. An explicit close during the operation must
     account for its cancellation completion. Use the existing disconnect
     path for an empty finish. If the extension is unavailable, drain with
     `WSASend` and then use `DisconnectEx`.
     [Winsock integration](zi/src/ZiMultiplex.cc) · [Microsoft TransmitPackets specification](https://learn.microsoft.com/en-us/windows/win32/api/mswsock/nc-mswsock-lpfn_transmitpackets)

5. **Set FIN during zutcp packetization.** Propagate finish from `sendMx()`
   into admission of the final range, before admission can wake the packetizer.
   Keep the context armed if the queue is full. Apply the same finish intent
   to zutcp's direct `Writer::sendBuf_()` path. Today `flushTCP()` constructs
   data references with `fin = false` and later constructs a FIN-only reference.
   Select `SentFrameRef::fin` on the segment that ends at the final byte offset,
   after accounting for segmentation, peer window and congestion allowance.
   The TCP header builder already maps that field to the wire FIN bit.

   FIN consumes one sequence number. Commit its send state on successful
   packet submission and retain it with the final range for loss recovery.
   If only the payload fits the available credit, send the bytes and keep FIN
   pending for the next eligible packet. Use FIN-only for an empty finish or
   an already transmitted tail. Keep `shutdownMx()` idempotent when the final
   range already requested FIN. Route an immediate request to the plugin's
   close path. For plugin UDP, finish the pending datagram on
   graceful disconnect and honor close even while route resolution is pending.
   A late route or writable callback must observe teardown before submitting
   data. Preserve provider leases through retirement in both paths.
   [TCP submission](zutcp/src/ZutcpCxn.hh) · [Plugin teardown](zutcp/src/Zutcp.cc) · [UDP submission](zutcp/src/ZutcpUDP.cc)

6. **Migrate direct context callers by intent.** In `LoopCxn::sendServer()`, mark the
   echo buffer final immediately after setup, keep its completion callback
   advancing the offset, and use `io.close()` for intentional abandonment on
   failure. Audit Tx setup failures and send-error callbacks separately from
   successful last writes. In queued senders, check the handoff to the next
   buffer and preserve each producer's existing completion or failure
   notification. Document `out << payload << Zi::finish()` as the TCP stream
   idiom in the Zi README and describe when `sync()` wakes in the I/O guide.
   [Loopback caller](zi/test/ZiMxLoopTest.cc) · [Queued sender](zi/src/ZiTx.hh)

## Verification

- Start at the public Ztcp stream API. Write a payload spanning several
  buffers and finish with `out << Zi::finish()`. Exercise both stream entry
  points, first with an idle sender, then with earlier output pending. Observe
  the physical Tx context on the first send attempt for each buffer. Only the
  final buffer should have disconnect set, including when promoted from the
  queue. Verify the peer reads all bytes in order followed by EOF. Repeat
  with a plain flush followed by another write, and with an empty finish both
  behind pending data and on an idle connection. Use the existing stream flag
  tests for layer forwarding and the TCP loopback fixture for transport behavior.
  [Stream tests](zi/test/ZiTxStreamTest.cc) · [TCP loopback tests](ztcp/test/ZtcpLoopTest.cc)
- Extend the context unit tests for a graceful request on an armed buffer,
  close during drain, repeated requests and idle teardown. Verify buffer,
  callback and offset lifetime. Exercise terminal requests from setup and from
  completion, including a completion that attempts to install another buffer.
  [ZiIOContextTest.cc](zi/test/ZiIOContextTest.cc)
- Drive a deterministic short write followed by `EAGAIN` and a writable
  retry. Check the exact suffix submitted on retry and that a pending
  `sync()` waiter wakes only at terminal local completion. Repeat with close
  between attempts and with a fatal send error. In both cases verify the
  suffix is never resubmitted and teardown is reported once.
- On Linux, observe `sendmsg` receiving `MSG_MORE` on the first marked attempt
  and on each suffix retry. On Windows, verify the final memory range and
  `TF_DISCONNECT` at submission, then exercise immediate completion, pending
  completion and close during pending I/O. For both kernels, assert exact
  payload followed by EOF on loopback and one teardown notification.
- In zutcp's packet fixture, finish a multi-segment payload with enough
  credit and inspect the serialized TCP headers. Require FIN on the last
  data segment, clear on its predecessors, and no extra FIN-only packet.
  Drop that final segment, verify recovery of the final bytes and FIN, and
  acknowledge through the FIN sequence number. Cover empty finish, a window
  that fits exactly the payload, and a rejected packet submission followed
  by retry. Also exercise close during a queue stall and UDP close during
  route resolution. Check lease retirement in each path.
  [zutcp data tests](zutcp/test/ZutcpDataTest.cc)
- Build from the repository root with `make -j8`, then run the affected Zi,
  ztcp and zutcp unit and integration suites and tests for migrated callers using
  their directory-level `make test` targets. [Build and test guidance](docs/BUILD.md)
