# Give each QUIC connection its own Cxn

## Scope

Introduce `Zquic::Cxn` for one QUIC connection, with `CliCxn` and `SrvCxn` as its native client and server specializations. Keep `CliLink` as the thin, application-owned client object through which a caller connects again. Rename today's `Zquic::Cxn` routing record to `CIDRoute`. Migrate native QUIC applications and HTTP/3 to the resulting API.

A reconnect creates a fresh connection. Path migration, CID rotation and a handshake Retry operate on the current connection. The parallel TCP and TLS refactors use the same distinction between application and transport lifetimes. This QUIC phase can ship independently of those phases and of the SBE work.

## Current behavior

- `Link` owns the QUIC packet spaces, TLS handshake, recovery, timers, paths and streams. `CliLink` also owns the configured peer and cached `NEW_TOKEN`. Its connect path closes the previous runtime, resets fields in place and opens UDP again. The runtime test connects twice on the same client object and checks that the second attempt uses the token. [Connection runtime](../../../zquic/src/ZquicCxn.hh) · [Client connect and Retry](../../../zquic/src/ZquicCliLink.hh) · [Reconnect fixture](../../../zquic/test/ZquicRuntimeTest.cc)
- The server already creates a native object per accepted Initial. Its intrusive table owns accepted objects. Multiple local CIDs can route to one object across the hub's shared UDP listeners. The public name `Cxn` currently denotes one of those CID records. `EndpointCxn` is the actual UDP I/O object and owns its physical send queue. [Server accept, routing and stop](../../../zquic/src/Zquic.hh) · [CID router and UDP endpoint](../../../zquic/src/Zquic_.hh)
- H3 already has distinct application links and native QUIC objects. The native object hosts H3 control streams, QPACK and request-stream tracking. Its client pool can keep a draining generation alive while selecting another for new work. [H3 client](../../../zhttp/src/ZhttpClientImpl.hh) · [H3 server](../../../zhttp/src/ZhttpServerImpl.hh)

## Ownership and public API

| Object | Lifetime and responsibility |
| --- | --- |
| `CliLink` | Owns the current concrete `CliCxn` via `ZmRef`, the destination and reusable peer-scoped `NEW_TOKEN`. Exposes connect, disconnect and owner-shard access to the current connection. Keeps the identity needed to distinguish pending connect requests and route logical completion. |
| `Cxn`, `CliCxn`, `SrvCxn` | Own one attempt from bootstrap through terminal drain. Hold packet numbers, TLS/packet protection, ACK and loss state, flow control, stream registries, timers, path state, per-connection diagnostics and qlog identity. Client Cxn borrows its owning link through a raw pointer. Server hub owns each accepted Cxn through its existing intrusive table. |
| `Stream` | Belongs to the Cxn that allocated its ID. Stream scheduling, credit, retransmission and cancellation use that Cxn. A retained stream can retire after disconnect without reaching a successor. |
| `CIDRoute` | One server CID, sequence, reset token, route state and a borrowed pointer to its active Cxn. A Cxn may have several entries. Tombstoning clears the pointer. The router owns entries and the active table owns connections. |
| UDP endpoint and `EndpointCxn` | Keep socket generation, allocation target, queued datagrams and short-lived I/O work here. A client Cxn drives its active and probing UDP paths. A server Cxn uses the appropriate shared hub endpoint for the selected path. |

**Client construction.** Keep the application call `link->connect(host, port)`. Define the concrete client connection type on the link and supply an application construction hook where the concrete type needs extra arguments. Allocate one concrete, heap-identified Cxn per attempt. Install its owning reference on protocol Rx before starting the attempt. Expose `link->cxn()` as a borrowed owner-shard accessor and move stream creation, negotiated state, path operations and diagnostics to the Cxn. Migrate today's boolean `CliLink::cxn()` callers to the explicit UDP-ready or QUIC-established query that they mean. Callbacks that report establishment, streams, path changes, close or failure identify the originating attempt. A link-level caller can still identify a failure that occurred before a connection was installed.

**Server construction.** Change the existing `accepted(const InitialInfo &)` hook to return `ZmRef<ConcreteSrvCxn>`. An empty result declines admission. Publish the new Cxn in the active table before publishing its CID routes. If Initial setup fails partway, roll back every route it installed and drain the connection. Preserve the existing shared listeners and their ownership during accept, migration and close. A native server application that needs a longer-lived session can own it above this API.

**Callbacks and caches.** Keep the client ticket and remembered transport/application parameter hooks under existing application policy. Give cache lookups the persistent peer/link identity and keep handshake results, early-data decisions and mutable key state on their originating Cxn. Capture stable inputs for the duration of the attempt. A new peer must not inherit the previous peer's `NEW_TOKEN` or resumption material. Separate Retry tokens for the current attempt from tokens retained for a future attempt. Preserve the current callback shard and completion ordering as each caller migrates. [Early-data hooks](../../../zquic/src/Zquic.hh) · [Client handshake inputs](../../../zquic/src/ZquicCliLink.hh)

## Transitions and retirement

| Event | Required behavior |
| --- | --- |
| First connect or reconnect | Finish the existing close/drain sequence for the prior attempt. Construct a fresh Cxn with fresh bootstrap, packet spaces, timers, keys and streams. Snapshot destination and eligible cached inputs on Rx. If a later connect or stop supersedes a pending start, its delayed continuation cannot install a Cxn. |
| Valid Retry during handshake | Keep the Cxn and application attempt. Restart Initial processing on the existing Retry path. Preserve the original DCID, Retry token and packet-number behavior used by `restartAfterRetry_0()`. No second application connect or establishment notification. |
| Local rebind, peer migration, preferred address or CID rotation | Keep Cxn identity, TLS, streams, packet numbers and recovery. Preserve endpoint-generation and path-epoch checks, validation on the candidate path and the existing per-path RTT, congestion, ECN and PMTU transition rules. Failed validation keeps the active path usable. |
| Physical close, setup failure or hub stop | Stop new work on the affected Cxn. Complete its stream and lifecycle callbacks once. A late close, ACK, timeout, ticket callback or UDP completion can only affect the original attempt. Shared server listeners remain available to other connections until hub shutdown. |

Protocol Rx owns the current binding, CID map and corresponding ingress. Protocol Tx owns send, scheduling and recovery state. Multiplexer Rx/Tx own socket callbacks and the physical send queue. Preserve the existing owner-to-owner handoffs. A link's current pointer is never a way for delayed work to rediscover its target. Work scheduled for one Cxn carries that identity with an appropriate lifetime guarantee. Keep the existing raw physical target plus generation on the packet fast path. Connection identity alone cannot detect an obsolete UDP path or a pre-Retry callback on the same Cxn. [I/O lifetime and teardown](../../../docs/io.md) · [QUIC buffer and migration rules](../../../zquic/GUIDELINES.md)

During teardown, disarm timers and ingress, detach routes and drain protocol Rx, protocol Tx and socket callbacks on their owners. Keep the connection alive through those drains. Withdraw the link's active binding only if it still identifies that attempt. Clear raw back-pointers before the owner can disappear. In particular, audit stream accessors, outstanding writers and posted stream callbacks that currently dereference `stream->link()`. A stream or application handle retained beyond closure must return terminal status through its existing contract and release its buffers safely. Exercise this with the old handle retained while a second Cxn opens the same numeric stream ID. [Stream implementation](../../../zquic/src/ZquicStream.hh)

## Implementation slices

### 1. Free the Cxn name and preserve routing

Rename the existing record and public export to `CIDRoute`. Update `CxnRouter::Route`, its hash key accessor, raw owner member, route iteration, fixtures and installed-header uses. Preserve short-header lookup, reset-token lookup, bounded tombstones, named hash configuration and Initial admission behavior. Keep the UDP adapter named `EndpointCxn`. This slice can ship with the current runtime still named `Link`.

**Handoff.** Build the affected native targets and run CID/router coverage, including two live connections, multiple CIDs for one connection, retirement, tombstone eviction and collision handling. Verify that retiring one route leaves its siblings active. [CID tests](../../../zquic/test/ZquicCIDTest.cc)

### 2. Establish the connection runtime and server lifetime

Move the common runtime from `ZquicLink.hh/.cc` to `ZquicCxn.hh/.cc` and the role-specific server runtime to `ZquicSrvCxn.hh`. Update the umbrella header and installed [CMake header list](../../../zquic/src/CMakeLists.txt). Parameterize streams by their concrete Cxn and replace the old stream owner accessor. Switch server acceptance, active table, CID routing, close and stop to `SrvCxn`. Update the existing client base, HTTP/3 transport traits and server, QIR stream-owner calls, server example and native fixtures in this slice wherever they use a renamed declaration. Keep existing tuning keys and qlog wire fields meaningful to their consumers.

**Handoff.** Exercise two simultaneous connections sharing a listener, with several CIDs on one connection. Close one while the other continues exchanging stream data. Exercise failed partial admission, stop during a pending CID/path commit, and restart on the configured listener set. Delayed work from the previous server runtime must leave the new routes intact. Run the server loop, stream, runtime and owner-layout fixtures.

### 3. Split client reconnect from connection migration

Extract the client protocol and endpoint driver to `ZquicCliCxn.hh`. Reduce `ZquicCliLink.hh` to the client ownership, cache and connect operations above. Replace reconnect-time field recycling with construction. Retain the reset needed inside the Retry handshake. Move address and socket-attempt data, candidate path publication and endpoint-down completion onto the originating Cxn. Move client example operations, H3 client call sites and native test callbacks to their new owners with the client API change. Compare diagnostics at the appropriate lifetime, including counters previously accumulated across reconnect. Preserve concrete heap alignment and the separate Rx/Tx cache-line groups. [Client runtime](../../../zquic/src/ZquicCliLink.hh) · [Layout fixture](../../../zquic/test/ZquicLayoutTest.cc)

**Handoff.** Extend the existing reconnect and migration fixtures with identity assertions. Retain A through reconnect so allocator reuse cannot hide an error. Verify a fresh B, fresh stream state, same-peer `NEW_TOKEN` reuse and peer change isolation. Exercise overlapping connect/stop, failed setup followed by reconnect, and delayed A work after B starts. On Retry and on successful or failed preferred-address migration, verify the same Cxn and correct notification counts. During established migration keep a stream open, verify its ID and byte delivery across promotion, and exercise delayed ACK/loss on the old path. Run pressure, recovery, timer and native UDP queue fixtures at this milestone. [Runtime tests](../../../zquic/test/ZquicRuntimeTest.cc) · [Native UDP integration](../../../zquic/itest/README.md)

### 4. Migrate H3 and the remaining consumers

Complete the H3 behavior migration on the `CliCxn` and `SrvCxn` specializations introduced with the native API changes. Keep H3 control streams, QPACK state, active requests and GOAWAY bounds on the concrete Cxn. The client pool owns destination selection and new work. Keep live requests attached to their original Cxn while a draining pool generation coexists with its successor. Preserve existing replay/admission policy for pending requests and 0-RTT. A late completion from A cannot remove B's pool entry, use B's compression state or finish a request on B. Update native HTTP traits, examples, the QUIC/H3 integration and QIR tooling. Audit all template instantiations and exported headers, both module READMEs and QUIC ownership guidance. Remove obsolete runtime names and forwarding aliases as callers migrate. [H3 client](../../../zhttp/src/ZhttpClientImpl.hh) · [H3 server](../../../zhttp/src/ZhttpServerImpl.hh) · [QIR endpoint](../../../zhttp/interop/README.md)

**Handoff.** Exercise multiplexed H3 requests on one Cxn, a live request through migration, GOAWAY with outstanding work, reconnect and hub stop while an older generation drains. Verify fresh control streams and QPACK state on the successor. Exercise a two-connection resumption and 0-RTT transfer, preferred-address migration and HTTP/3 transfer against a configured independent peer. Record peer, role and case, including unavailable cases. [H3 integration fixture](../../../zhttp/itest/zhttp3interoptest.cc)

## Verification and completion

Use the current build configuration and batch incremental builds at the slice handoffs. At each handoff inspect changed declarations, raw back-pointers, shard dispatch, allocation and shutdown against the [repository](../../../docs/guidelines.md) and [QUIC](../../../zquic/GUIDELINES.md) rules. Fix findings before advancing. At the final handoff rebuild the affected downstream closure and installed-header probe. Run `make -C zquic test`, `make -C zquic itest`, `make -C zhttp test` and `make -C zhttp itest`, plus configured QIR cases. Run a focused lifetime check across reconnect, retained streams, candidate-socket shutdown and server stop. Record test results, per-connection identity observations and any outstanding verification in this phase. [Repository test entry points](../../../docs/testing.md)
