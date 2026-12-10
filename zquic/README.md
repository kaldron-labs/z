# Zquic: QUIC transport

`Zquic` is the QUIC transport module. It owns QUIC connection state, packet
encoding/protection, stream scheduling, UDP path handling, loss recovery, flow
control, timers, qlog instrumentation, and transport-facing diagnostics.
It is a transport library, not an HTTP/3 stack; production HTTP/3 is owned by
`Zhttp` and uses `Zquic` underneath.

Zquic uses the raw TLS 1.3 handshake driver in `libZtls`. The Rx owner feeds
handshake bytes from CRYPTO streams and supplies the output buffer. Zquic
retains the returned buffer and epoch ranges for CRYPTO transmission and
recovery. The handshake reports traffic secrets to Rx. Zquic owns packet
protection, key phases, and packet-space retirement.
Its TLS key-exchange list offers X25519 when OpenSSL provides it, followed by
P-256. `libZtls` supports ticket resumption after a group-mismatch
HelloRetryRequest and rejects 0-RTT on that path.

## UDP providers

Zquic uses the UDP and typed packet allocator interfaces in `ZiMultiplex`.
Use the default kernel UDP provider, or on Linux initialize Zutcp on the
same multiplexer before initializing the QUIC hub. Zutcp carries QUIC's
protected UDP payloads over the selected Zpkt backend, with AF_PACKET,
AF_XDP, DPDK, Solarflare ef_vi, and Mellanox mlx5 available as packet paths.
QUIC connection, stream, and recovery logic stays in Zquic.
[Zutcp application integration](../zutcp/README.md#application-integration) ·
[Zpkt backend selection](../zpkt/README.md#modules-and-named-interfaces)

The native UDP queue fixture exercises protected packet submission,
backpressure, and backing release through Zutcp. Adapter-specific wire
coverage is documented with the packet and transport fixtures.
[Zquic integration tests](itest/README.md) · [Zutcp native fixtures](../zutcp/itest/README.md)

This file is a map for navigating the implementation.  Required review rules
for editing `zquic` live in `zquic/GUIDELINES.md`.

## Public Surface

The primary include is `Zquic.hh`, which pulls in the transport vocabulary,
packet/frame codecs, crypto, recovery, stream and connection runtime, socket adapter,
diagnostics, and qlog support.

Initialize the QUIC hub before starting its multiplexer. Hub initialization uses
`Zquic::pktRxAllocator(mx)` and `Zquic::pktTxAllocator(mx)`, which create and
register packet allocators through `ZiMultiplex::allocator` on that multiplexer.
Concrete client and server connections use a first-base `ZmHeap<ConcreteCxn>`
so allocation size and alignment match the derived runtime type.

- Clients derive from `Zquic::Client<App>`. An application creates
  `Zquic::CliLink<App, ConcreteCliCxn>` and calls `connect(host, port)`.
  The link installs a fresh connection for each attempt. On protocol Rx,
  `link->cxn()` borrows the active connection. The optional application hook
  `connectFailed(CliLink *, bool transient)` reports admission failure on
  protocol Rx before a connection is installed. Once installed, the
  connection reports its own setup failure through `connectFailed(bool)`.
- Servers derive from `Zquic::Server<App, ConcreteSrvCxn>` and call `start()`
  to open the shared UDP listeners. Return a `ZmRef<ConcreteSrvCxn>` from
  `accepted(const Zquic::InitialInfo &)`. An empty reference declines the Initial.
- Each connection owns its stream ID space and creates streams with
  `stream()`. Streams derive from `CliStream` or `SrvStream`. Borrow their
  connection through `stream->cxn()` on the protocol owner shard. A retained
  stream stops accepting sends after retirement. Peer-opened streams are
  reported to the original connection's `streamed(ZmRef<Stream>)` hook.
- Reconnect waits for the former connection to drain before starting a fresh
  runtime. Retry and validated path migration preserve connection identity.
  Token reuse is scoped to the configured peer.

`ClientParams` and `ServerParams` alias
`HubParams`, which configures the multiplexer, Rx/Tx threads, TLS paths,
ALPN, qlog, transport limits, idle timeout, maximum UDP payload, congestion control, ECN, and
address validation policy.  It also configures single-active-path migration:
`migrationMode()` defaults to `MigrationMode::Passive`, `activeMigration(true)`
advertises active migration support, `migrationCIDReserve()` reserves spare
connection IDs for migration, and `migrationCloseOnFailure()` selects whether
local-rebind failures close active migration attempts.

`HubParams::congestionControl()` defaults to enabled. Set it to `false` during
stopped-state initialization for a controlled-network policy that bypasses
NewReno. The setting is fixed while the hub runs. Flow credit, anti-amplification,
PMTU limits, retained packet accounting, ACK retirement, RTT, loss detection,
and PTO remain active. Disabled-mode cwnd and ssthresh diagnostics are zero;
bytes in flight still come from the packet-number spaces. Local packets use
Not-ECT with congestion control disabled, regardless of `ecn()`. Received
ECT/CE counters continue to produce ACK_ECN feedback in every configuration.

Named hash settings are applied after local defaults. Load them through
`ZmHashMgr` before constructing hubs and links. The route and server tables use
`Zquic.Endpoint.CxnRouter` and `Zquic.Server.Links`; stream registries use
`Zquic.Stream.ObjectHash`, `Zquic.Stream.TxHash`, and `Zquic.Stream.ClosedHash`.
Recovery indexes use `Zquic.Pkt.OutstandingFlow`, `Zquic.Pkt.OutstandingExact`,
and `Zquic.Pkt.AckdFrame`, including indexes created lazily after startup.
`Zquic.StreamScheduler` also honors named settings when given explicit local
defaults. These owner-local tables retain their existing lock policy.

Path migration is exposed through the connection API. `CliCxn::migrate()`,
`migrateLocal()`, and `migrateRemote()` request client active migration; the
transport rejects active requests when the peer sent
`disable_active_migration`. `CliCxn` and `SrvCxn` expose `pathInfo()` and
`migrationState()` snapshots, and applications may implement
`pathUpdate(const PathInfo &)`, `migrationStarted(const MigrationResult &)`,
`migrationPromoted(const MigrationResult &)`, and
`migrationFailed(const MigrationResult &)`.  This is QUIC v1 path migration,
not multipath: normal STREAM/control traffic uses one active path while at most
one candidate path is being validated.

Clients process the server's `preferred_address` after HANDSHAKE_DONE. A
same-family address is probed with the advertised connection ID on a staged UDP
socket, even when the server disables active migration. The original socket
continues carrying ordinary traffic until a matching PATH_RESPONSE validates
the candidate. Failed probes retain the original path. `MigrationMode::Disabled`
disables this automatic migration.

`zquic/example` contains small noinst transport examples:
`ZquicServer` listens on one UDP socket and accepts routed `SrvCxn`s, while
`ZquicClient` opens a `CliLink`, sends one stream payload, and prints the
server's stream response.

Servers configure preferred endpoints by overriding
`Zquic::ServerAddrs serverAddrs() const`. Its fields are `original4`,
`preferred4`, `original6`, and `preferred6`, each a `ZiSockAddr`. For example:

```c++
Zquic::ServerAddrs serverAddrs() const {
  return {
    .original4 = {ZiIP{"192.0.2.1"}, 443},
    .preferred4 = {ZiIP{"192.0.2.1"}, 8443}
  };
}
```

Four empty values retain `localIP()`/`localPort()` behavior, including wildcard
and ephemeral binding, with one embedded endpoint. Explicit configuration ignores
those callbacks and requires concrete unicast addresses, nonzero ports, an
original for every preferred family, and at least one distinct alternative.
IPv4-mapped IPv6, scoped/link-local IPv6, wildcard and multicast bindings are
rejected before any socket opens. Identical original/preferred bindings normalize
away. The callback is sampled once per start; configuration changes require
stop/drain and restart.

A server shares at most four listeners across all its connections. Readiness
requires every configured bind; failed startup drains partial bindings. The
primary original address remains the diagnostic `local()`. Each connection's
original address comes from its received packet. Only original bindings admit
unknown Initials; registered CIDs route on all bindings. The preferred CID and
reset token are generated per connection, registered at sequence 1 before TLS
advertisement, and counted in the existing CID table even when ordinary active
migration and its spare reserve are disabled.

Server path identity includes both local and remote addresses. A preferred
candidate needs both matching challenge proof and fresh non-probing input before
ordinary output moves; either arrival order works. Candidate probes use their
receiving socket and leave ACKs and ordinary output on the active path. Migration
preserves TLS, streams, packet numbers and retained recovery, while preferred
promotion starts a fresh congestion controller, RTT estimator and minimum PMTU.
Old-epoch ACK/loss retires protocol obligations without changing the new path's
controller. The promoted path starts with NotECT. Once retained ECT records retire
and a cumulative peer baseline is available, existing ECN testing restarts from
that baseline; ambiguous late old-path feedback fences testing again and cannot
reduce the new congestion window.

Listeners remain server-owned through all connection migrations. Shutdown drains
connection owners and every physical listener, including pending asynchronous UDP
setup, before finalization releases additional adapters. One connection's failed
validation or disconnect does not close a shared listener.

Each physical queue admits 4096 datagrams: four admit at most 16,384 in aggregate.
Each physical reservation table occupies 96 KiB (4096 entries of 24 bytes), so four
reserve 384 KiB, 288 KiB more than the default. Allocator registrations and provider
backing are shared; finite backing can exhaust before queue capacity. Selection
uses the bounded binding table and the original packet backing.

Current Linux/Clang release measurements are 1216 bytes per server adapter,
1856 per physical connection, 24 for its queue object, and 768 for its gate
object. The physical connection includes its queue/gate; these figures are not
additive. Three extra adapters/connections add 9216 bytes of object storage,
besides the additional 288 KiB of reservation tables. Provider registrations and
backing are shared, with zero extra provider registrations per binding. The
builtin backing grows; its default pool request of 1024 is not a hard cap. The
finite-provider fixtures exercise eight shared 1536-byte slots (12 KiB) and four
usable slots (6 KiB; its fixture object reserves eight slots).

Tx CID-control validity uses an Rx-published snapshot of eight inline entries,
520 bytes per link, without a second CID issuer or allocation. Current Tx-owner
`LinkTxStorage` is 18112 bytes; server-specific Tx path/target storage is 192
bytes. Ordinary active-path input publishes byte credit without
posting a scheduler record or retaining an extra packet reference. Path-control
handoffs retain the original decrypted packet and read only its control frames
again on Tx; they add no payload copy or receive wrapper.

## Source Map

- `ZquicTypes.hh`: protocol constants and enum vocabulary.
- `ZquicPacket.hh` / `ZquicPacket.cc`: QUIC packet header parsing, packet
  number handling, Retry, stateless reset, and Version Negotiation encoding.
- `ZquicFrame.hh` / `ZquicFrame.cc`: frame parsing/formatting and transport
  parameter encoding.
- `ZquicCrypto.hh` / `ZquicCrypto.cc`: Ztls raw handshake integration,
  Initial/Handshake/0-RTT/1-RTT key state, packet protection, and early data.
- `ZquicRecovery.hh`: ACK ranges, sent-packet tracking,
  PTO/loss recovery, retransmit queues, RTT, congestion, and ECN validation.
- `ZquicStream.hh`: stream objects, Rx reassembly, Tx
  retention, stream-state transitions, RESET/STOP, and stream GC.
- `ZquicCxn.hh`: shared client/server connection runtime: stream tables,
  flow control, ACK generation, frame dispatch, control queues, path state,
  PMTUD, CID management, key updates, close/drain handling, and diagnostics.
- `ZquicCliCxn.hh`: per-attempt socket lifecycle, bootstrap, Retry handling,
  TLS client setup, 0-RTT send path, and client packet I/O.
- `ZquicCliLink.hh`: client connection ownership, reconnect, and peer-scoped
  NEW_TOKEN retention.
- `ZquicSrvCxn.hh`: server connection bootstrap, TLS server setup, frame-send
  gating, server packet I/O, and server close behavior.
- `Zquic_.hh` and `ZquicSock.hh`: private UDP endpoint adapter, routing tables,
  socket mode planning, Tx queueing, and datagram ownership.
- `ZquicPath.hh`: path validation, anti-amplification,
  ECN path state, and PMTUD/DPLPMTUD state.
- `ZquicSched.hh`: stream scheduling and pacing helpers.
- `ZquicBuf.hh` and `ZquicPQueue.hh`: packet/stream/CRYPTO buffer allocation
  aliases and priority queues.  Buffer rules are in `zquic/GUIDELINES.md`.
- `ZquicDiag.hh` / `ZquicDiag.cc`: diagnostic counters and stable formatter
  helpers.
- `ZquicLog.hh` / `ZquicLog.cc`: qlog JSON-SEQ writer, event model, ring,
  file aging, and diagnostics. The writer uses `ZmEngine` for asynchronous
  start/stop and restart-after-drain; synchronous start/stop are for main-thread
  callers. Trace initialization precedes start, and finalization follows drain.
  qlog instrumentation rules are in
  `zquic/GUIDELINES.md`.

## Feature Landmarks

- PTO recovery selects the oldest eligible retained packets, so newly emitted
  retransmissions cannot continually displace older control or STREAM work.
  It services the selected packet-number space and can probe another space
  with data in flight within the two-datagram budget. Application Data does
  not independently arm PTO before handshake confirmation. Candidate path
  validation keeps priority over ordinary recovery.
- Handshake keys retire at server TLS completion and client receipt of
  `HANDSHAKE_DONE`, on their respective Rx and Tx owners. Retirement updates
  both loss and PTO timers; stale crypto or ACK posts cannot restore the
  retired space. The regression suites cover confirmation held in flight,
  protected transfer after retirement, and recovery with newer packets added
  during consecutive PTOs.
- QUIC version support is currently v1 only. `VersionNeg` and server
  long-header routing live in `Zquic.hh`; packet codec support is in
  `ZquicPacket.*`.
- Address validation spans `AddressToken`, `ClientBootstrap`,
  `ServerBootstrap`, client `NEW_TOKEN` retention, and server Retry/NEW_TOKEN
  logic.
- 0-RTT is application-owned through `Hub` early-data hooks, with crypto
  state in `ZquicCrypto.*` and packet/stream enforcement in `ZquicCxn.hh` and
  `ZquicCliLink.hh`.
- PMTUD/DPLPMTUD is split between `ZquicPath.*` state and runtime send/probe
  paths in `ZquicCxn.hh`.
- ECN handling crosses socket marking, ACK_ECN parsing, recovery validation,
  path fallback, diagnostics, and qlog events.
- QUIC path migration covers passive peer tuple changes, NAT rebinding, client
  active migration, local UDP endpoint rebinding, CID selection, diagnostics,
  and qlog migration event sourcing.  HTTP/3 policy uses this API from
  `Zhttp`; HTTP/3 itself is not part of `Zquic`.
- HTTP/3, QPACK, WebTransport, DATAGRAM, multipath, and QUIC v2 are not
  exposed by this module.

## Tests

Tests are standalone binaries under `zquic/test`.  Useful entry points:

- `ZquicQueueTest` exercises stream retirement, bounded routing, packet scheduling,
  crypto buffering, and endpoint capacity.
- `ZquicCodecTest`: packet/frame/transport-parameter codec coverage.
- `ZquicPacketProtectionTest`: RFC 9001 packet protection vectors and traffic
  secret protection.
- `ZquicHandshakeTest` and `ZquicRuntimeTest`: TLS handshake and loopback
  runtime behavior.
- `ZquicRttLossTest`: falling/rising/constant RTT thresholds, initial fallback,
  granularity floor, and packet-loss deadline edges at full time precision.
- `ZquicAckPublishTest`: concurrent Rx/Tx ACK metadata and completion,
  range updates posted to the Tx owner, sender parking, ring pressure,
  ordered bounded peer-ACK retirement, reset with deferred ACKs, and recovery
  callbacks already handed off when an ACK arrives. Serialized ACK_ECN feedback
  and protected output marking cover all four congestion-control/ECN policies.
- `ZquicTimerTest`: actual scheduler handoffs, reservation reuse, full ACK
  suppression followed by a new flight, packet-space retirement, idle activity
  publication, and explicit zero deadlines.
- `ZquicStreamTest`: stream delivery, retransmission, control queues, PMTUD,
  ECN, 0-RTT, qlog, and key-update state. Reset cases cover unsent and
  flow-stalled output: final size, control retransmission and ACK matching use
  the transmitted extent, and reset releases queued data and recovery ranges.
- `ZquicRecoveryTest`, `ZquicFlowTest`, `ZquicCIDTest`, `ZquicSockTest`,
  `ZquicLogTest` and `ZquicPQueueTest`: focused subsystem
  coverage. The logger regression holds its old writer during shutdown and
  requires a concurrent restart to wait for ring drain before reopening it.
  Earlier validation results do not establish results for the transferred
  recovery repairs; current validation status is recorded in `zquic_status.md`
  at the repository root.
- Migration behavior is covered across `ZquicAPITest`, `ZquicSockTest`,
  `ZquicLogTest`, and runtime loopback tests: public migration params and
  callbacks, endpoint rebinding, CID policy, passive/active validation,
  diagnostics, and qlog JSON-SEQ event streams.

For the preferred-server-address repair on 2026-11-22, the current Clang
release configuration passed the full zquic suite (25 programs, 279 test
groups) and physical queue integration (7 groups). The stream teardown
regression passed 100 CPU-pressure repetitions. Valgrind of the stream and
runtime suites reported zero unsuppressed errors and no definite, indirect or
possible leaks with the reviewed opt-in OpenSSL suppression from
`.valgrind/openssl.valgrind.supp`; the default accelerated libcrypto path
otherwise reports the documented conditional false positives. The matching
QIR image passed `connectionmigration` against ngtcp2 in both roles, including
the server preferred-address path. Other peer results and the full matrix are
reported in `../zhttp/interop/README.md` and the saved QIR reports. The full
176-cell run recorded 95 succeeded, 74 unsupported and 7 failed cells; three
of those failures were other reference clients that did not probe the advertised
preferred port. Valgrind also passed the API suite with the same reviewed
suppression and zero unsuppressed errors or definite, indirect or possible leaks.

Run the module tests with:

```sh
make -C zquic/test -j8
make -C zquic/test test
```

Log subsystem names used by the implementation:

- `Zquic`
- `Zquic.Endpoint`
- `Zquic.Crypto`
- `Zquic.Recovery`
- `Zquic.Stream`
- `Zquic.PMTUD`

`Zquic.Endpoint` is the internal UDP-adapter diagnostic category; the public
runtime API is `Client` / `Server` with `CliCxn` / `SrvCxn`.

## Completed UDP output

Transmit packets are intrinsic `Zquic_::TxPkt` nodes selected through the mx
TxUDP allocator factory, with destination and ECN stored alongside their queue
links. Each physical endpoint uses `ZiTx`; no separately allocated packet wrapper
or private completion pump is used. Retained stream and CRYPTO plaintext stays
under QUIC ACK/loss recovery ownership.

Packet-provider exhaustion closes the affected link through the local
resource-failure path. Allocation uses the selected provider's original
headroom, tailroom and MPS; it does not wait for returned buffers.

The endpoint capacity is 4096 datagrams including the active head. Full admission
returns false to direct callers and records backpressure/drop; posted calls can
return true before a later local drop. Priority packets are inserted immediately
after the active head, with the newest priority ahead of previous pending work.
Every head installs its own destination and ECN. Socket completion updates local
output diagnostics only. Queued packets and late completions belong to their
original physical connection through rebind and retirement. Posted sends carry
raw physical identity and generation; they do not pin an owner per packet.

Protocol ACK handling services pending retained retransmissions before ordinary
output consumes reopened congestion credit. This preserves recovery progress under
bulk transfer and rebinding while using the existing bounded batch and records.

ZiTx services queued successors within the common I/O turn. Runtime output is
controlled by admission limits, congestion credit and bounded batching.
`Pacer` remains a scheduling helper without runtime integration; these controls
do not provide time-based pacing. See `itest/README.md` for sustained-output and servicing checks,
and `../review_context/zquic-zitx-contracts.md` for frozen dependency contracts,
including the positive-short UDP backend limitation.
