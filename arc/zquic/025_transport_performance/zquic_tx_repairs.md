# Zquic transmit repairs

## Scope and decision rule

Source audit of the current working tree, based on HEAD `83abefd20` plus the
existing local changes, on 2026-11-21. This document specifies repairs; it does
not record implemented fixes or successful test runs. No production source was
changed for this audit.

The scope is application admission through STREAM/CRYPTO retention,
packetization, protection, recovery, physical endpoint admission, common ZiTx,
builtin UDP output, and the repository's Zutcp mx plugin over AF_XDP/DPDK.
Relevant declarations, tests, examples and upper-layer callers were inspected.
This is not a complete audit of HTTP/3, TLS internals, or NIC drivers. Other
implementations of ZiMxPlugin may have different costs.

**Do not require profiling evidence for repairs that demonstrably remove
computation.** Removing an unnecessary allocation, payload copy, descriptor
copy, lookup, encoding pass, or duplicate transmission is justified by the
source. Correctness and ownership verification remain required. Benchmarks may
quantify those gains but are not prerequisites for those repairs. Only changes
with competing costs or changed scheduling policy have a performance decision
gate, identified separately below.

References name functions as well as files because line numbers will move.

## Contracts to preserve

- Protocol Rx, protocol Tx and physical mx Tx are separate ownership domains,
  even when some configurations place them on the same scheduler thread.
- Retained plaintext belongs to QUIC ACK/loss recovery. Protected datagrams
  belong to the endpoint/common writer. Backend submission and device retirement
  are separate again. Local send success must not retire STREAM or CRYPTO data.
- Keep source-to-destination vectored encryption into the provider's final
  writable packet span. Never consolidate by staging plaintext or ciphertext.
- Keep owned-buffer admission and direct construction into retained plaintext.
  Borrowed application bytes need one ownership-acquisition copy; owned bytes
  do not. Descriptor state for independently admitted ranges must be independent.
- Keep packet numbers consumed after protection/submission refusal; never
  recycle a packet number or nonce as an optimization.
- Keep the 4096-datagram physical admission bound, including the installed head,
  FIFO ordinary output, newest-first priority immediately after the active
  head, immutable queued destination/ECN, and physical identity/generation fencing.
- Ordinary ACK publications remain shared publication, not a scheduler post per
  ACK. Preserve exceptional ACK ordering, lost-wakeup fences and bounded work.
- Retained retransmissions receive ACK-reopened credit before fresh bulk output.
  Preserve PTO space selection, probe budgets and candidate-path priority.
- Preserve finite provider exhaustion as the existing local resource-failure
  path; endpoint queue pressure uses its existing capacity reservation protocol.
- Preserve owner drains, cancellation acknowledgments and independent backend
  leases. Do not add per-packet strong references to links or endpoints.
- Preserve the current CRYPTO epoch/reset retention contract. Releasing TLS
  output on individual ACKs would be a separate lifetime-policy change, not an
  incidental consequence of replacing descriptors.

The current dependency contract is described in
[review_context/zquic-zitx-contracts.md](review_context/zquic-zitx-contracts.md).
Its historical statements must be checked against current code. In particular,
the current ZiTxContext has `offset`, signed `length`, `state`, `tos`, `buf` and
`fn`; do not design around nonexistent saved-context/TxDataDone facilities.

## Repair inventory

"Direct" means the identified work can be removed without a profiling gate.
"Structural" also has a demonstrated saving, but requires the stated ownership
or API restructuring. Neither label relaxes verification.

| ID | Priority | Repair | Kind | Main saving |
| --- | --- | --- | --- | --- |
| TX01 | High | Submit provider-backed UDP output in place | Structural | Full datagram copy and second packet allocation |
| TX02 | High | Add unacknowledged intervals by value | Direct | Temporary heap node per interval insertion |
| TX03 | High | Consolidate retained STREAM storage and unsent membership | Structural | Writer queue links, separate range allocation, ordered-index work |
| TX04 | High | Make recovery and lost membership intrusive | Structural | Recovery list allocation; lost-PN searches and indirection |
| TX05 | High | Reduce qlog captures to payload-free values | Direct | Payload refcount churn, owner pointers and delayed backing release |
| TX06 | High | Remove diagnostic-only recovery accumulation from normal builds | Direct | Lost-frame copies/allocations and ACK-PN sampling |
| TX07 | High | Remove unconditional second Handshake CRYPTO transmission | Direct | Duplicate encryption, packet/recovery allocation and output |
| TX08 | High | Give runtime Tx protectors one owner and install only changed keys | Structural | Duplicate crypto contexts, repeated context rebuilding and snapshots |
| TX09 | Medium | Remove unused supplementary cipher state | Direct | Unused cipher contexts, fields and validation |
| TX10 | Medium | Construct sent-packet records in their retained node | Structural | Full frame-array copy and buffer reference churn |
| TX11 | Medium | Store CRYPTO epoch coordinates directly | Structural | CryptoFlight object per nonempty epoch |
| TX12 | Medium | Use bounded CRYPTO-prefix scratch and direct retained-range lookup | Direct | Packet-sized scratch and repeated range scans |
| TX13 | Medium | Protect coalesced long packets into one destination | Structural | Handshake ciphertext copy and temporary packet allocation |
| TX14 | High | Admit data and FIN as one producer operation | Structural | Extra handoffs/flushes and avoidable separate FIN packet |
| TX15 | Medium | Coalesce redundant flush and recovery continuations | Direct | Duplicate scheduler work and empty flushes |
| TX16 | Medium | Consolidate packetization and remove unused assembly counters | Structural | Duplicate algorithms and test-only runtime counters |
| TX17 | Medium | Compute STREAM payload fit without bytewise re-encoding | Direct | Repeated prefix encoding |
| TX18 | Medium | Index endpoint reservations by stable token identity | Structural | Linear reservation-membership scan |
| TX19 | Medium | Resolve stream-specific ACK control once | Direct | Lookups/refcounts for global controls and repeated stream lookup |
| TX20 | Medium | Bound examined work as well as emitted packets | Direct liveness repair | Unproductive owner-thread scans |
| TX21 | Medium | Consolidate protection/submission and path-policy scaffolding | Structural | Repeated logic and divergent completion behavior |
| TX22 | Low | Pass known plaintext length through protection | Direct | Repeated descriptor walks and tautological check |
| TX23 | Low | Remove obsolete APIs, policy parameters and stale Tx claims | Direct | Dead surface, misleading configuration and documentation |
| TX24 | Medium | Reuse real interval-index nodes during merge/split | Direct | Replacement allocations during range updates |

## TX01 — Eliminate the plugin's second UDP packet

**Evidence.** In [zutcp/src/ZutcpUDP.cc](zutcp/src/ZutcpUDP.cc),
`UdpCxn::submit()` calls `allocPacket()`, copies every protected QUIC byte with
`memcpy`, writes UDP/IP/Ethernet, then calls `sendPacket()`. The producer already
has a typed TxUDP provider allocation with network headroom. Consequently the
current plugin path holds two output backings for one unicast datagram and
allocates a second metadata object. This is below the final-buffer protection
boundary in Zquic, not a limitation of vectored encryption.

**Repair.** Make the registered TxUDP buffer the transmitted backing. Frame
Ethernet/IP/UDP into its reserved headroom and submit the resulting raw wire span
to the backend. Add the necessary UDP operation to the existing Zutcp submission
machinery rather than routing a ZiIOBuf through an unsafe PacketBuf cast.
`TxPkt` is not a Zutcp PacketBuf and does not contain its TCP/retained fields.

Keep the producer's `skip`, `length`, owner and callback metadata unchanged
through Zi completion: calculate the wire pointer/length separately. The backend
acquires its existing device/kernel lease on accepted submission; Zi retains the
caller lease until its callback releases the original object. Do not use the
current metadata-detaching `sendPacket()` verbatim on that producer object.
Rejected submission acquires no backend lease and leaves the original range
valid. Check registered pool identity and usable family-specific headroom at
this adaptation boundary. Provision sufficient room through allocator setup.
For an unsupported backing representation, use an explicit rejected contract;
do not silently restore the full-payload copy fallback.

Audit and migrate other Zutcp UDP producers to the selected TxUDP allocator
before tightening this boundary. The old copying adapter accepted generic
producer buffers; changing its backing contract requires updating those callers,
not merely optimizing Zquic and leaving other repository UDP senders broken.

**Verification.** Provider-backed QUIC output reaches AF_XDP and DPDK with the
same backing identity; headers/checksums and IPv4/IPv6 ECN match. Cover device
retirement before and after Zi completion, refusal, close/rebind, stop/restart,
and final release exactly once. Keep simulated-wire copies in test fixtures
distinct from production copies. Native builtin UDP output remains supported.
No benchmark is required to justify removing the allocation and memcpy.

## TX02 — Delete allocation-only interval adapters

**Evidence.** `Stream::recordTxUnackd()` in
[ZquicStream.hh](zquic/src/ZquicStream.hh) and the CRYPTO case of
`Link::recordTxUnackd_()` in [ZquicLink.hh](zquic/src/ZquicLink.hh) allocate a
`TxUnackdRanges::Node`. In [ZquicPQueue.hh](zquic/src/ZquicPQueue.hh),
`TxUnackdRanges::add(Node *)` immediately copies its value into the value-based
interval store and releases the temporary node. Its `find()` similarly allocates
a detached value wrapper.

**Repair.** Call `add(TxUnackdRange{...})` directly. Remove the allocation-only
Node/add(Node *)/find-returning-node surface after migrating repository callers;
use an output value or a scoped callback if an exact lookup is needed. Keep
real indexed fallback nodes, interval merging, FIN-as-one-position handling and
the existing inline-to-index promotion policy.

**Verification.** Existing interval/FIN, partial ACK, retransmission and
promotion tests pass. Allocation accounting shows no temporary wrapper on the
inline path. An indexed fallback may still allocate its actual retained node.

## TX03 — Consolidate STREAM backing, range state and unsent FIFO

**Evidence.** `TxStream_::allocBuf_()` allocates a `TxDataPQueue::Node` with
inline bytes, but `sendAdmitted()` puts it inside a separately allocated
`StreamTxRanges::Node`. The first object's priority-queue ancestry is unused by
that path. `txRange(0)` obtains the first item by iteration; `consumeTxRange()`
then finds the same key, deletes it by key, and reinserts a partial tail.
Fresh admitted offsets are monotonically increasing, and production packetization
consumes the head. Recovery has separate queues.

**Repair.** Use an intrusive unsent FIFO whose node is the retained plaintext
buffer itself, with stream-coordinate metadata. Allocate writer storage through
the registered plaintext allocator using that concrete buffer type. Remove the
unused TxDataPQueue layer and the normal writer's separate range wrapper.
For an externally owned buffer, allocate one explicit range-view node holding
the original owner and independent offset/length; preserve the no-payload-copy
adoption path. Independent admissions must not mutate a shared external
descriptor's cursor.

Peek and commit the selected head directly. Partial consumption updates only
the head's range state; full consumption unlinks it. Remove key lookup,
delete-by-key and reinsertion for this operation. Keep recovery TxRange
coordinates absolute to their retained allocation, not dependent on the changing
unsent cursor. Preserve the `commitTxRange` customization used by
[ZhttpServerImpl.hh](zhttp/src/ZhttpServerImpl.hh) to sequence final commands.

**Verification.** Direct construction, external adoption, two views of one
backing, partial consumption, reset, pending off-owner admission and HTTP final
command ordering. Writer-buffer admission requires one backing/node allocation,
not a backing node plus a range node. Maintain admission counts exactly once.

## TX04 — Intrusive recovery and lost-packet membership

**Evidence.** In [ZquicRecovery.hh](zquic/src/ZquicRecovery.hh),
`PktTxSpace::add()` allocates a sent-packet node, then `linkRecovery()` allocates
a `RecoveryPktList` node containing a pointer to that same packet.
`SentPkt::recoveryNode` is a type-erased pointer back to the second allocation.
Lost membership separately stores packet numbers in `m_lostPNs`; late ACKs
remove a number with `del(p.pn)`, and eviction retrieves its sent node again.

**Repair.** Stack intrusive membership on the allocated sent-packet node for
the sent index, eligible-recovery list and retained-lost list. Use appropriate
shadow nodes. Remove the pointer-valued recovery wrapper and the recoveryNode
back-pointer. Put the retained packet itself in loss order, allowing direct
unlink on late ACK and direct oldest-node eviction, without the number queue
and follow-up sent-index lookup.

Keep recovery order oldest-first, late-ACK records and the existing retained-loss
bound. Do not replace these lists with container scans or discard records earlier
merely to save storage.

**Verification.** PTO order across repeated retransmissions; ACK after loss/PTO;
packet discard; retained-loss eviction; bounded teardown; all queue telemetry.
One allocated sent-packet object owns its memberships. Run existing outstanding
index invariant checks throughout these transitions.

## TX05 — Payload-free qlog snapshots

**Evidence.** `finishProtPktTx()` captures a full `TxPktRefs` in its qlog lambda.
That type contains `Stream *` values and SentFrameRef values containing
`TxRange::buf`. `QLogTxFrameRefs` also copies SentFrameRef wholesale from loss
updates. The eventual formatter uses only scalar/frame metadata. No payload
bytes need to escape, but buffer references currently do: logging prolongs
plaintext lifetime and performs refcount operations across the logger boundary.
This conflicts with the explicit qlog capture contract in
[zquic/GUIDELINES.md](zquic/GUIDELINES.md).

**Repair.** Define one bounded qlog frame snapshot containing only fields that
the logger uses: kind/type, stream ID, offset, length, FIN, control values and
permitted CID metadata. Do not include owner pointers, TxRange, ZiIOBuf refs,
challenge bytes or reset tokens. Populate it inside the enabled ZquicLOG capture
initializer; build qlog events/JSON on the logger thread. Replace both capture
types with this representation.

**Verification.** Hold the logger, finish ACK/reset/teardown, and verify plaintext
backing is released independently of logger drain. Existing qlog frame fields
remain correct. Disabled/release logging evaluates no snapshot construction.

## TX06 — Stop collecting diagnostic-only recovery data unconditionally

**Evidence.** `PktTxUpdate::ackd()` always samples ACKed PNs into a 64-entry
array, even though production readers use them for qlog. `lost()` always calls
`addLostFrames()`, which copies every lost SentFrameRef into a growing
SentFrameUpdates array. Retransmission has already been queued by `lose_()`;
normal loss accounting uses aggregate fields. One protocol consumer,
`rejectZeroRTTTx()`, tests whether `update.lostFrames` is nonempty to request
retransmission. Other production consumers format qlog/counts.

**Repair.** Replace that protocol emptiness dependency with an ordinary scalar
lost-frame/retransmission-work indicator. Gather bounded, payload-free loss
summaries and ACKed-PN samples only when debug qlog is enabled, with a
release-elided optional collector. Eliminate unconditional full lostFrames
storage, construction, growth and destruction. Keep `ackdFrames` until its real
ACK-retirement consumers are changed; it is not diagnostic-only and must never
be truncated to a qlog sampling limit.

**Verification.** Release and debug-qlog-disabled recovery performs no PN sample
writes or lost-frame descriptor accumulation. Zero-RTT rejection still schedules
all required recovery. Multi-frame loss, PMTUD/congestion totals and qlog
truncation/counts remain correct; large ACK retirement stays complete.

## TX07 — Remove the duplicate successful Handshake send

**Evidence.** The free `sendCryptoFlights_()` in
[Zquic.hh](zquic/src/Zquic.hh) invokes `send(...)` once for each chunk, then
invokes it again for the same offset/payload/ref whenever the first call succeeds
and the space is Handshake. The second invocation creates another protected
packet and recovery record. There is no intervening loss or PTO decision.

**Repair.** Submit each newly produced CRYPTO chunk once. Remove the
Handshake-only second call. Recovery/PTO handles retransmission; an existing
send refusal still takes the existing retained defer path. Do not replace the
duplicate with a timer, extra retry queue, or unconditional probe.

**Verification.** A counting sender observes one call per fresh chunk in every
epoch. Lost Handshake packets still recover through the existing PTO/loss path;
handshake confirmation and key retirement continue to pass. No profiling gate.

## TX08 — One runtime Tx protector, incremental key publication

**Evidence.** `Crypto::updateTrafficKey_()` creates a Tx PktProtState on Rx when
TLS emits an encryption secret. `snapshotTxCrypto()` copies the secrets to the
protocol Tx owner, whose `installTxCrypto()` initializes its own Tx protectors.
Every flight snapshot includes all installed keys, and `txInstallSecret()`
unconditionally clears/rebuilds the corresponding context, including unchanged
keys. TLS output without a new traffic secret can therefore rebuild contexts.
Standalone Crypto tests also use its protector-taking interface.

**Repair.** Separate TLS secret publication from operational packet protectors.
Rx retains the TLS-generated Tx secret/version for publication; runtime Tx owns
the only encryption context for that secret. Publish only changed key levels
and changed parameter state, fenced by runtime epoch and a per-level generation.
Install a generation once. Keep key updates, 0-RTT and retired-space suppression
explicit. Do not compare secret byte strings on every send to detect changes.

Migrate standalone Crypto consumers to explicit packet-protector ownership
rather than keeping duplicate runtime contexts for test compatibility. Keep
decryption contexts on Rx, and never read Rx key storage from packetization.

**Verification.** Instrument context creation in a fixture: one runtime Tx
installation per key generation, no reinstallation for an unchanged snapshot.
Cover Retry, no-output TLS progress, ticket output, 0-RTT rejection, key update,
late snapshot after reset and Handshake retirement on both client/server.

## TX09 — Delete unused hpSupp state

**Evidence.** `PktProtState::init()` allocates `hpSupp` for encryption, and
`protect_()` requires it and `hpSuppCipher`. The actual operation calls
`aeadEncryptV()` followed by `trafficMask()` using `state.hp`; it never uses
hpSupp. Searches of the Zquic production code find no supplementary operation.

**Repair.** Remove hpSupp, hpSuppCipher, their allocation/free, derivation
requirements and validity branches from the current protection implementation.
Retain the actual HP context and correct cipher-specific mask generation.
Do not add a second implementation solely to keep the unused state alive.

The existing Ztls `aeadEncryptVS()` interface is an alternative future combined
implementation. Its default implementation still encrypts then supplements;
simply calling it does not prove faster AES/ChaCha processing. Adopting that
alternative would replace the separate HP implementation and needs cipher-vector
verification; it is not a prerequisite for deleting unused state now.

**Verification.** AES and ChaCha packet vectors, short-payload sample overlapping
the tag, long/short headers, key update and repeated protect/unprotect pass.
Context creation drops by the unused context per installed Tx state.

## TX10 — Build retained packet records once

**Evidence.** `recordTxPkt()` assembles a stack SentPkt by copying TxPktRefs;
`PktTxSpace::add(const SentPkt &)` then copies the full record into an allocated
queue node. Each STREAM frame carries a retained buffer reference. Packet/frame
constructors also initialize unrelated control/CID/reset-token fields.

**Repair.** Allocate the final retained node and initialize its packet/frame
fields there. Transfer ownership from packetization where possible; borrow refs
through synchronous filters/formatters that do not require ownership. If a
record must be staged before admission, move it once into the final node.
Delete duplicate construction paths after migrating tests.

Consolidate parallel `refs` and `streams` arrays into entries where that avoids
repeated assembly loops. Split recovery identity from kind-specific payload
using the existing discriminated-union facilities: STREAM carries its range;
CRYPTO its coordinates; controls only their required values. Share control
conversion helpers instead of retaining every variant's fields in every frame.
Do not remove a reference required for recovery lifetime or use raw buffers in
place of owned ranges.

On ACK retirement, the sent node is removed after its accounting/outstanding
updates. Move its frame references into the batch's required ACK updates at that
point instead of copying them and then destroying the originals. Keep these
updates alive through the existing deferred application/stream-reap work. This
removes reference churn without replacing the batch with reentrant per-frame
callbacks or weakening the aggregate ACK/ECN/congestion commit order.

**Verification.** Sent-frame identity/dedup, FIN/control ACK matching,
multi-frame packets, local refusal rollback, loss/PTO and reset pass. Named-heap
and reference accounting shows the removed temporary record copies. Preserve
raw frame-owner lifetime rules across stream retirement.

## TX11 — Keep CRYPTO epoch coordinates without a ZiIOBuf view object

**Evidence.** `sendCryptoFlights_()` allocates `CryptoFlight` for each nonempty
TLS epoch. CryptoFlight is a ZiIOBuf wrapper holding the TLS-output owner and
epoch skip/length; `CryptoStream::sent()` then stores another TxRange holding
that wrapper. No independent packet backing is needed for the view.

**Repair.** Let the CRYPTO retained-range descriptor contain the TLS-output
owner, backing offset, byte count and logical CRYPTO offset directly. Add that
range from the original output plus epoch coordinates. Remove CryptoFlight and
its allocation. Share coordinate helpers with STREAM TxRange where semantics
match; do not force different queue/lifetime policies into one inheritance tree.
All epoch descriptors can reference the same TLS output without mutating its
skip/length or requiring a separately reference-counted view object.

**Verification.** Multiple epochs sharing one TLS output, nonzero original
headroom, retained retransmission, unsent defer, reset and epoch retirement.
There is no CryptoFlight allocation and no payload copy. Preserve existing
epoch/reset release timing and public borrowed-input ownership acquisition.

## TX12 — Bound prefix scratch and avoid repeated CRYPTO range scans

**Evidence.** Fresh CRYPTO packetization creates `ZmScratch(..., BufSize, ...)`
inside every chunk iteration only to call `writeFramePrefix()`. That prefix is
one type byte plus two QUIC varints, at most 17 bytes. Retained CRYPTO ranges
are ordered by increasing logical offset, but `CryptoStream::txPayload()` scans
the array from its beginning for every lookup.

**Repair.** Use protocol-sized, uninitialized inline prefix scratch with a named
maximum derived from the frame format. Keep it alive through synchronous
protection. Select the starting retained range by ordered lookup and carry a
local cursor while gathering successive pieces; direct fresh output already
knows its owner/offset and needs no retained-range search. Do not introduce an
asynchronous borrowed-span capture or a persistent cursor that can survive reset.

**Verification.** Maximum-width offset/length varints; output crossing multiple
TLS-output ranges; gaps/invalid offsets; runtime reset. Verify identical frame
bytes and range identity with no packet-sized prefix scratch or rescan per
subrange. Small-range cases remain simple and allocation-free.

## TX13 — Construct coalesced datagrams in their final backing

**Evidence.** `holdInitialForCoalesce()` retains a protected Initial.
`sendHandshakeCoalesced()` first receives a separately allocated/protected
Handshake packet, then appends its bytes to the Initial when there is room.
That append copies the Handshake ciphertext and discards its temporary buffer.

**Repair.** Introduce a Tx-local datagram builder that allocates once and offers
a remaining writable slice to each packet protector. Write the Initial and
following Handshake directly at their final offsets. Keep individual packet
headers, packet numbers, ACK/recovery records and datagram submission distinct.
Finalize a recorded datagram once; do not expose an incomplete buffer to ZiTx.

Honor provider tailroom, active path UDP size, Initial minimum-datagram padding,
and actual protected lengths. If the second packet cannot fit, finalize the
first and use another datagram; do not shrink protocol fields or overwrite
padding/backing. Define refusal cleanup for every recorded packet in the builder
while keeping plaintext recoverable and packet numbers consumed.

**Verification.** Coalesced/noncoalesced handshake, capacity boundaries,
Initial padding, finite backing, application filters, rejection and reset.
Inspect recovery records for both packets after local refusal and packet loss.
Successful coalescing has one packet backing and no ciphertext append copy.

## TX14 — Admit application data and FIN together

**Evidence.** Client/server `send_()` submits data through `stream->send_()` or
writer flush. `sendAdmitted()` immediately calls `notifyTx()`/`flushTx_()` before
the enclosing link call invokes `fin()`, which notifies/flushes again. Off-owner
borrowed sends also post data admissions and a separate FIN continuation, then
post `queueTxFlush()`. This can packetize the last bytes before FIN is visible
and spend another protected packet on FIN-only output.

**Repair.** Add a shared producer-operation boundary carrying owned ranges plus
the final FIN intent. Install the ranges, mark FIN only after successful
admission, and notify once at operation completion. Off-owner callers still
acquire ownership synchronously or construct directly in retained storage;
transfer owned handles and FIN together. Avoid an intermediate byte array.
Retain ordinary writer streaming/flush behavior for callers that have not ended
their operation. Do not delay every individual write behind a timer.

**Verification.** One-buffer data+FIN can occupy one STREAM frame; FIN-only
still works. Cover multi-buffer output, partial/rejected admission, flow-stalled
output, reset between posts, queue credit and explicit flush errors. Preserve
HTTP final-command order and best-effort destructor flush semantics.

## TX15 — One pending continuation per ordinary work reason

**Evidence.** Client/server `queueTxFlush()` and `queueRetransmit()` post every
request. Several send paths already flush synchronously and then post another
flush; bounded full-batch and reentrancy paths can independently request more
turns. `consumeTxRange()` posts a producer callback for every consumed buffer
when the application overrides txDequeued_.

**Repair.** On the protocol Tx owner, keep epoch-fenced pending ordinary-flush
and recovery-service state. Reuse one continuation until it runs; clear pending
before service so genuinely new work can request the next turn. Preserve
recovery-before-fresh ordering and exceptional path destinations. Clear/cancel
pending state during reset without allowing an old callback to clear a new
epoch's pending work. Share this mechanism between client/server.

Eliminate demonstrably redundant trailing flush requests after TX14. Coalesce
producer callbacks only where their contract is level-triggered writable
notification; if counts matter, deliver the accumulated count. Do not silently
drop application-visible per-buffer completions. Keep callbacks after the
packetizer's flow/FIN/recovery commit point.

**Verification.** Repeated requests before one scheduler turn cause one service
callback. Work requested inside service is not lost. Cover reset/reuse, recovery
credit, flow stall, reentrant app hooks and cancellation/drain. No busy reposting
while waiting for credit, keys, backing failure or endpoint capacity.

## TX16 — Consolidate packetizers and remove test-only assembly state

**Evidence.** `flushCtlStreamsTx()`, `flushEarlyStreams()` and
`sendQueuedStreamPkt()` repeat STREAM selection, prefix/range assembly,
reference construction, flow charging and recovery-on-refusal.
`PktAssembly` increments control/stream counters, but production callers do not
read those counters; their getters are used by tests. It delegates actual byte
admission to PktBudget.

**Repair.** Extract one range/prefix/record/credit operation with explicit
ordinary/early-data eligibility and control/ACK policy. Keep 0-RTT restrictions
and per-path behavior explicit. Make the single-stream route use the same
operation, or delete it if it has no production caller after migration.
Remove PktAssembly and call budget admission directly, or retain only fields
that the resulting production algorithm actually uses. Update tests to check
emitted frames, budgets and recovery instead of preserving unused counters.

**Verification.** Mixed ACK/control/STREAM packets, multiple streams, early-data
restrictions, FIN-only, all failure/requeue paths, and exactly-once flow charging.
Preserve `commitTxRange` upper-layer customization and bounded scheduler turns.

## TX17 — Calculate STREAM fit before encoding once

**Evidence.** `StreamPktizer::writeRange()` starts with a payload bounded by
remaining bytes, then repeatedly encodes the prefix and decrements payloadLen
until prefix+payload fits. Stream ID/offset widths are unchanged in this loop;
only the encoded length width can change.

**Repair.** Calculate the fixed prefix cost and solve for payload length using
QUIC varint width classes, then emit the prefix once. Use the actual scratch
capacity for the prefix and the wire budget for prefix+payload. Apply flow and
stream credit before final encoding. Cache repeated budget/credit reads within
the operation, without carrying shared credit snapshots across callbacks.

**Verification.** Payload lengths on both sides of 63/64 and other relevant
varint transitions, wide stream IDs/offsets, FIN, zero remaining credit and
minimal scratch. Wire bytes and charged lengths agree; no bytewise prefix
rewrite loop remains.

## TX18 — Replace reservation membership scans safely

**Evidence.** `EndpointTxGate::consume()` in
[Zquic_.hh](zquic/src/Zquic_.hh) linearly scans m_reserved to prove that a token's
possibly stale wait pointer is still a live member before dereferencing it.
That safety proof is necessary; the scan is not.

**Repair.** Use a gate-owned stable reservation slot/index and serial in the
token. Provision bounded slot bookkeeping from the physical queue capacity at
setup, using the existing storage/heap facilities. Validate physical identity,
generation, slot bounds and serial against gate-owned state before obtaining
the current wait pointer. Intrusive wait lists can still supply fairness/order.
Reuse slots only with a changed serial; invalidate entries on consume/cancel.
Do not replace the scan with unchecked dereference of token.wait. Account for
the bounded bookkeeping footprint explicitly in the layout.

**Verification.** Consumed/cancelled tokens after request destruction and
address reuse, rebind, close/drain, stale serial, queue full, reservations at
capacity and cross-owner grant cancellation. Consumption performs indexed
validation rather than traversing other reservations.

## TX19 — Avoid stream lookup for connection controls

**Evidence.** `applyAckUpdateTx()` treats every control as stream-related and
looks up `ref.streamID`; global controls commonly carry zero. `ackTxFrame()` can
look up a stream again before switching to its control kind, and
`controlAckd()` performs another lookup for stream controls. A frame-owner raw
pointer also exists but can be stale after retirement.

**Repair.** Classify connection-wide versus stream-specific controls first.
Perform zero stream lookups for connection controls. Resolve a stream-specific
frame once through the Tx registry and pass that scoped validated handle to
ACK/control retirement helpers. Preserve the registry/generation lifetime proof;
do not dereference a historical owner pointer merely to save a lookup.

**Verification.** Global control ACK with stream zero absent/present, RESET and
STOP ACK, old packet after stream GC/reset, and callbacks that retire streams.
Connection controls do no stream-table work and stream controls resolve once.

## TX20 — Bound skipped work in owner turns

**Evidence.** The normal `flushCtlStreamsTx()` loop is bounded by scheduled
stream count and recorded frame count, but stale/no-longer-pending streams can
be removed without increasing frame count. Thus a turn can inspect the entire
scheduled set without emitting a frame. Output packet limits do not bound this
unproductive work. Early output already has a separate checked-stream limit,
but that limit is the initial queue count, not a fixed turn budget.

**Repair.** Count examined streams/control entries independently of emitted
frames and packets. Reuse a named owner-turn budget, yield after that bounded
work, and request one continuation only when locally runnable work remains.
Do not repost flow/congestion/key/capacity-blocked work. Preserve round-robin
position, reset generation and cleanup of skipped entries. Apply the same rule
to the consolidated packetizers from TX16.

**Verification.** A large set of scheduled-but-empty streams and stale controls
cannot consume an unbounded owner turn; a queued unrelated callback progresses.
Use deterministic visit/continuation assertions, not time sleeps or a required
profiling result. Functional packet/flow ordering remains unchanged.

## TX21 — Share protection and path-submission structure

**Evidence.** Initial/Handshake/0-RTT/short protectors repeat allocation,
capacity, metadata preparation, record/submission/refusal and ACK publication.
Only short output currently carries its particular send-depth/deferred-flush
scope. Client/server also duplicate send overloads, retransmission loops, flight
handoffs and queueTxFlush helpers. Path normal/probe/app variants repeat
anti-amplification reservation and qlog event bodies.

**Repair.** Factor the common Tx transaction in Link using narrow policies for
header/protector, key level, padding/probe rules and concrete endpoint adapter.
Factor shared client/server producer and recovery algorithms there as well.
Keep path accounting in one helper selecting active/candidate and ordinary/probe
allowance explicitly. Preserve application filter semantics: simulated local
loss may be accepted without physical output and must remain recoverable.

Make runtime fencing/reentrancy and failure finalization explicit parts of the
shared transaction. Preserve the current ordering wherever required; do not
merge packet recording with local completion or move protocol state to mx Tx.
Keep TLS setup, Retry, client early-data and server-specific acceptance policies
in their concrete owners. Pure qlog helpers must still execute only inside
ZquicLOG. Delete superseded wrappers instead of keeping compatibility forwarders.

**Verification.** Exercise every packet type through success, app drop,
allocation failure, direct refusal, posted later rejection, callback reset,
rebind and key retirement. Consolidation is justified by removing duplicate
algorithms; a claimed throughput gain is not needed to accept it.

## TX22 — Validate plaintext size once and delete tautological checks

**Evidence.** PktBuild/PlainVec already accumulates plaintext byte count.
`protect_()` recomputes it from every span; Initial protection computes it and
then InitialCrypto::encryptV() walks the vector again. In normal protection,
`n` is assigned `plainLen + tagLen` and immediately compared against that exact
expression, so its failure branch cannot report an encryption failure.

**Repair.** Pass the accumulated size through an internal validated protection
interface, preserving validation at externally callable span/vector boundaries.
Use it for capacity, long-header length and final length. Remove the fake
post-encryption failure test; propagate the actual primitive's documented error
contract rather than inventing a fallible return where its interface is void.
Retain required overflow/capacity validation for untrusted public callers.

**Verification.** Multi-span/empty-span vectors, overflow/undersized destination,
Initial tag length, and packet vectors. Runtime construction has one source of
length accounting and no redundant vector-size pass or tautological branch.

## TX23 — Remove obsolete surface and correct the Tx description

**Evidence.** TxBufAlloc_ is threaded through Stream/Link/client/server templates
but the writer allocates a hard-coded TxDataPQueue::Node. StreamTxBufAlloc's
nominal heap and the writer's actual heap therefore differ. TxUnackdRanges
retains a Node compatibility surface despite its value representation. Several
packetization helpers have only test consumers. `Pacer` is exercised by unit
tests, but a production-source search finds no runtime Pacer instance/calls;
the README/endpoint notes' claim that runtime pacing remains above ZiTx is not
established by the implementation.

**Repair.** After TX02/TX03/TX16/TX21, remove unused policy parameters, aliases,
adapters and duplicate public/protected helper routes; migrate all repository
dependents, examples and tests. Make the registered allocator the authoritative
storage policy, including size/heap identity. Preserve genuinely useful owned
and borrowed entry points, which have different lifetime contracts.

Correct documentation to describe actual admission/congestion/batching and
backend leases. Describe Pacer as a helper until integrated, or remove an unused
helper if it has no intended supported API. Do not label congestion-window
gating or a bounded burst as pacing. Correct docs/IO.md's obsolete saved-context
description to match ZiIOContext.hh in the owning Zi documentation change.

**Verification.** Repository-wide reference search plus dependent builds. No
compatibility shims for removed surfaces. Allocator telemetry agrees with the
documented actual allocation path; runtime scheduling claims have source owners.

## TX24 — Reuse interval-index nodes during updates

**Evidence.** After promotion, `TxUnackdRanges::addIndexed()` deletes overlapping
nodes and allocates a new Indexed::Node even when extending or merging an
existing range. `clearIndexed()` deletes affected nodes and re-adds surviving
fragments through addIndexed(), causing replacement allocations. These are real
retained index nodes, distinct from TX02's unnecessary wrapper nodes.

**Repair.** Retain one removed node as the merged result. If its key changes,
unlink, update the key/value and reinsert that same node. A fully covered
insertion with unchanged FIN state can return without rebuilding the range.
For removal, reuse an affected node for a surviving fragment; allocate another
only when a real split increases the required node count. Finish traversal and
release iterators before follow-on reinsertion. Preserve interval merging,
end/FIN semantics, counts/length, promotion and named heap ownership.

**Verification.** Promoted-state append, contained insert, bridge merge,
head/tail clipping, middle split, FIN and empty drain. The expected interval
sets match the value implementation. Pure extension/merge/clip requires no
replacement allocation; a genuine split allocates only the additional node.

## Additional opportunities with real tradeoffs

These are distinct from the direct repairs above. A benchmark gate here does
not delay removal of proven redundant work elsewhere.

1. **Builtin multi-datagram submission.** Linux currently issues one sendmsg per
   datagram; DPDK submits one mbuf per rte_eth_tx_burst. A bounded sendmmsg/DPDK
   burst adapter could reduce syscall/driver calls. It must preserve individual
   destination/ECN, accepted-prefix completion, EAGAIN, priority, physical
   identity and backing leases, and retain the common queue. Evaluate added
   staging/metadata and tail latency. Do not introduce UDP payload concatenation
   or generic GSO without a separate contract.
2. **Smaller physical drain turns and actual pacing.** A continuously writable
   builtin connection can drain its full 4096-packet queue in one turn; Zutcp's
   UDP sendNext also loops across successors. Add a shared bounded drain
   continuation if the required servicing latency needs it; never restore a
   continuation per datagram. Integrating Pacer would additionally change send
   timing and require protocol-owner timers. Select policy from latency and
   throughput requirements, preserving congestion-disabled behavior. Existing
   zquictxqueuetest servicing diagnostics are a useful characterization fixture.
3. **Tighter packet budgets.** TxStreamPktReserve conservatively subtracts 64
   bytes. Exact header/tag/prefix costs can fill more of the PMTU and reduce
   packet count, but add sizing work and interact with ACK/control piggybacking.
   Share exact costs with TX17/TX22 and compare useful bytes per packet and
   latency; do not weaken PMTU or anti-amplification checks.
4. **Initial protection backend consolidation.** Initial AES-GCM/HP currently
   uses a thread-specific OpenSSL context which is reset/reinitialized, while
   later spaces use retained Ztls contexts. A Tx-owned Initial protector could
   share the later path and retain expanded keys. It adds per-connection state
   and changes crypto backend costs; choose after comparing the supported
   implementations and retaining RFC vectors. The current thread-specific
   context is lazy, not a fresh EVP_CIPHER_CTX allocation per packet.
5. **Typed provider metadata lifetime.** Pool Tx allocations use a named-heap
   IOBufStub plus a provider slot. A typed metadata array indexed by slot could
   eliminate repeated metadata free-list operations, but commits metadata for
   the entire pool and couples allocator/object lifetime to slot leases. Keep
   the current named-heap reuse unless that memory/latency tradeoff is desired.
   Do not conflate this with TX01's plainly redundant second packet.
6. **Recovery index and descriptor compactness beyond TX04/TX10.** Outstanding
   ranges encode multiplicity of overlapping transmissions; unacknowledged
   intervals encode delivery obligations; retransmission dedup and retained-lost
   packets serve other purposes. They cannot all be merged into one set. A
   common interval implementation or tiny-inline outstanding representation can
   reduce code/storage, but must preserve counts, split/merge and partial ACK
   semantics. Establish the replacement algorithm before deleting indexes.
7. **Checksum offload.** Zutcp writeUDP reads payload for its software checksum.
   A backend with an explicit UDP checksum-offload contract could avoid this CPU
   pass. Current raw packet submission does not provide that metadata contract.
   Support depends on driver/backend capability and wire verification, especially
   IPv6; never disable UDP checksum calculation to remove the pass.
8. **Coarser publication refresh.** flushTx_, sendBudget_ and path submission
   can re-read ACK/path/credit publications within one batch. Cache only values
   proven invariant across that batch and decrement local budgets accurately.
   Longer caching can delay newly available credit or miss callback changes, so
   this is not justification to remove the existing publication fences or key/
   epoch checks. Keep ordinary ACK processing promptly serviceable.

## Implementation order and acceptance

1. Land TX02, TX05, TX06, TX07, TX09, TX12, TX19 and TX24 as small independent repairs.
   They remove demonstrated work and require no throughput benchmark approval.
2. Land TX03 and TX04 separately, then TX10/TX11. Establish ownership and heap
   identities before simplifying the APIs that currently conceal them.
3. Land TX08, TX14/TX15 and TX18 with their generation/cancellation regressions.
4. Land TX16/TX17, TX20/TX21 and TX22 after the ownership changes settle.
5. Implement TX01 at the Zutcp/Zi/backend boundary and TX13 in Zquic, preserving
   separate per-packet recovery and per-datagram submission contracts. These
   are independent of tuning batch sizes or enabling offloads.
6. Complete TX23 documentation/API cleanup in the owning changes. Evaluate the
   optional policy tradeoffs independently; do not bundle them into proven
   computation removals.

Use existing test targets wherever they exercise the required invariant:

| Area | Existing coverage to extend/run |
| --- | --- |
| Storage, provider geometry, release | ZquicBufferTest, ZquicLayoutTest, ZquicPressureTest |
| STREAM admission, views, FIN, reset, flow | ZquicStreamTest, ZquicFlowTest, ZquicStreamStateTest |
| ACK/loss/PTO/outstanding invariants | ZquicRecoveryTest, ZquicAckPublishTest, ZquicRttLossTest |
| Protection and key lifecycle | ZquicPacketProtectionTest, ZquicCryptoTest, ZquicHandshakeTest, ZquicTimerTest |
| Physical queue, rebind, capacity, leases | ZquicSockTest, ZquicQueueTest, zquictxqueuetest |
| Logger independence | ZquicLogTest plus held-logger backing-lifetime coverage |
| Complete connection and upper layer | ZquicRuntimeTest, ZquicLoopTest and affected Zhttp transport/HTTP final-command tests |
| Plugin no-copy submission | Zutcp UDP integration and AF_XDP/DPDK fixtures with backing-identity/lease assertions |

Rebuild changed libraries before dependents, using the repository's `-j8`
convention; top-level `make -j8` refreshes cross-module dependencies. Build test
targets before running their `make test`. Apply ASan/leak and Memcheck acceptance
as required by docs/BUILD.md. Release/qlog-elision verification uses z.config,
top-level clean, then top-level make -j8; do not claim release validation from a
partial rebuild or silently change the user's active configuration.

For direct computation removals, acceptance is the preserved behavioral
invariant plus evidence that the identified operation is gone (source,
allocation/reference counters or deterministic fixture observations). There is
no required percentage speedup, profiling run, or new benchmark project.
