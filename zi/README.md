# Zi: Framework I/O

Zi integrates files, sockets, DNS, event loops, shared-memory rings and logging
with Z's scheduler and allocation model. Include individual headers such as
`<zof/ZiMultiplex.hh>` and link `libZi` with its dependencies. Application TCP,
TLS, HTTP and WebSocket protocols live in their own modules; serialization
lives in [Zf](../zf/README.md), [Zfb](../zfb/README.md) and [Zpb](../zpb/README.md).

## Files and filesystem utilities

`ZiFile` owns a file handle and supplies open/read/write, mapping and filesystem
operations. Check `Zi::OK` and inspect `file.error()` on failure:

```cpp
#include <zof/ZiFile.hh>

bool writeFile(const Zi::Path &path, ZuCSpan bytes) {
  ZiFile file;
  if (file.open(path, ZiFile::Write | ZiFile::GC) != Zi::OK) return false;
  return file.write(bytes.data(), bytes.length()) == Zi::OK;
}
```

Choose open flags deliberately: the example's `GC` mode creates/truncates the
output. `ZiFileTxStream` adapts a file to Z stream output; check `flush()` for
write failures. `ZiDir`, `ZiGlob` and `ZiStat` cover directory traversal,
patterns and metadata. `ZiCSV` adds file-based CSV reading/writing over reflected
records; in-memory CSV formatting is in Zf.

## Socket multiplexing and event loops

`ZiMultiplex` combines scheduler destinations with Linux epoll or Windows IOCP.
Configure `ZiMxParams`, including its nested scheduler and `rxThread`/`txThread`,
before `start()`. Connections expose receive/transmit callbacks and lifecycle
notifications; use the higher-level [Ztcp guide](../ztcp/README.md) for a complete
client/server application rather than reimplementing link management.

`ZiRx::recv<Body>(connection, state)` admits one original transport chunk.
It obtains receive storage from the connection's packet allocator and disarms
reception before transferring the buffer to `Body`. The consumer requests the
next chunk after processing or an asynchronous continuation; this mode performs
no framing accumulation or payload copy. Existing framed `ZiRx` modes continue
to gather application messages separately when required.

### Transport plugins

Construct a stopped multiplexer and initialize the plugin with its address.
Move the initialized plugin into that same multiplexer with
`mx.plugin(ZuMv(plugin))` before the first allocator request, explicit
allocation, or start attempt. Registering the same nonnull plugin again is
idempotent within that window. A null plugin, a different multiplexer, a switch
to another plugin, or a registration after the window closes is a fatal
application error. The binding is permanent. The multiplexer drives the
plugin's allocation, activation, stop, and finalization, including
finalization when it never started.

During initialization, a protocol requests its typed `Rx` allocator from the
multiplexer and keeps the returned handle for `listen`, `connect`, or `udp`,
including retries and reconnects. Each operation selects its own receive
allocator in both kernel and plugin modes. An accepted connection inherits the
listener's handle. In kernel mode the protocol allocates receive objects with
built-in storage. In plugin mode the protocol allocates typed stubs and the
transport attaches packet storage from the common ingress pool on arrival.
Applications can allocate outgoing and local buffers directly through their
`TxTCP`, `TxUDP`, and `App` handles.

The Windows kernel backend reads the received UDP traffic-class byte and
sets the outgoing ECN bits per datagram. Configure outgoing DSCP through
Windows QoS policy. IPv6 wildcard UDP sockets accept IPv4-mapped peers.
[Winsock ECN](https://learn.microsoft.com/en-us/windows/win32/winsock/winsock-ecn) ·
[Windows QoS policy](https://learn.microsoft.com/en-us/windows-server/networking/technologies/qos/qos-policy-manage)

The first `Rx` request sets the plugin's common ingress pool, which later Rx
specializations share. Each native Tx request can contribute a distinct pool,
including multiple pools with the same role. Each pool exposes its immutable
`type` and its geometry through the allocator's `pool` member. Built-in
allocators have a null `pool`.

Request every allocator, including `App`, before allocation. Optional
`mx.alloc()` passes the collected pools to a deferred-backing plugin and returns
`ZuUnion<void, ZeException>`. A successful explicit call makes its native Tx
storage available before start. Start allocates implicitly when necessary,
reports allocation errors, and leaves the multiplexer stopped on failure.
Every allocator request returns `nullptr` once the first allocation begins,
including a repeat after failure. A retry uses the same pool set. Existing
handles remain usable, and App storage is independent of packet backing.
Successful allocation survives stop, restart, and activation failure.
`findAllocator<Concrete>()` retrieves a matching existing registration without
creating an allocator, including after registration closes. Serialize lookup
with registration and teardown.

Keep receive state on Rx and transmit state on Tx. Public `rxRun`/`rxInvoke`
and `txRun`/`txInvoke` hand work to the owner; internal underscore variants
assume the caller is already there. Stop ingress and drain outstanding work
before destroying owners or stopping their scheduler.

`ZiEventLoop` is a separate adapter for external handles/sockets, such as libpq
connections. It uses epoll on Linux and a Windows wait-based backend, rather
than the socket-only IOCP path. Follow its asynchronous start/stop result
callbacks. [ZiEventLoopTest](test/ZiEventLoopTest.cc) and
[ZiMxLoopTest](test/ZiMxLoopTest.cc) exercise the two interfaces.

### Raw IP endpoints

Register an `Rx` allocator and a `TxRaw` allocator on the workload's
multiplexer before allocation. Call
`mx.raw(connected, failed, localIP, remoteIP, protocol, rxAllocator, options)`
or use `raw_` from the Rx owner. Use `0.0.0.0` or `::` to bind a wildcard
explicitly. The optional remote IP is the default Tx destination.
`ZiTxContext::dst` selects a destination for the current send. Raw endpoint
addresses use port zero. Configure multicast groups, interface, hop limit,
and loopback through `ZiCxnOptions`. The selected provider handles setup and
reports unsupported protocols, missing privileges, or failed membership
through the ordinary failure callback.

Each successful raw receive delivers one IP datagram starting at
`io.buf->data()`. Linux epoll and Windows IOCP preserve kernel IPv4 headers.
For IPv6 they synthesize a fixed header from the delivered payload and
ancillary data. The synthesized flow label is zero. The Linux backend
requires IPv6 packet info and hop limit. IOCP uses zero for unavailable
hop limit or traffic class. Zutcp exposes the original IPv4 or IPv6
packet range from the ingress frame. Inspect `io.buf->synthIP()` for header
provenance after retaining the buffer.

`ZiRxContext::src` and `dst` hold the source and destination socket addresses.
On UDP these carry distinct ports. `ifIndex`, `flags`, and `tos` describe
the current receive and must be snapshotted before the next one. Kernel
providers get the local destination IP from packet info. On raw sockets
they drop datagrams with truncated payload or missing required metadata.
Keep retained receive storage alive only while its allocator and owning
multiplexer are alive.

Send the upper-layer payload in a buffer from the workload's `TxRaw`
allocator. The provider adds the IP header. Linux requires `CAP_NET_RAW`,
and Winsock requires administrator privileges and a raw-capable provider.
See the [isolated Linux fixture](itest/README.md#raw-ip).

## Common I/O object model

Zi provides the foundational I/O framework. Protocol implementations built on
it are required to adopt the following generic object model consistently,
including its client/server ownership and lifetime relationships. The names
`Hub`, `Link`, `Pool` and `Cxn` describe roles shared across protocols.

The framework supplies the common hub, link and pool interfaces as `Ztc::Hub`,
`Ztc::Link` and `Ztc::Pool`, declared in Zi's `ZtcHub.hh`, `ZtcLink.hh` and
`ZtcPool.hh`. Socket transport is provided by `ZiMultiplex` and `ZiConnection`;
protocol types implement the model on that foundation. The model follows
verbatim.

### Z I/O generic object model

- Client-side:
  - `Hub`:
    - owns `Link`s and `Pool`s
    - explicitly configured
    - can be started/stopped under app control
    - long living, typically the same lifetime as the process
  - `Link`:
    - explicitly instantiated by the app
    - used as an explicitly selected outbound route
    - specifies destination
    - long living, typically the same lifetime as the process
    - encapsulates application message processing
    - sometimes termed "line" or "session" in other frameworks
  - `Pool`:
    - load-balancing group of `Link`s
  - `Cxn`:
    - instantiated by the transport when the app starts the `Link`, causing a `connect`
    - owned by a `Link`
    - transient and can be short-lived
    - typically automatically re-instantiated via reconnection under `Link`/`Hub` control
    - encapsulates transport state
- Server-side:
  - `Hub`:
    - owns or tracks application links as configured
    - tracks live physical connections and owns unbound admissions
    - can be started and stopped under application control
  - `Link`:
    - carries application message processing and logical session identity
    - may be created at acceptance or selected after a transport or application handshake
    - owns its current connection and can survive replacement
  - `Cxn`:
    - is instantiated when the transport accepts a connection
    - owns socket-scoped input, output and transport state
    - borrows its attached link on the application Rx shard

### Mapping the model to Zi and protocol types

| Model name | Framework type | Protocol implementation |
| --- | --- | --- |
| `Hub` | [`Ztc::Hub`](src/ZtcHub.hh) supplies common control, link/pool enumeration and telemetry. | A protocol hub implements lifecycle and ownership; for TCP, `Ztcp::Hub<App>` underlies `Ztcp::Client<App>` and `Ztcp::Server<App>`. |
| `Link` | [`Ztc::Link`](src/ZtcLink.hh) supplies common up/down control and telemetry. | A protocol link carries application processing and routing state; TCP uses `Ztcp::CliLink` and `Ztcp::SrvLink`. |
| `Pool` | [`Ztc::Pool`](src/ZtcPool.hh) supplies the common link-pool telemetry and queue enumeration interface. | A client protocol pool implements grouping and load balancing of outbound links. |
| `Cxn` | [`ZiConnection`](src/ZiMultiplex.hh) supplies socket transport state, receive/send operations and connection callbacks. | A protocol connection owns one native transport lifetime. TCP uses `Ztcp::Cxn<App, Link>` in both roles. |

`ZiMultiplex` supplies the scheduler and socket I/O runtime used by protocol
hubs. A hub uses it to connect or listen; the multiplexer is a separate runtime
object from the model's `Hub`. `ZiCxnInfo` supplies connection metadata,
including local and remote addresses. At the socket API boundary, a
`ZiConnectFn` completion callback returns the concrete `ZiConnection` subclass
for an outgoing connection or an accepted incoming connection. The
protocol may construct that connection with an initial link or let the
application select a link after receiving data.

Both TCP link roles hold a `ZmRef<Cxn>` and the connection borrows its
current link on application Rx. A pending connection can accept input
and emit physical output before installation. Moving it to another link
preserves the connection's stream, queued output and physical identity.
See the [Ztcp guide](../ztcp/README.md) for admission, transfer, and teardown.

The model's `Pool` groups links for outbound routing. The receive/transmit buffer
pools described below allocate I/O storage and serve a different purpose.
Protocol-specific transport machinery must retain the same distinction between
application links and transient transport connections, even when a logical
connection does not correspond one-to-one with a socket.

## Buffers and streams

`ZiIOBuf` provides pooled, reference-counted I/O storage. Configure the pool for
your message sizes and keep buffers alive through asynchronous output.

The multiplexer owns the allocators it returns. The application serializes
allocator requests with other requests, allocation, start, and teardown.
A network allocator is permanently bound to its multiplexer. Selection for I/O
uses an existing handle, and each submitted buffer identifies its Tx allocator
independently of its `owner`. The original allocator is preserved during
storage growth and when the application retains part of a received buffer.
Reserve `App` for local storage such as parser copies and scratch buffers.

A pool supplies registered backing through `alloc()` and `free()`. Its geometry
is `count`, `size`, `align`, `headRoom`, and `tailRoom`. Allocators retain their
pools through the last registered return. Tx allocation returns immediately and
can return null when the pool is exhausted.

On a connection-backed TCP stream, `out << payload << Zi::finish()` marks the
last buffer for graceful disconnect. Earlier queue entries drain in order. An
empty finish marks the last pending entry, or disconnects immediately when idle.
An ordinary flush keeps the connection available for subsequent writes.

At the physical Tx context, `io.disconnect()` drains the current final buffer.
`io.close()` abandons its unsent suffix. Both finish
connection operations and release I/O contexts before reporting closure. Stop
drains I/O while retaining the registered allocators. Return dependent buffers
before teardown so plugin finalization can release its backing while allocator
storage is still valid.

`ZiRx`/`ZiTx` and `ZiRxStream`/`ZiTxStream` manage receive/transmit flow; stream
parsers must handle fragmented input, while writers should flush at deliberate
message boundaries. A span into a buffer is only a view, not an ownership token.

`ZiVTxStream{maxSize, headRoom, tailRoom, allocFn, sendFn}` binds the
`ZiTxStream` callbacks at run time. The allocator receives the required
headroom. The sender takes ownership of the buffer and receives
`Zi::SendFlags`. Rollover passes zero flags. A finishing flush passes
`Flush | Finish` and can have a null buffer. Check `flush()` or `flush(true)`
for success. Destruction discards any pending output without calling the
sender.

`ZiRx` provisions connection receive contexts exclusively from
`ZiCxnInfo::rxAllocator` (`Rx`). Its CRTP `rxAllocator()` hook
supplies App storage for framing and the memory-only receive entry points.
An exact complete message retains the received backing; incomplete messages
accumulate in callback-local App storage. Trailing bytes for asynchronous Body
callbacks are copied into that App storage before delivery. App buffers never
become transport receive targets, and a registered receive stub is left empty
until its backend attaches packet backing. Body completion, disconnect and
explicit rearm retire the old accumulator through the callback lifetime;
owner-directed rearm also notifies the transport plugin.

Use `ZiRxContext` and `ZiTxContext` for low-level receive and transmit
callbacks, respectively. Both are defined in `ZiIOContext.hh`.
Transport-specific buffer allocators in Ztcp/Ztls reuse this infrastructure.
Avoid copying whole payloads into queued lambdas; pass buffer references and
small fixed metadata instead.

### Context addresses

Use `io.src` and `io.dst` in both directions. TCP sets the addresses once
before the connected callback. Rx sees peer to local and Tx sees local to
peer. Both pairs survive buffer replacement.

UDP and raw Rx report each packet's sender and destination when available.
On Tx, `src` describes the configured local endpoint, which can be absent or
wildcard. Use `dst` in place of the former Tx `addr` field for a per-send
override. A null destination selects the configured peer if one exists.
Set an explicit destination for an unconnected endpoint without a peer.

`info().local` and `info().remote` remain stable across receives and sends.
Use `info().ipType()` for the endpoint family. Rebuild all consumers after
the context and connection information layout changes.

## Addresses and asynchronous DNS

`ZiIP` represents socket addresses and supports textual conversion.
`ZiResolver` integrates c-ares with the event loop and scheduler. Its parameters
select address families, DNS servers, timeout and retry policy; preserve query
and callback lifetimes through completion/cancellation. See
[ZiResolverTest](test/ZiResolverTest.cc) for isolated resolver setup and callbacks,
and [ZiIPTest](test/ZiIPTest.cc) for address handling. A particular higher-level
protocol may expose a narrower address/discovery profile than the resolver.

## Resolver lifecycle

`ZiResolver` uses `ZmEngine` to control the complete DNS runtime. Configure it
with `init(params, failFn)` while stopped. Asynchronous `start(fn)` and `stop(fn)`
complete with a boolean; startup diagnostics and runtime failures go to the
configured `ZiEvent::FailFn`. Query results keep their existing typed errors.
Repeated operations and pending opposite operations follow the engine contract:
a start requested during shutdown runs after that stop completes.

Startup completes after the scheduler and event loop are ready. Stop rejects
new query admission, cancels timers and outstanding c-ares queries, drains the
resolver shard and event loop, and releases its scheduler before completing.
Configuration survives stop; another start creates a fresh channel and scheduler
without another init. `initialized()` reports retained configuration, whereas
`state()` reports engine state. `running()` has the canonical engine meaning,
including Starting; wait for start completion before depending on readiness.

Call `final()` only after stop completion, or directly after init without start
or a failed start whose rollback completed. It releases quiescent resources and
never initiates shutdown or waits for a control thread. These preconditions are
always-fatal assertions. A stop completion callback may call final. The main
thread can use `start()` and `stop()` for boolean, blocking completion;
never use them from resolver, I/O, or worker callbacks.

```cpp
ZiResolver::init(ZiResolverParams{}.timeoutMS(2000).tries(2));
bool started = ZiResolver::start();
if (started) {
  // Submit asynchronous queries, or use ZiIP's main-thread blocking adapters.
  ZiResolver::stop();
}
ZiResolver::final();
```

Queries retain lazy startup when stopped. Queries submitted during an engine
stop transition are rejected; explicit start requests use the pending-operation
mechanism. Numeric address resolution can complete synchronously without
starting the runtime. Applications using lazy startup must still complete stop
before finalization or program teardown.

`test/ZiResolverTest` covers lifecycle idempotence and reentrancy, restart with
retained DNS-server settings, pending startup during a blocked shutdown, query
cancellation, and callback-driven finalization. Build and run it through the
module's existing `make test` target after dependent libraries are refreshed.

## Shared-memory rings

`ZiRing` layers named, inter-process storage on `ZmRing`. It supports one or
multiple writers and broadcast readers, with fixed- or variable-size messages.
Linux uses shared-memory files and Windows uses named mappings. Processes must
agree on name, layout, size and record protocol; application pointers are not
portable shared-memory payloads.

Attach/create with the parameters in [ZiRing.hh](src/ZiRing.hh), publish complete
records, and retire reads according to the underlying ring protocol. Decide
which process owns unlink/removal and coordinate shutdown. Ztc is an application
of this facility for telemetry publication.

## Logging

`ZiLog` is the asynchronous logging runtime for Ze events. Initialize it before
producers, register sinks, start, and stop it after producers have drained:

```cpp
#include <zof/ZiLog.hh>

void logExample() {
  ZiLog::init("example");
  ZiLog::sink(ZiLog::fileSink(ZiSinkOptions{}.path("&2")));
  ZiLog::start();
  ZiLOG(Info, "example", "started");
  ZiLog::stop();
}
```

`&2` selects stderr. Other sinks include files, system logging, CSV and lambda
callbacks; multiple sinks can receive the same event. Use `ZiLog::level()` to
select filtering and `ZiLogEvent()` to forward a `ZeException`. Formatters that
run later must retain owned captures, including a snapshot of the OS error code.

## Resource tuning

`ZiHeapTune` loads/saves heap configuration and collects measurements;
`ZiHashTune` handles hash configuration. Give components stable IDs, collect a
representative workload, then apply reserves/bucket settings at startup. Heap
sizes are block counts per partition/size class, not byte limits; see the
[Zm guide](../zm/README.md#heap-tuning). [Heap-tuning integration tests](itest/README.md)
describe the command-line workflow and coverage.

## Process and module utilities

`ZiProgram` exposes program/process information, `ZiDaemon` supports daemon
setup, `ZiPIDFile` handles PID files, and `ZiModule` loads shared libraries.
These have platform-specific behavior; consult their headers before choosing
ownership and cleanup policy. `ZtcMx`, `ZtcLink`, `ZtcPool` and `ZtcHub` expose
I/O telemetry vocabulary consumed by the telemetry layer.

## Examples and tests

[example/](example/README.md) contains complete logging/network programs.
Run `make -C zi test` from a configured build tree; [test/README.md](test/README.md)
and [itest/README.md](itest/README.md) describe focused fixtures and residue.
See [testing.md](../docs/testing.md) for environment, logs and ports.
