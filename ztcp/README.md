# Ztcp: Asynchronous TCP links

Ztcp provides CRTP client/server links over `ZiMultiplex`, with pooled receive
and transmit streams and explicit Rx/Tx ownership. It supplies TCP connection
lifecycle and byte transport; application framing belongs in the link's parser.
Include `<zof/Ztcp.hh>` and link `libZtcp` and its framework dependencies.
For encrypted transport see [Ztls](../ztls/README.md); for HTTP applications use
[Zhttp](../zhttp/README.md).

## Clients and servers

A client derives from `Ztcp::Client<App>` and defines a link derived from
`Ztcp::CliLink<App, Link, RxBufAlloc, TxBufAlloc>`. A server uses
`Ztcp::Server<App>` and `Ztcp::SrvLink` instead. Select allocator policies with
`Ztcp::RxBufAlloc<N, MaxSize, HeapID>` and `Ztcp::TxBufAlloc<N>` on the link.
These aliases describe allocators; `Policy::Buf` names the queue-node header.
During initialization the hub acquires the link's typed network Rx allocator
and retains it for listen, connect and reconnect. A caller can supply an
existing typed Rx allocator through the hub parameters' `rxAllocator()` setter.
The hub retains that exact handle. The receive allocator preserves the
`ZiRxQueue::Node` base. Supply the primary Tx allocator through the
`txAllocator()` setter and keep the multiplexer alive until every dependent
buffer has been returned.

Client links implement `connected(Ztcp::Connected)`, `connectFailed(bool)`,
`disconnected(bool)` and `process(Ztcp::RxStream &)`. The application may set
its reconnect policy through `reconnFreq()`. On the server, supply `localIP()`,
`localPort()`, `nAccepts()` and `accepted(const ZiCxnInfo &)`, plus listener
success/failure callbacks. An accept callback can choose an existing application-owned link, acquire
an ephemeral link through the hub, or allow the connection to identify its
link after one or more reads. The example creates an ephemeral link:

```cpp
ZiConnection *App::accepted(const ZiCxnInfo &info) {
  ZmRef<Link> link = new Link(this);
  auto cxn = new Link::Cxn(this, info, link.ptr());
  ownLink(ZuMv(link));
  return cxn;
}
```

The link owns its current connection. The connection borrows the bound link
on application Rx and owns its I/O queues and receive stream. Use `cxn()`
on application Rx, `txCxn_()` on application Tx, and `cxnRef()` to retain
the physical connection selected at the point of a cross-owner handoff.

The full types and their lifetimes are demonstrated by
[ztcpclient.cc](example/ztcpclient.cc) and
[ztcpserver.cc](example/ztcpserver.cc). These are complete applications, whereas
the snippets here are extracts used inside those application/link types.

## Multiplexer and lifecycle

Construct a configured `ZiMultiplex` and attach any plugin before requesting
allocators. Acquire the Tx allocator and initialize the hub with
`Ztcp::ClientParams(&mx, rxThreadID, txThreadID)` or `ServerParams` while
the allocator registry is open. The following start call performs deferred
allocation if needed.

```cpp
auto tx = App::Link::txAllocator(&mx);
Ztcp::ClientParams params(&mx, rxThreadID, txThreadID);
params.txAllocator(tx);
if (!app.init(ZuMv(params))) return false;
if (!mx.start()) return false;
if (!app.start()) return false;
```

Check initialization and start results. The thread IDs select transport work
destinations; they may differ from the low-level socket Rx/Tx threads. Both
application and Tx streams allocate through the supplied primary Tx policy.
Request additional Tx TCP allocators from the multiplexer before allocation or
start. Send buffers from those handles directly with `link.send(buf)`. Kernel
allocators supply built-in storage for ordinary buffers, with separate heap
backing for larger allocations and growth through the original allocator.
Plugin-backed Rx allocators prepare typed stubs and the transport attaches
packet backing on delivery. Each accepted connection inherits its listener's
allocator, and rearming uses the allocator carried by the connection.

For clients, retain the link with `ZmRef`, call `connect(host, port)` and handle
completion asynchronously. Retire application-owned bound client links before
stopping the client hub. For servers, call `listen()` after start. Server
`stop()` drains the listener and physical connection retirement before
`final()`. Keep the application, multiplexer and buffer infrastructure alive
until links and queued callbacks have quiesced, then stop the multiplexer.
Do not block an Rx/Tx callback waiting for work that needs the same scheduler.

A server retains the actual bound address, so `localPort() == 0` requests an
ephemeral listener that `stop()` can remove. A success callback arriving after
stop begins closes that new listener; late failures/retries cannot reopen it.
`listen()` accepts requests only while the hub is starting/running. After stop
completes, the same hub may start/listen again with its retained configuration.
Call `final()` after failed initialization before correcting parameters and
initializing again. Zfix's [integration suite](../zfix/itest/README.md) exercises
failed startup, bind conflicts, exact-port rebinding and pending-listen shutdown
through the production transport hubs.

## Admission and rebinding

Return `new Link::Cxn(this, info)` to accept before selecting a link.
The server retains the connection until it binds or closes. An outgoing
application can call `dial<Link>(ip, port)` to start the same pending
lifecycle over a connected client socket. The pending connection enters
`pendingConnected(Cxn *)` and delivers buffered data through
`processPending(Cxn *, Ztcp::RxStream &)` on application Rx. A pending
parser can send using the connection's `allocTxBuf_()` and `send()`, and
return a negative result to reject the peer. Use `pausePending_()` and
`resumePending_()` while awaiting an admission decision. Buffer credits
continue to bound retained input while admission is paused.

Use `cxn->bind_(link, done)` on application Rx. Tx resolves the bind and
any earlier final send in publication order. The completion runs on
application Rx, after a successful binding's Tx route is ready. A move
preserves retained bytes and physical output. Binding an occupied link
closes its incumbent, and the same-link case keeps the current generation.
Applications can validate a connection or target using
`bindAllowed_(Cxn *, bool attaching)` before either association changes.

The logical loss hook `bindingLost(Cxn *, bool peer, bool replacing)`
identifies the originating connection. Its default calls `disconnected(bool)`
when the link has no replacement. An application can observe the native
lifetime independently with `physicalConnected(Cxn *)` and
`physicalDisconnected(Cxn *)` on its hub. A preselected link rejected before
attachment receives `bindingRejected_(Cxn *)`. A native setup failure that
discards the connection before installation supplies a null connection.

The hub parameters set a pending connection limit (`maxPending`),
receive credit in bytes (`pendingRxCap`), and an admission timeout in
seconds (`pendingTimeout`). Listener stop waits for pending connections, installed
connections, displaced sockets, and their native teardown continuations.
Hub telemetry reports installed physical sockets in `nCxns` and the subset
awaiting link admission in `nPendingCxns`. Logical link counts have their own
fields.

## Receiving and framing

TCP delivers a byte stream: one read can contain a partial message or several
messages. `process()` receives a `Ztcp::RxStream`; use its `consume()` API to
recognize a complete frame before acting on it. The ping/pong examples use a
six-byte frame and preserve incomplete input until enough bytes arrive.
Return parser progress as the stream contract expects; do not equate one
callback with one application message.

The two callbacks to `consume()` separate boundary detection from delivery of
the recognized bytes. Inspect [ZtcpStreamTest](test/ZtcpStreamTest.cc) for
fragmentation and consumption behavior. Spans into received buffers are
borrowed; copy required fields or retain appropriate buffer ownership before
posting application work elsewhere.

## Transmitting and failures

Inside a link, write through the pooled transmit stream and flush explicitly:

```cpp
void sendPing() {
  auto tx = txStream();
  tx << "ping\r\n" << Zi::flush();
}
```

Install `txErrorFn(ZiTxErrorFn{...})` to handle transmit errors. Zi closes
the originating physical socket after a native write failure. TCP
completion runs on application Rx and uses the admitting binding.
Override `bindingSent(Cxn *, uint64_t generation, ZmRef<ZiIOBuf>, bool ok)`
when the application needs that identity. The default delegates to
`sent(ZmRef<ZiIOBuf>, bool)`. A writer captures its binding at construction,
so delayed flushes and final sends cannot change another binding. A local
flush reports submission to the transport. Use an application-level response
for peer delivery confirmation.

To try the examples in separate terminals after building:

```sh
./ztcp/example/ztcpserver 127.0.0.1 18080
./ztcp/example/ztcpclient 127.0.0.1 18080 3
```

Choose an available port for manual use; automated test reservations are listed
in the top-level testing guide.

## Examples and tests

Run `make -C ztcp test` after building the module in a configured tree.
`ZtcpLoopTest` checks the link-specific Rx policy acquired during server
initialization and the supplied Rx handle retained during client
initialization. It verifies the same handles in listener, accept and outbound
connection callbacks. The fixture collects worker diagnostics and reports them
on the test thread after owner drain. It also checks fragmented admission,
coalesced payload, binding and final-send ordering, displacement under
receive and output pressure, and pending dial cancellation.

Outgoing TCP links resolve hostnames asynchronously and consume the resolver's
terminal continuation before submitting a socket connect. Keep the hub and
multiplexer alive while these callbacks drain. A later attachment supersedes an
earlier reconnect attempt and cancels its retry timer. Disconnect an idle link
before releasing it if the link has scheduled a retry. Client hub stop waits
for outstanding client dials, including preselected dials whose native setup
arrives during stop. Busy links reject overlapping connects before changing
the destination. `connectRetired_()`
starts protocol owner drain after pre-readiness failure, and `connectFailed()`
reports native failures.
