# Zquic repair 4: server preferred-address migration

## Objective and scope

Complete server-side preferred-address support in `zquic`, then enable the QIR
server `connectionmigration` mode in `zhttp`. A client must transfer data on the
same QUIC connection after moving from the original server endpoint to the
advertised endpoint, with correct CID routing, path validation, source-address
selection, recovery, and teardown.

This is an implementation plan, based on the working tree inspected on
2026-11-22. Writing this document does not resume the stopped implementation,
builds, or QIR run. Preserve the existing Rx/Tx repairs and unrelated changes.
Do not count this plan as implemented or validated.

The scope is `zquic` server configuration, physical endpoints, connection/path
state, CID management, and the affected `zhttp` QIR endpoint and tests. Closing
other unsupported QIR modes, implementing QUIC v2 or multipath, changing peer
implementations, and broad framework refactoring are separate work.

## Current state and demonstrated gaps

| Area | Existing implementation | Gap to close |
| --- | --- | --- |
| Wire representation | `ZquicTransport.hh/.cc`: `PreferredAddress`, its codec, and `TransportParams::preferredAddress` | The server runtime does not populate the parameter |
| Client behavior | `ZquicCliLink.hh`: `preferredAddress()`, candidate endpoint staging, validation, and promotion | Preserve it; exercise against our completed server implementation |
| Server configuration | `Zquic.hh`: `ServerParams` aliases `HubParams`; `Server` exposes `localIP()`/`localPort()` | No server configuration for original/preferred bindings by address family |
| Handshake setup | `ZquicSrvLink.hh::initRuntimeCrypto()`, `ServerBootstrap::transportParams()`, `Link::configLocalParams()` | No per-connection preferred CID/token allocation or advertisement |
| CID routing | Existing local CID table, `CxnRouter`, `installLocalCIDRoutes_()`, and retirement | The advertised CID must join this same machinery before use |
| Physical I/O | `Server` owns one `Endpoint_`; each physical connection has a queue, allocator handles, identity, and generation | Several shared local server bindings must coexist |
| Rx metadata | `RxPkt` already holds `local`; `EndpointCxn::recv_1()` fills it from the bound endpoint | It identifies the bound address, not a wildcard socket's actual packet destination |
| Server path observation | `SrvLink::consumeFrames_()` uses `app()->local()`; shared observation returns early when the remote address is unchanged | A new local server endpoint can be missed when the client tuple is unchanged |
| QIR adapter | `caseSupported()` rejects `ConnectionMigration`; `caseHQ()` also excludes it | Enable a real preferred-address server configuration and HQ transfer path |

The completed final-image QIR result against an ngtcp2 server already shows
Zquic's client passing `connectionmigration`. That does not validate Zquic's
server role. QIR supplies `connectionmigration` to the server and `transfer` to
the client for this case.

## Protocol contract

Follow [RFC 9000 section 9.6](https://www.rfc-editor.org/rfc/rfc9000.html#section-9.6),
[section 5.1.1](https://www.rfc-editor.org/rfc/rfc9000.html#section-5.1.1), and
[section 18.2](https://www.rfc-editor.org/rfc/rfc9000.html#section-18.2):

- Advertise preferred IPv4/IPv6 endpoints, a CID, and its reset token during
  the handshake. The preferred CID has sequence number 1.
- Client migration starts after handshake confirmation. It uses an unused CID
  and validates the preferred address before switching ordinary traffic.
- The server responds to client probes and performs its own path validation
  from the preferred address. Promote ordinary output only after validation
  and receipt of qualifying non-probing traffic on that path.
- Failed validation leaves the original path usable. A valid PATH_RESPONSE can
  arrive on another network path; retain the existing matching-token rule.
- Preferred-address migration remains possible when ordinary active client
  migration is disabled. Clients must not advertise this parameter.

Keep the existing single-active-path/one-candidate policy. Advertising two
address families does not create two independent active paths.

## Design decisions

### Shared, concretely bound server endpoints

Use the existing `Endpoint_` and `EndpointCxn` machinery for every physical
binding. All bindings belong to one server, share its link table and CID router,
and dispatch into the same connection. Do not create another `Server`, TLS
session, stream table, or recovery instance for the preferred endpoint.

When preferred-address support is configured, represent original and preferred
bindings with concrete `ZiSockAddr` values for each enabled family. Bound the
storage to at most four distinct bindings: original/preferred IPv4 and
original/preferred IPv6. Reuse an identical physical binding where appropriate;
omit unavailable families. Keep the current single-endpoint path when the
feature is absent, without allocating additional endpoints.

Use concrete bindings to make `RxPkt::local` authoritative and to select the
source of replies through the chosen socket. Do not infer the local destination
from the peer address, or assume a wildcard bind supplies packet destination
metadata. This avoids requiring new Zi ancillary-data or platform/plugin APIs.

Expose typed server address configuration through the existing server app
configuration pattern alongside `localIP()`/`localPort()`. Freeze the binding
values at server startup. Keep per-connection CID/token values out of this
server-wide configuration. Do not refactor the shared parameter-builder
hierarchy merely to add this feature.

### One connection, complete path identity

Track paths by both local and remote socket addresses, together with the
physical endpoint identity/generation needed for admission. A client keeping
the same source IP and port while selecting another server address is a real
path change.

Use the existing migration state, challenge matching, timeout, and promotion
mechanisms. Extend them to retain the candidate's local endpoint and the
server-side non-probing-traffic condition. Do not create a second preferred-path
state machine or a separate retry/timer queue.

Existing shared callers must retain their client behavior. In particular,
receiving a matching response on a different path must not invalidate an
otherwise valid probe, and ordinary client migration must still obey its
configured policy.

### Bounded storage and unchanged packet ownership

Keep endpoint selection bounded by the fixed binding count. Retain one CID
lookup and the original Rx buffer through dispatch. Do not add packet wrappers,
payload copies, per-packet endpoint/link references, or a dynamically growing
endpoint registry.

Endpoint slots are server-owned and stable until their Rx/Tx drains complete.
Posted operations carry the existing physical identity/generation fences.
Datagrams already admitted to one endpoint remain on that endpoint when a
connection promotes another path. Newly constructed output uses the newly
selected path. Retained plaintext and recovery stay connection-owned.

Allocate additional endpoint state only for configured bindings. Account for
the capacity increase explicitly: four physical queues can admit at most
16,384 packets in aggregate at the existing 4096-per-queue bound. Record the
additional reservation-table and allocator/provider storage costs. Do not hide
that multiplication behind an unchanged single-endpoint diagnostic or add an
unrelated aggregate scheduling policy to this repair.

## Implementation sequence

### Edit boundary and activation checkpoint

All paths below are repository-relative and have action **Modify**. No source,
test program, header, or build manifest is to be created or deleted. Extend the
already registered test programs, so their `Makefile.am` files need no changes.
If implementation demonstrates a necessary change outside this list, report
the owning file and missing contract before expanding the boundary.

| Files | Changes |
| --- | --- |
| `zquic/src/Zquic.hh` | Server address API, initial metadata, binding ownership, startup/drain, connectionless replies, endpoint selection |
| `zquic/src/Zquic_.hh` | Server endpoint adapter, stable slot identity, per-endpoint allocation/admission and callbacks |
| `zquic/src/Zquic.cc` | Server bootstrap parameter construction where required by per-connection advertisement |
| `zquic/src/ZquicLink.hh` | CID reservation, full-path observation, promotion latches, probe composition, owner handoffs, recovery transition |
| `zquic/src/ZquicSrvLink.hh` | Actual original binding, advertised CID/parameters, server probe/output and promotion integration |
| `zquic/src/ZquicCliLink.hh` | Adapt shared observation/recovery signatures while preserving client migration and socket lifecycle |
| `zquic/src/ZquicPath.hh` | Full-path comparison and candidate PMTU/ECN initialization |
| `zquic/src/ZquicRecovery.hh` | Packet path generation and generation-filtered recovery summaries |
| `zquic/test/ZquicAPITest.cc`, `zquic/test/ZquicCodecTest.cc`, `zquic/test/ZquicHandshakeTest.cc`, `zquic/test/ZquicCIDTest.cc` | Configuration, codec and CID/bootstrap assertions |
| `zquic/test/ZquicSockTest.cc`, `zquic/test/ZquicRuntimeTest.cc`, `zquic/test/ZquicLoopTest.cc` | Candidate transitions, source selection, real transfers and lifecycle |
| `zquic/test/ZquicQueueTest.cc`, `zquic/test/ZquicFiniteProvider.hh`, `zquic/itest/zquictxqueuetest.cc` | Endpoint-specific pressure, finite provider fixtures and physical completion |
| `zquic/test/ZquicRecoveryTest.cc`, `zquic/test/ZquicCongestionTest.cc`, `zquic/test/ZquicRttLossTest.cc`, `zquic/test/ZquicPMTUDTest.cc`, `zquic/test/ZquicAckPublishTest.cc` | Late old-path recovery, promotion accounting, PMTU and ACK handoff |
| `zquic/test/ZquicTestPorts.hh` | Named original/preferred fixture ports |
| `zhttp/interop/zhttpqir.hh`, `zhttp/interop/zhttpqirimpl.cc`, `zhttp/interop/qir_endpoint.sh` | Typed QIR configuration, discovery and HQ dispatch |
| `zhttp/interop/Dockerfile.interop` | Document/expose preferred UDP port 8443 alongside 443; existing iproute2 dependency suffices |
| `zhttp/itest/zhttpqirtest.cc`, `zhttp/itest/zhttpqirsmoketest.cc`, `zhttp/itest/qir-script-test.sh` | Parsing, entrypoint discovery fixtures and transfer setup |
| `zquic/README.md`, `zquic/GUIDELINES.md`, `zhttp/interop/README.md` | Public configuration, shared-listener lifecycle and verification evidence |

`ZquicTransport.hh/.cc` already encode `PreferredAddress`; reuse that codec
without a wire-format change. `zhttp/interop/qir-run.py` and its existing
checker assertions remain unchanged. Zi, Zutcp, backend internals and unrelated
working-tree edits are outside the write boundary.

PA01–PA05 are work packages within **one library activation phase**, not
independently releasable feature increments. Do not publish a preferred-address
parameter from an intermediate PA02 implementation. Until the integrated phase
passes its gate, only the existing default mode may start; supplying a nonempty
`serverAddrs()` must fail startup with a typed configuration error. Remove that
temporary refusal in the same integrated change that enables advertisement.
Do not add a permanent feature flag for partially implemented behavior.

The library gate requires PA01–PA05 together: all bindings ready, preferred CID
routed, original and connectionless source selection working, candidate proof
and input conditions enforced, endpoint-specific admission and drain complete.
Build `zquic/src` before its tests; run the focused fixtures named in PA01–PA05
and the full existing zquic suite before enabling PA06. PA06 is the second,
adapter activation phase; its gate is the QIR configuration/script tests and
focused server/client migration runs before the full matrix. This groups
expensive builds without exposing an intermediate advertised endpoint.
Every build or rebuild in these work packages follows `REBUILD.md` subject to
the dependency and phase limits in the build gates below.

### PA01 — Configure and start the local bindings

Modify `zquic/src/Zquic.hh` and `zquic/src/Zquic_.hh`.

1. Add server-owned configuration for concrete original/preferred addresses by
   family, using Z address values and empty addresses for absent families.
2. Validate configuration once at startup: address family, concrete IP, port,
   duplicate binding, and a usable advertised alternative. Keep identical
   original/preferred endpoints from triggering a pointless migration.
3. Initialize the bounded endpoint slots with the server's existing allocator
   handles before any allocations; do not register allocators after startup.
4. Open all configured sockets. Publish server readiness only after all
   required bindings are ready; advertisement also requires the integrated
   activation checkpoint above. A configured bind
   failure fails startup and drains bindings already opened; do not silently
   advertise an unavailable endpoint or downgrade to unsupported.
5. Give callbacks enough stable endpoint identity to update the correct slot.
   Keep queue registration, diagnostics, and readiness accounting per physical
   endpoint, without duplicating connection state.

Acceptance: default configuration keeps its existing endpoint behavior;
preferred-enabled startup advertises only successfully bound, ready endpoints and cleans up
every partially completed startup.

#### Configuration and endpoint storage contract

Declare `Zquic::ServerAddrs` in `Zquic.hh`, before `Server`, with four exposed
`ZiSockAddr` values in this order: `original4`, `preferred4`, `original6`,
`preferred6`. Add the app-overridable callback
`ServerAddrs serverAddrs() const`, whose base implementation returns `{}`.
Keep `ServerParams = HubParams`. The server calls the callback once per start
attempt and stores an immutable normalized copy for that runtime. Changes to
the app's configuration take effect only after stop/drain and restart.

- Four empty addresses select the existing `localIP()`/`localPort()` behavior,
  including its wildcard/ephemeral-port support. No additional endpoint is
  allocated in this mode.
- Any nonempty value selects explicit mode; `localIP()`/`localPort()` are then
  ignored. Require at least one original and, after normalization, at least
  one preferred alternative. A preferred family requires an original of that
  family. Other families may be entirely absent.
- Each present value must have its declared family, a concrete unicast IP and
  port 1–65535. Reject wildcard, multicast, IPv4-mapped IPv6 and scoped/link-local
  IPv6 addresses; this API does not add a scope-id representation to Zi.
- Normalize `preferred4 == original4` or `preferred6 == original6` to an absent
  preferred family. Reject if that leaves no preferred alternative. Empty
  address values represent absence; do not accept a present address with a
  zero port as absence. Deduplicate equal remaining bindings before allocation;
  family validation makes other cross-family duplicates impossible.
- Invalid explicit configuration fails start through the existing typed error
  callback/start-failure path. Do not open any socket before validation.

Use a `ServerEP<Server>` adapter in `Zquic_.hh` derived from its existing
`Endpoint_` specialization. It stores a raw server pointer and immutable slot
ordinal and forwards endpoint callbacks to that server with its identity.
Replace the server's direct single-endpoint inheritance with one embedded
primary adapter and a fixed four-entry slot-pointer table. Allocate only the
additional configured adapters, each with its concrete `ZmNHeap` specialization;
release them in explicit finalization after owner drains, never in a callback
or destructor that still has pending work. Preserve the existing default-mode
server endpoint forwarding API by routing it to the embedded primary adapter.

Assign slots in normalized `original4`, `original6`, `preferred4`, `preferred6`
order, skipping absent/duplicate bindings. Slot zero is primary. Initialize
every slot with the already registered Rx/Tx allocator handles and distinct
queue ordinals. Keep readiness/failure/drain masks on their existing owner;
callbacks from a stopped runtime cannot update a later runtime's masks.

`Server::local()` returns the ready primary original binding for diagnostics
and default-mode callers. It is never the source for an explicit-mode
connection's path. Other endpoint ready callbacks must not overwrite it.
Per-connection original/active addresses come from packet/path state.

Each physical gate currently reserves 4096 slots of 24 bytes: 96 KiB per gate,
384 KiB for four, an additional 288 KiB over one. Record measured adapter,
physical connection and queue storage with `sizeof` in the implementation
evidence. Allocator handles and registered provider storage remain shared;
do not register or clone a provider per endpoint. Available provider backing
can impose an earlier aggregate limit than 16,384 queued datagrams. Record
that configured backing capacity and keep finite-provider exhaustion coverage.

Extend `ZquicAPITest.cc` for all normalization/error cases and default-mode
allocation counts; `ZquicRuntimeTest.cc` for partial bind failure, two-family
readiness, and stop/restart; `ZquicQueueTest.cc` for four independent queue IDs.

### PA02 — Create and route the advertised CID before the TLS flight

Modify `zquic/src/ZquicSrvLink.hh`, `zquic/src/ZquicLink.hh`,
`zquic/src/Zquic.hh`, and `zquic/src/Zquic.cc`; use the existing local CID table
and transport-parameter codec.

1. During server connection initialization, generate one preferred CID and reset
   token per connection. Both advertised address families share this pair.
2. Insert it into the existing Rx-owned local CID table at sequence 1 and make
   its route available before the handshake advertisement can be acted on.
   Keep the initial server CID at sequence 0. Roll back registration if setup
   fails before connection publication.
3. Populate `TransportParams::preferredAddress` from the ready server bindings
   and that connection's CID/token before encoding the TLS transport parameters.
   Preserve the current parameter-generation publication to Tx.
4. Count this CID against existing local/peer CID limits. Additional
   `NEW_CONNECTION_ID` issuance starts after the reserved sequence and uses the
   existing table; do not generate an independent sequence-1 CID or emit a
   redundant control frame just to repeat the transport parameter.
5. Integrate retirement, replacement, reset-token handling, router tombstones,
   and disconnect with the existing CID lifecycle. Preferred CID creation must
   not depend on `MigrationMode::Active` or a nonzero ordinary spare-CID reserve.

Acceptance: packets using the advertised CID on either preferred binding route
to the original link. Two connections have independent advertised CIDs/tokens;
retirement and shutdown leave no stale live routes or CID-limit leaks.

### PA03 — Observe the actual local path and validate before promotion

Modify `zquic/src/ZquicSrvLink.hh`, `zquic/src/ZquicLink.hh`,
`zquic/src/ZquicCliLink.hh`, `zquic/src/ZquicPath.hh`, and
`zquic/src/ZquicRecovery.hh`.

1. Carry `packetBuf->local` from endpoint Rx through server frame/control
   processing. Preserve the no-buffer test/helper contract explicitly rather
   than introducing a runtime fallback that guesses the local destination.
2. Replace remote-only path comparisons in affected shared helpers with the
   complete path identity. Account received bytes on the path that received
   them, including simultaneous local-server and remote-client changes.
3. When authenticated traffic reaches a configured preferred endpoint for the
   link, start or advance its existing bounded candidate state. Permit the
   configured preferred-address flow even when arbitrary active migration is
   disabled; do not broaden that exception to unadvertised endpoints.
4. Emit PATH_RESPONSE on the appropriate receiving endpoint and issue the
   server's own PATH_CHALLENGE from the preferred endpoint. Preserve candidate
   probe priority, bounded retries, anti-amplification, and packet-size rules.
5. Record validation proof and qualifying non-probing traffic independently.
   Support either arrival order. Promote only when both conditions hold,
   checking packet-number freshness through existing receive bookkeeping.
6. Keep ordinary STREAM/CRYPTO/control output on the active path while probing.
   On promotion publish the selected local/remote path to Rx and Tx through
   their owner handoffs. Apply the promotion/recovery contract below;
   do not restart TLS, discard retained ranges, or recycle packet numbers.
7. On timeout or refusal, clear only that link's candidate and continue on its
   original path. Keep delayed old-path packets from reverting a completed
   promotion. Preserve existing passive rebinding and preferred-client behavior.

Acceptance: a client can keep exactly the same source tuple and move only the
server destination. A probe alone cannot move ordinary data. Either ordering
of proof/non-probing input works, and unsuccessful probing preserves transfer.

#### Original path and receive observation

Extend `InitialInfo` in `Zquic.hh` with `ZiSockAddr local` populated from the
received `RxPkt`. Resolve the slot by comparing that concrete local address
against the immutable binding table (at most four comparisons). Carry its
ordinal and runtime generation into link setup; never infer it from the peer's
family. `SrvLink::receivedRouted()` initializes `Path::server` from this stored
original address instead of `app()->local()`. Publish the initial output target
to Tx before scheduling handshake output. Use this same address in connection
creation logging and original-path fallback. Default-mode wildcard behavior is
unchanged and does not advertise preferred addresses.

Accept new connections only on original slots. An unknown Initial received on a
preferred-only slot is dropped; registered CIDs on every slot still route into
the existing connection. Keep the one existing CID lookup. Carry `RxPkt` through
routing without extending it with an endpoint reference or a wrapper.

At the successful authenticated 1-RTT receive boundary, capture whether `pn`
exceeds the prior largest received Application Data packet number before
`noteAck()` advances it. Obtain the prior maximum from the existing ACK tracker,
including its empty/nonempty result, so packet number zero is handled. Add
`nonProbing` to `RxAckMeta`; the common frame parser sets it for any frame other
than PADDING, PATH_CHALLENGE, PATH_RESPONSE or NEW_CONNECTION_ID. ACK-only input
is non-probing despite not being acknowledgment-eliciting. Failed parsing,
authentication, duplicates and 0-RTT never qualify promotion.

After successful frame consumption, post one owner handoff with full local and
remote identity, PN freshness, and the non-probing flag. Queue PATH_RESPONSE
handling after path observation in this same ordered handoff; do not let a
per-frame callback promote before the packet's path metadata is available.
Credit received datagram bytes once to the matching active/candidate path, not
once per coalesced QUIC packet or per PATH_CHALLENGE frame. Retain stack-local
receive accounting through the existing datagram processing loop; do not add a
heap envelope or change payload ownership. A competing path's bytes cannot
increase the chosen candidate's anti-amplification allowance.

Runtime helpers require the packet's actual local address. No-buffer unit
helpers must supply an explicit local address argument; update their call sites
in `ZquicSockTest.cc` and `ZquicHandshakeTest.cc`. They may not call server-wide
`local()` to guess a preferred-mode destination.

#### Candidate transitions and output composition

Extend the existing `PathState` with the selected local slot and runtime
generation, `proofSeen`, `nonProbeSeen`, and `qualifyingPN` (null until qualified).
Keep the current migration attempt ID and timers. A candidate is the complete
local/remote tuple; no second candidate is stored. The following arbitration
applies to server receive-driven attempts, including passive rebinding. Keep
the client's explicit migration/socket-staging policy unchanged.

| Event | Action |
| --- | --- |
| Active-path input | Account on the active path; leave the candidate intact |
| No candidate; authenticated input at an advertised preferred binding, before preferred migration has completed | Start one candidate even if ordinary migration is disabled |
| No candidate; another path | Use ordinary migration policy; only fresh non-probing input may initiate a receive-driven change |
| Same candidate tuple | Account bytes, retain challenge/deadline/attempt, and latch qualifying fresh non-probing input |
| Different tuple while a candidate is Requested, Validating or Promoted awaiting CID commit | Retain the first candidate; do not replace it or extend its deadline; do not reserve another peer CID or credit it with these bytes |
| Matching PATH_RESPONSE, received on any path | Set `proofSeen` for the challenge's current attempt; never require response-path equality |
| Mismatched/stale response | No state change; retain current candidate |
| Both proof and qualifying input recorded for a preferred candidate | Enter the existing promotion/CID-commit handoff once |
| Timeout, CID refusal, stop or generation mismatch | Cancel timer/control work, release candidate peer-CID association using its existing owner acknowledgment, clear both latches, and retain active path |
| Delayed original-path input after preferred promotion | Process valid connection frames/ACKs; do not start a reverse local-server migration or change the active source |

The preferred exception requires membership in this connection's advertised
addresses, not merely any listener owned by the server. Set `nonProbeSeen` only
when the successful packet arrived on the exact candidate tuple and exceeded
the connection-wide prior AppData maximum at receipt. It stays latched for that
attempt; the matching response can arrive before or after it. Duplicate PN,
old-path input and probing-only packets cannot set it. Retain existing ordinary
client/passive promotion semantics outside the preferred-server flow.

A different tuple can still receive a bounded PATH_RESPONSE for its challenge,
from its receiving binding and within its own received-byte allowance; it does
not become a second validation candidate. Send this response directly with an
explicit endpoint target and no retained per-path registry. If immediate
admission fails, drop that response and let the peer retry. For the retained
candidate, continue using the existing challenge control/retry machinery.

Before preferred promotion, build candidate PATH_CHALLENGE/PATH_RESPONSE packets
with only probing frames and required PADDING. Pass `includeAck = false` to
`buildPathResponse()` for these responses, including its primary send path;
also keep PING, ACK, CRYPTO, STREAM and ordinary controls out of candidate
challenge/retry packets. Do not consume pending ACK state while building them.
Send ACKs and ordinary recovery from the active binding until promotion. A
response to a challenge is sent on its receiving tuple, whereas a matching
response received elsewhere still validates the tuple originally challenged.

Add deterministic `ZquicSockTest.cc` assertions for both proof/input orders,
ACK-only qualifying input, pending ACK during candidate response, competing
IPv4/IPv6 candidates, simultaneous peer rebinding, stale response after timeout,
PN zero, reordered input, no early ordinary output, and original-path input
after promotion. Extend `ZquicAckPublishTest.cc` for the metadata/ACK handoff.

#### Promotion, congestion and retained recovery

The current implementation has link-owned `RttEstimator`, `NewReno` and
`PTOBackoff`; `promotePath_4()` does not implement a migration reset. Add the
following Tx-owned transition there for a completed preferred-server migration,
before constructing any ordinary packet on the new path. Preserve the existing
behavior of unrelated client/passive migrations in this repair.

1. Cancel old PMTUD work and initialize the promoted path's UDP payload to
   `MinUDPPayload`, with its configured and peer ceilings retained. Do not carry
   an old PMTU success or pending probe into the new path.
2. Use a new monotonically increasing `pathEpoch` in link Tx and each existing
   `SentPkt`. This is a scalar in the recovery record, not a packet wrapper or
   owner reference. Initial ordinary output uses epoch 1; the successful
   promotion increments it. Unpromoted candidate probes use epoch 0 and do not
   update the active path's RTT, PMTU, ECN or congestion controller. They retain
   their existing packet/retry obligations and anti-amplification accounting.
3. Reset `RttEstimator` to its initial state, `PTOBackoff` to zero and `NewReno`
   to `NewReno{MinUDPPayload}` with zero new-path bytes in flight. Apply this
   conservative reset for both port-only and different-IP preferred migration;
   do not take the optional port-only state-retention exception. Retain the
   connection's packet-number counters, ACK ranges, TLS state, flow credit,
   stream FIN/reset state and every outstanding plaintext/recovery reference.
4. Stamp path epoch when a packet is constructed/admitted to its immutable
   output target. A protected packet queued on the old endpoint keeps its old
   epoch through physical completion after promotion. Charge new-path flight
   only for new-epoch packets; do not recharge old queued datagrams to the new
   controller.
5. Extend `PktTxUpdate`, `PktAckBatch`, `PktLossBatch` and `TxAckWork` processing
   so protocol retirement applies to all epochs while congestion release/growth,
   loss reduction, persistent congestion, RTT samples, PMTU results and ECN
   feedback apply only to the active path epoch. Pass the active epoch into
   bounded extraction/scans; stamp summaries and staged ACK growth with it.
   If promotion occurs between bounded continuations, discard stale path-metric
   summaries/growth, continue frame/ACK retirement, and start subsequent batches
   against the new epoch. Never let old ACKs subtract new-path flight bytes.
6. Preserve global loss/retransmit records and bounded scan progress. Lost or
   PTO-reclaimed old-epoch STREAM/CRYPTO/control ranges remain eligible for the
   existing retransmission batch; re-packetization on the promoted path stamps
   the new epoch and uses that path's current packet budget. Keep old records
   for late ACK retirement under their existing lifecycle. Recompute existing
   PTO/loss deadlines with the new estimator, without a second recovery queue.
   Reset PTO backoff only on qualifying new-epoch acknowledgment progress.
7. Start the promoted path with NotECT. Keep connection-wide received ECN
   counters monotonic. Once no old-epoch ECT packet remains outstanding, seed
   the new path's peer-ECN baseline from the latest processed ACK_ECN snapshot
   and restart existing ECN testing if enabled. ACKs covering old epochs may
   advance the baseline but cannot trigger new-path CE reduction or validation
   failure. If an unambiguous baseline is unavailable, keep NotECT; ECN is
   optional and must not block transfer.

Use `ZquicRecoveryTest.cc`, `ZquicCongestionTest.cc` and `ZquicRttLossTest.cc`
for mixed-epoch ACK/loss, promotion between bounded ACK continuations, old-path
loss and PTO retransmission, and late local completion. Assert exactly-once
retirement, no new-controller changes from old input, fresh RTT/cwnd for both
port-only and different-IP promotion, and recovery of complete payload/FIN.
Use `ZquicPMTUDTest.cc` for old probe results after promotion. Update the
verification table's recovery expectations to this explicit policy.

### PA04 — Select physical output and capacity on the same endpoint

Modify `zquic/src/Zquic.hh`, `zquic/src/ZquicSrvLink.hh`, and
`zquic/src/Zquic_.hh` using the existing physical endpoint gates.

1. Select a stable endpoint slot from the Tx-owned active or explicit probe
   path. Carry that selection through allocation/admission, send, capacity
   reservation, cancellation, and completion.
2. Bind wait/reservation tokens to the selected endpoint. An original-endpoint
   credit must not authorize preferred-endpoint submission. On path change,
   cancel/reacquire waits using existing owner acknowledgments and fences.
3. Preserve final-buffer protection, registered provider geometry, immutable
   queued destination/ECN, the 4096-packet limit per physical queue, ordinary
   FIFO ordering, and priority admission semantics.
4. Preserve per-endpoint physical generation checks for posted output. A stale
   callback must not select a replacement socket or clear a newer path's work.
5. Reuse the existing local-completion contract. Local completion is not a QUIC
   ACK and cannot release retained plaintext or remove recovery obligations.

Acceptance: capture shows correct server source IP/port for every probe and
ordinary packet. Queue saturation and delayed callbacks cannot cross endpoint
gates, lose recovery work, or reroute already protected output.

#### Connectionless allocation and replies

Thread receiving slot ordinal and runtime generation through `routeLong()`,
`sendVerNeg()`, `sendRetry()` and `sendStatelessReset()`, independently of a
link's active path. Select allocation and send from that slot's own
`pktAllocTarget()` snapshot, including physical identity/generation. Version
Negotiation and Retry currently receive only the remote address; add the local
selection argument at their call sites. Stateless Reset already has `RxPkt`;
resolve its receiving binding before allocation. Never use the primary adapter
as a fallback for a missing or stale explicit selection.

For both connectionless and connection output, carry the same selection from
allocation through reservation and send; stale identity/generation fails that
submission instead of selecting another slot. Connectionless replies do not
create persistent per-peer waits: failed admission drops the reply, records the
failure on its physical endpoint, and relies on the peer's normal retry. Update
queue/drop diagnostics on the selected endpoint. Keep version/Retry validation
and stateless-reset eligibility/size rules unchanged.

In `ZquicRuntimeTest.cc`, send unsupported-version and Retry-triggering Initials
to two original bindings and assert each reply's exact source. Install retired
CID/reset state in the existing socket fixture and exercise Stateless Reset
through both bindings. In `ZquicQueueTest.cc` and `zquictxqueuetest.cc`, delay
send/admission until after stop/restart and require stale-target rejection on
each slot without consuming another endpoint's credit.

### PA05 — Drain shared bindings and concurrent connections correctly

Modify the server lifecycle in `zquic/src/Zquic.hh` and the endpoint adapter
and lifecycle in `zquic/src/Zquic_.hh`; integrate link drain in
`zquic/src/ZquicSrvLink.hh` and `zquic/src/ZquicLink.hh`.

1. Keep all configured listeners server-owned until server shutdown. Do not
   apply the client's socket-swap/close sequence to a shared server binding
   when one connection promotes or abandons a candidate.
2. Stop admission and new path work, drain connection Rx and Tx, then disconnect
   and drain every physical endpoint before releasing slots and server state.
   Aggregate asynchronous completion with bounded owner-local accounting.
3. Cover stop during startup, handshake, validation, promotion, blocked
   submission, and physical completion. Fence delayed callbacks by runtime,
   endpoint generation, and migration attempt as appropriate.
4. Preserve unrelated connections on original/preferred endpoints when another
   connection fails, retires its advertised CID, migrates, or disconnects.

Acceptance: no live routes, queued callbacks, wait tokens, or endpoint buffers
outlive their owner drains. Repeated start/stop and failed startup are leak-free.

### PA06 — Enable the QIR server mode with actual address setup

Modify `zhttp/interop/zhttpqir.hh`, `zhttp/interop/zhttpqirimpl.cc`,
`zhttp/interop/qir_endpoint.sh`, `zhttp/interop/Dockerfile.interop`,
`zhttp/itest/zhttpqirtest.cc`, `zhttp/itest/zhttpqirsmoketest.cc`,
`zhttp/itest/qir-script-test.sh`, and `zhttp/interop/README.md`.

1. Add typed environment/configuration values for concrete original and
   preferred endpoints. Discover actual configured container addresses by
   family; do not assume `hostname -I` ordering or embed deployment addresses
   in library code.
2. For `connectionmigration`, bind the original QIR port and advertise a
   different, configurable preferred port on the same container IP addresses
   (defaults: 443 and 8443). This exercises the local endpoint change without
   requiring simulator-network changes or additional IP aliases. Also support
   explicitly configured different-IP preferred endpoints for local fixtures.
3. Enable `ConnectionMigration` in `caseSupported()` and `caseHQ()`, and route it
   through the existing HQ server/file-transfer implementation. Keep the QIR
   client's runner-selected `transfer` behavior and its existing preferred
   address handling.
4. Missing/invalid mode configuration is a usage or runtime failure, not a
   successful transfer or a blanket `127`. Retain unsupported status for modes
   that are still genuinely unimplemented.
5. Preserve the existing `qir-run.py` preferred-address validation ordering and
   CID checks. Do not relax the checker, suppress failures, patch peers, or
   substitute a reconnect for migration.

Acceptance: the server mode reaches the real transfer, advertises a reachable
alternative, and supplies packet evidence of CID change and validated migration.

#### QIR environment and discovery contract

Add `DefaultPreferredPort = 8443` alongside `DefaultPort`. Add
`Zquic::ServerAddrs serverAddrs` and `unsigned preferredPort` to `QIR::Env`;
initialize the latter to `DefaultPreferredPort`. `HQServer::serverAddrs()`
returns the typed value from `Env`. Existing cases leave it empty and keep
their current binding behavior.

The following values apply only to `role == Server` with
`TESTCASE=connectionmigration`. Reject that testcase in the client role with
`Usage` (2); QIR deliberately selects `transfer` for the client in this test.

| Environment variable | Meaning and default |
| --- | --- |
| `ZHTTP_QIR_PORT` | Existing original port; default 443; decimal 1–65535 |
| `ZHTTP_QIR_PREF_PORT` | Preferred port; default 8443; decimal 1–65535 |
| `ZHTTP_QIR_ORIG4`, `ZHTTP_QIR_ORIG6` | Concrete numeric original IP for that family; `off` disables the family; unset requests entrypoint discovery |
| `ZHTTP_QIR_PREF4`, `ZHTTP_QIR_PREF6` | Concrete numeric preferred IP for that family; unset uses that family's original IP; `off` omits its preferred endpoint |
| `ZHTTP_QIR_IFACE` | Interface for discovery; default `eth0`; an explicit original address bypasses discovery for its family |

Port fields are shared across families. An explicit preferred IP may differ
from its original and may use the same port if the IP differs; an identical
IP/port pair is normalized away under PA01. Require at least one effective
alternative. A preferred address for a disabled/absent original family is a
usage error. Parse IP values numerically with the existing platform
`inet_pton` wrapper/native declaration and construct `ZiIP` from `in_addr` or
`in6_addr`; do not use the string constructor's DNS fallback. Apply PA01's
family, unicast, scope and nonzero-port rules. No hostnames, CIDR suffixes,
bracketed address strings, or embedded ports are accepted.

In `qir_endpoint.sh`, resolve originals before network setup when this server
mode is selected. For each unset original, query `ip -o -4 addr show dev
"$iface" scope global` or its `-6` equivalent. Strip prefix lengths, exclude
tentative/deprecated entries, and deduplicate. Zero eligible addresses exports
`off` for that family; exactly one exports its numeric address; more than one
fails with `Error` (1), requesting an explicit original. An unknown interface
or failed `ip` command is also `Error`. Never overwrite an explicit value.
Validate interface names as nonempty single arguments, with no leading `-`;
pass them quoted. Discovery does not choose from `hostname -I` output.

For direct execution of `zhttpqir server` without the entrypoint, `loadEnv()`
does no interface discovery: explicit original values are required for enabled
families, and missing originals are absent. With none, return `Usage`. This
keeps parsing deterministic and local fixtures independent of container
network layout. A shell-discovered zero-family result is a runtime `Error`
before exec. Malformed explicit addresses/ports and normalized no-alternative
configuration are `Usage`; bind/readiness/allocator failures are `Error`.
Only genuinely unsupported testcases return 127.

Replace the entrypoint's positional `hostname -I` selection in
`setup_runner_net()` and `wait_for_sim()` as well: obtain IPv4 and IPv6
independently from `eth0` using the same family query, with the existing QIR
subnet predicates selecting runner-route setup. Keep deployment subnet
knowledge in the shell adapter, not in zquic. Do not use a configured
different-IP preferred address as the simulator gateway. Non-runner local
fixtures skip simulator setup as they do today. Test the entrypoint with a
fake `ip` executable for reordered families, absent IPv6, multiple addresses,
explicit overrides, `off`, unknown interface and discovery failure.

Extend `zhttpqirtest.cc` with numeric/family/port parsing, defaults, overrides,
invalid combinations and status assertions; extend `qir-script-test.sh` with
the fake discovery commands; extend `zhttpqirsmoketest.cc` with original and
preferred address setup through `Env`. Keep its existing runner/checker
assertions intact. Document all variables and direct-versus-entrypoint behavior
in `zhttp/interop/README.md`.

## Verification plan

Extend existing fixtures and targets instead of adding a parallel harness.
Use owner-separated Rx, Tx, and mx threads where ownership is under test.

| Area | Existing test location | Required observations |
| --- | --- | --- |
| Parameter/CID bootstrap | `zquic/test/ZquicAPITest.cc`, `zquic/test/ZquicCodecTest.cc`, `zquic/test/ZquicHandshakeTest.cc`, `zquic/test/ZquicCIDTest.cc` | Configuration normalization; encoded addresses/CID/token equal registered state; absent family; sequence-1 accounting; generation publication; setup rollback |
| Paths and control frames | `zquic/test/ZquicSockTest.cc`, `zquic/test/ZquicRuntimeTest.cc`, `zquic/test/ZquicAckPublishTest.cc` | Same remote tuple/new local endpoint; both proof/input orderings; matched/mismatched challenges; response on another path; pending ACK cannot enter a candidate probe; competing candidate retained; PN freshness; timeout fallback |
| Physical output | `zquic/test/ZquicQueueTest.cc`, `zquic/itest/zquictxqueuetest.cc` | Correct source endpoint; endpoint-specific credit; EAGAIN; full queue; provider exhaustion; stale identity; already queued output remains correctly addressed |
| Actual connection | `zquic/test/ZquicRuntimeTest.cc`, `zquic/test/ZquicLoopTest.cc` | One TLS connection; IPv4 and IPv6; port-only and different-IP alternatives; correct original handshake/VN/Retry/reset source; advertised CID reaches original link; complete payload and FIN |
| Recovery | `zquic/test/ZquicRecoveryTest.cc`, `zquic/test/ZquicCongestionTest.cc`, `zquic/test/ZquicRttLossTest.cc`, `zquic/test/ZquicPMTUDTest.cc` | Fresh controller/RTT on promotion; mixed-epoch ACK/loss and bounded continuations; old queued completion and retransmission; PMTU/ECN isolation |
| Policy/interaction | `zquic/test/ZquicSockTest.cc`, `zquic/test/ZquicRuntimeTest.cc`, `zquic/test/ZquicCIDTest.cc` | Preferred flow with ordinary active migration disabled; disabled-client policy retains original; simultaneous rebinding; CID retirement; delayed old-path packets |
| Multiple connections/lifecycle | `zquic/test/ZquicRuntimeTest.cc`, `zquic/test/ZquicQueueTest.cc` | Original and migrated connections share listeners; partial startup failure; stop during each async stage; repeated restart |
| Upper layer and adapter | `zhttp/itest/zhttpqirtest.cc`, `zhttp/itest/zhttpqirsmoketest.cc`, `zhttp/itest/qir-script-test.sh` | HQ dispatch/configuration; malformed environment; deterministic discovery; original HTTP/3/transport regression suite; independent checker remains strict |

At least one runtime test must retain the client's original source IP and port
throughout migration. The existing Zquic client stages another socket and can
change its source port; testing only that behavior can conceal the remote-only
server path comparison. Use the existing packet/endpoint fixtures to control
this condition explicitly.

Exercise the common endpoint contract with builtin UDP and the existing mx
plugin fixtures when available in the current configuration. Keep provider
backing and no-copy assertions. Changes to Zi, Zutcp, or backend internals are
not part of this plan; report a demonstrated lower-layer blocker separately.

### Build and interoperability gates for the implementation phase

Adopt `REBUILD.md` for **all builds and rebuilds**, including prerequisite
libraries, focused fixtures, integration tests, the QIR endpoint and image
preparation. Apply its current-configuration, object-reuse, batched-build,
subagent, shared eight-job make jobserver, phase-freeze, verification and residue
cleanup rules, with these scope restrictions taking precedence:

- Stop at `zhttp` (Phase 8). Do not execute Phases 9–20 or rebuild any module
  beyond `zhttp`.
- Within Phases 1–8, rebuild only `zquic`, `zhttp` and their direct or indirect
  dependencies in the current configuration. Inclusion in an earlier phase or
  in top-level `SUBDIRS` alone does not qualify a module.
- The current library dependency closure is `zu`, `zm`, `zt`, `ze`, `zf`, `zi`,
  `ztcp`, `ztls`, `zquic`, `zhttp`, plus `zdbus` when enabled by the Linux TLS
  build. Confirm enabled dependencies from the current Makefiles before
  execution and retain the top-level configuration's platform exclusions.
  In particular, omit `zv` from Phase 1 and skip Phases 5–7 (`zpkt`, `zutcp`,
  `zfix`); those modules are not in this build dependency closure. Existing
  optional plugin fixtures may use available artifacts without rebuilding
  unrelated modules.
- Apply Phase 1 only to its eligible foundation modules, Phase 2 to `ztcp`,
  Phase 3 to enabled `zdbus` and `ztls`, Phase 4 to `zquic`, then Phase 8 to
  `zhttp`. Respect dependency order and phase freezes; omit unrelated work
  even when `REBUILD.md` normally groups it into the same phase.
- Use scoped recursive make targets or an explicitly restricted `SUBDIRS`
  traversal sharing one jobserver. Do not run an unrestricted top-level build,
  test, clean or install that would traverse excluded modules. Build each
  prerequisite library before dependents, and each directory's default `all`
  target before its `test` target. Reuse up-to-date outputs; no unnecessary
  clean or build-configuration switch.

This expands rebuild/verification scope to necessary dependencies, not the
source edit boundary above. Report a demonstrated prerequisite defect under
the existing lower-layer-blocker rule instead of silently expanding repairs.

1. Complete the ownership/path implementation before an expensive full build.
   Rebuild `zquic`, then run focused affected fixtures and its full suite.
2. Rebuild `zhttp`, including its QIR endpoint, then run its full suite and
   existing H2 interoperability checks.
3. Require the applicable current-config sanitizer gates. Use Memcheck for
   memory debugging as documented. If active ASan prevents Memcheck startup,
   record that limitation; do not count an uninstrumented wrapper as a pass or
   switch configurations without authorization.
4. Package the verified endpoint and libraries in a distinct immutable QIR
   image. Record host/image hashes, configuration, runner revision, and pinned
   cached peer identities.
5. First run focused `connectionmigration` cases in both roles against the
   existing reference peers. Verify successful cases have one connection,
   advertised preferred address, changed CID, matched path proof, correct
   source addresses, and complete file contents. A supported reference client
   must exercise Zquic's server role; unsupported peers are coverage gaps.
6. Run the full 176-cell matrix on the final image. Record focused and full runs
   separately. Keep all failed and unsupported cells visible. Existing quiche
   partial-request/rebinding failures and the interrupted MsQuic baseline do
   not authorize suppressions or presumed classifications for a new run.
7. Preserve evidence, restore runner registration exactly, remove owned test
   containers/networks, and clean verified temporary/test residue. Run
   `git diff --check`; preserve unrelated working-tree changes.

## Completion criteria

- A configured server advertises ready preferred endpoints and a correctly
  registered per-connection CID/token through its real TLS handshake.
- The same connection migrates correctly with either an unchanged or changed
  client tuple. Local endpoint selection and recovery stay correct under loss,
  backpressure, failed validation, CID retirement, and shutdown.
- Multiple connections share listeners without disrupting one another. State
  and storage remain bounded; no new payload copy, packet wrapper, per-packet
  owner reference, or hot-path allocation is introduced for address selection.
- QIR server `connectionmigration` is exercised successfully by a supporting
  reference client. Client-role migration and ordinary transfer/rebinding
  retain their coverage. Unsupported and failed cells remain separately
  reported; no blanket all-green claim is made from incomplete coverage.
- Update `zquic/README.md`, `zquic/GUIDELINES.md`, and
  `zhttp/interop/README.md` to describe the implemented configuration, endpoint
  lifetime, supported QIR roles, and actual verification limits.
