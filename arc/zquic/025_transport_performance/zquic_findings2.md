# zquic static audit and repairs

Audit baseline: working tree on `main`, HEAD `6a1dbab73`, including staged
performance changes and the intentional framework reverts. This is a new audit;
`zquic_findings.md` is unchanged. Findings below describe the pre-repair source.

## Scope and method

Scope includes the 65 repository-owned C++ source/header files under
`zquic/src`, `zquic/test`, `zquic/itest`, and `zquic/example`, plus their build
inputs and module guidance. Category searches cover that inventory; ownership
and lifetime findings are based on tracing declarations, callers and teardown.
Search coverage is not a claim that every function is defect-free.

Guidance considered: `docs/AUDIT.md`, `GUIDELINES.md`, `CPP.md`, `STYLE.md`,
`FRAMEWORK.md`, `IO.md`, `BUILD.md`, `TESTING.md`, `DEPENDENCIES.md`,
`JSON_FIXTURES.md`, `ROSETTA.md`, and relevant sections of the API-equivalence
reference `Z_STL_BOOST_FOLLY_BDE_RUST.md`; also `zquic/GUIDELINES.md`.
The dependency, fixture and equivalence inventories are references rather than
additional blanket requirements to change unrelated facilities.

Explicit constraints override ordinary verification guidance: no builds,
compiler checks or tests; no changes to non-zquic modules; do not restore the
intentional framework reverts. Routine ACK handoffs must retain the requested
single atomic publication, without normal per-packet cross-owner posts.
Exceptional handshake, loss, migration, congestion wakeup and timer work may post.
Previous test results do not validate these repairs.

## Confirmed findings (repairs implemented; static review complete)

### F1 — telemetry traverses mutable protocol ownership from another thread

`ZquicLink.hh::allQueues()` walks both `m_linkRx.streams` and
`m_linkTx.txStreams`. Their `ZmHash` policy defaults to `ZmNoLock`.
`Zquic_.hh::Endpoint::allQueues()` copies the Rx-owned `cxn` and `rebindCxn`
smart pointers from the telemetry caller. Neither registry traversal nor acquiring
a reference from a concurrently replaced smart pointer is an unclean scalar read.
Stream reaping or endpoint promotion can invalidate the object being inspected.

Root cause: replacing framework queue registration with direct owner enumeration
lost lifetime protection. `IO.md` forbids off-owner protocol traversal; AUDIT's
unclean telemetry exception permits counters, not pointer lifetime races.
Repair must expose queue lifetimes without traversing protocol registries or
locking their mutation paths. The frozen framework must remain unchanged.

Repair implemented: `QueueCatalog` protects only telemetry membership and
borrowed queue lifetime. Dynamic stream/endpoint queues register at creation and
unregister before retirement; enumeration no longer traverses protocol hashes
or copies another owner's connection references. Counter reads remain unclean.
The local registry uses a shadow intrusive list and does not change frozen
framework queue APIs. Locking is confined to queue creation/retirement and
telemetry enumeration; ACK/data operations do not lock this registry.

### F2 — Tx packet construction reads Rx-owned handshake state

`ZquicLink.hh::initialKeys_()` returns Rx crypto storage to
`sendProtInitialPkt()`. `cid_()` returns Rx-owned Initial/local CIDs to Tx header
builders. `appendPendingAck()` reads the Rx transport parameters for the local
ACK-delay exponent. `linkInfo_()` also reads Rx CIDs from Tx qlog call sites.

Root cause: state that usually stays constant after setup was treated as
immutable across Retry/reset/teardown. It is mutable on Rx, and reset does not
synchronously stop Tx. Existing non-Initial protectors already use a Tx copy.
Repair: publish bounded setup metadata on existing owner handoffs and retain
Tx-owned Initial keys, packet-header CIDs and ACK encoding configuration.

Repair implemented: Tx retains Initial secret, CID/log identity, local/peer
transport parameters and application-key availability through setup handoffs.
The client retains its Initial token on Tx through the cold handshake handoff.
Tx packetization, migration policy and ACK encoding use these owner-local values.
Retry/reset/retirement paths clear the corresponding Tx state. Client PTO,
retransmission and flush paths use the Tx-owned active path address; migration
entry points leave omitted addresses for Tx to resolve from that path.

### F3 — public client connect overloads mutate Rx state before dispatch

`ZquicCliLink.hh::connect(Host, uint16_t[, ZiIP])` writes `m_cliRx.server`,
`port` and `remote` on the caller, then dispatches `connect()`.
Calling from the application thread races Rx connection setup/resolution.
Repair: capture owned host/address values and assign them on Rx before starting
the connection. This follows `IO.md`'s public dispatcher rule.

Repair implemented: the overload captures owned host/address metadata and
performs assignments and setup inside `rxInvoke`.

### F4 — remove cross-thread posts from normal ACK publication

`publishAckRx()` calls `serviceAckRx()`, which calls `requestAckTx()` when the
ordinary ACK threshold becomes due. Thus a successful ordinary atomic
publication still has a direct Rx-to-Tx scheduler path.
Repair: let outgoing Tx consume publications, and reserve wakeup posts for the
ACK timer when an obligation survives without outgoing traffic. Preserve
exceptional ACK processing and congestion-blocked sender wakeups.

Repair implemented: ordinary publication services the Rx timer without
calling `requestAckTx`; the timer's expiry path wakes Tx for a surviving ACK
obligation. Publication rings and exceptional wakeup handling remain in place.

The required normal-path mechanism is shared atomic publication, not scheduler
posting. Rx publishes coalesced receive-ACK metadata with one write to
`m_ackRing.producer.sequence`; ordinary incoming peer ACKs publish through
`m_peerAckRing.producer.sequence`. Tx publishes successful ACK-send completion
with one write to `m_ackCompletion[level].gen`; Rx consumes it locally.
The ordinary packet path must not add a cross-thread notification to these
publications. The retained posts are exceptional paths: setup/epoch changes,
fallback, timer expiry, or waking an explicitly parked congestion-blocked sender.
Static inspection confirmed these publication sites; no runtime verification
has been performed. “Normal ACK posting” is incorrect terminology for this work.

Follow-up inspection found an additional normal-path violation in
`consumeProtFrames`: the “isolated final ACK” shortcut posts whenever a pure ACK
covers the latest transmitted packet. That condition also holds for ordinary
request/response traffic; it does not establish an exceptional drain state.
The shortcut additionally requires a Tx atomic packet-number write on every
application-data send. Remove the shortcut and its `lastPN` publication.
Existing Tx recovery reservations already call `drainPeerAcksTx()` before
dispatching loss/PTO, so a quiescent sender still consumes a final publication
without a receive-triggered post. A busy sender consumes it during Tx service.
An idle sender's completion callbacks may consequently wait for its existing
recovery deadline; this is the tradeoff for removing that normal-path wakeup.

Repair implemented: removed the receive-side shortcut and the otherwise unused
`lastPN` atomic, including its per-send write and reset. `requestPeerAckTx()` is
now called only when the consumer has explicitly published `waiting`.

### F5 — exceptional ACK mailbox shares mutable protocol data under a lock

`AckPost` holds `AckSnapshot` and address data which Rx writes and Tx consumes
under `ZmPLock`. `resetAckPosts()` mutates the same mailbox on Rx. This is the
locking-around-cross-owner-state pattern forbidden by `IO.md`, even though the
ordinary ring path is separate. Repair must transfer an owned exceptional
snapshot with runtime identity, preserving stale-runtime rejection and ACK order.

Repair implemented: exceptional ACK work transfers a pooled `AckHandoff`
through an owning handle. Tx checks runtime identity and consumes the immutable
snapshot. The locked shared snapshot and its reset path are removed. Exceptional
posts no longer coalesce through that mailbox; this adds one pooled allocation
per exceptional handoff, not per ordinary published ACK. Queue telemetry uses
separate owner-local publication/consumption counters.

### F6 — endpoint gate iteration outlives traversal; close is unbounded

`EndpointTxGate::consume()` keeps its reservation iterator alive while deleting
the selected node and scheduling terminal delivery. `close()` walks all pending
requests in one mx Tx turn; the pending list is not bounded by the physical
datagram queue capacity. This violates AUDIT iterator lifetime and I/O liveness
rules. Repair: end traversal before mutation; drain cancellation in bounded
turns while keeping the existing completion barrier.

Repair implemented: reservation traversal ends before deletion. Gate
service/cancellation turns process at most `TurnBatch` (64) entries and post a
continuation if work remains. Completion waits for both queues and the queued
continuation to drain.

### F7 — qlog captures and emits stateless reset token bytes

`ZquicLog.hh::FrameEvt` and `ParamsEvt` contain reset tokens;
`ZquicLog.cc` serializes them as `stateless_reset_token`. Call sites copy actual
token bytes into asynchronous qlog work. Module guidance explicitly limits this
to reset-token presence and prohibits tokens/secrets in qlog captures.
Repair: retain only presence metadata and omit token bytes from serialization.

Repair implemented: qlog event storage and JSON serialization omit reset
bytes; existing presence metadata remains. Protocol frame encoding still retains
and sends the required token. The local qlog assertion now requires absence of
the secret field; it has not been executed.

### F8 — C++ and source organization violations outside the runtime path

Examples and multiple tests use anonymous namespaces; recent migration tests use
`[&]`; `ZquicRuntimeTest.cc` declares a `constexpr ZuCSpan`. Numerous integral
constants use `static constexpr` rather than enums. `InitialSecret`,
`InitialKeyMaterial`, and `CryptoFlight` place public data after methods.
These are direct CPP/STYLE/AUDIT findings, distinct from runtime failures.

Repair implemented for the listed occurrences: explicit lambda captures,
namespace-scope helpers, literal `ZuString` values, enum constants and exposed
data ordering. Nondependent ACK/crypto handoff, path, CID, timer, capacity and
publication records were moved outside the `Link` template. Links and streams
share the same pending-control record. The remaining named C++ enums were
converted to anonymous enums with integral aliases where a type is needed.
The subsequent structural review and dispositions are recorded in F21–F22.

Further confirmed dead code: `AckTracker` retains a dequeue callback and a no-op
`dequeueRx()` from its former queue-backed implementation, but never invokes the
callback. `Link` constructs and clears three such closures. Remove that unused
storage and setup; active CRYPTO dequeue callbacks are a separate mechanism.
Repair implemented: removed the unused ACK callback type, member, setter,
no-op target and Link initialization/clearing loops.

The recovery review found `SentPkt`'s exposed fields below its methods as well.
Move that field block before behavior, preserving member order and layout.
Repair implemented. A source-token search across all four C++ directories found
no overlength repository-owned identifiers: matches were external TLS names,
wire/log labels, hex fixtures and a residue filename.

The remaining stream publication/Rx/Tx storage, client/server storage and
endpoint publication/close storage declarations also have no template-parameter
dependency. Their placement inside CRTP classes duplicates type identities and
debug information. Move those records to `Zquic_`, preserving field order,
alignment and object ownership. Keep genuinely dependent configuration, registry
and connection-reference records in their templates; no extra storage or heap
allocation is needed.
Repair implemented for those records, including the nested diagnostic and Rx
node-boundary wrappers. The endpoint queue limit now has one namespace-scope
definition shared by its Tx storage and the existing endpoint constant. Stream
queue aliases preserve tabular member layout. These are declaration moves, with
no additional packet-path operation or allocated object.
The complete Link Tx storage is also nondependent: its stream registries use
the common intrusive stream base, while only the Rx registry uses the concrete
stream type. Move Tx storage and its queue aliases out of `Link` as well.
Repair implemented. A tab-expanded line-width inspection of all four C++ source
directories found 13 remaining lines over 98 columns; wrap those expressions
without changing their behavior.
All 13 were wrapped; a subsequent tab-expanded source inspection found no
remaining overlength lines in those directories. Declaration/style review
is recorded separately in F21–F22; line width alone does not establish it.

Final layout review found qlog aggregate commas stranded on separate lines,
and an overindented `tlsFailure` body. These are remnants of event-field
reorganization, not separate protocol operations. Join the separators to their
preceding field and restore the helper's normal member/body indentation; preserve
event fields, capture values and logger gating. Repair implemented.

### F9 — endpoint admission acquires an Rx-owned connection off-owner

`pktAllocTarget()` and Tx admission read/copy the Rx-owned physical connection
reference. Rebind replaces that reference. Root cause: a raw identity snapshot
and a lifetime-bearing reference were treated as interchangeable.

Repair implemented: publish physical identity, generation and maximum packet
size in one atomic value; enqueue mx Tx installation of its retained active
connection before publishing the identity. Posted admission is ordered behind
that installation. Direct mx Tx admission during a replacement may reject a
not-yet-installed identity; it never dereferences the published raw pointer. Tx compares the identity against its own active/probe references
and borrows the matched connection without per-packet reference-count churn.
The synthetic endpoint fixture supplies the local queue catalog interface.

### F10 — credit and key-retirement paths cross Rx/Tx ownership

Establishment wrote Tx connection credit on Rx; key-update retirement read Tx
RTT on Rx. MAX_STREAM_DATA and STOP_SENDING receipt inspected Tx stream flags.
Legacy credit helpers directly modified Tx state from receive handling.

Repair implemented: initialize connection credit in the existing Tx handoff;
calculate the key-retirement deadline on Tx; use the existing Rx closure mirror
for receipt checks and recheck terminal flags on Tx. Credit helpers dispatch
the actual mutation to Tx. These exceptional control paths may post.

### F11 — deferred debug logging retains unnecessary payload ownership

Client/server retransmission debug lambdas captured whole sent-frame references,
including retained packet data, to print scalar metadata. Timer logging captured
a borrowed character pointer. Root cause: logging capture lifetime was not
separated from protocol payload lifetime.

Repair implemented: capture stream ID, offset, length and FIN by value, and own
timer-name text with `ZeString`.

## Further findings

### F12 — fixture polling violates event-driven completion guidance

`ZquicRuntimeTest::waitUntil` sleeps and retries, including migration, ACK drain
and key-retirement checks. `ZquicInteropTest.hh` polls process completion and
startup readiness. The latter is shared by frozen dependent test fixtures, so it
cannot simply be deleted as unused. Existing semaphore-based semantic events
cover some, but not all, predicates. Replacing these waits requires durable
notifications for the actual state transitions and preservation of deadlines;
a semaphore used merely to delay repeated polling would not repair the defect.
Repair implemented: runtime waits now use fixture-owned stream, ACK-completion,
connection, migration, Rx-dispatch and peer-close events. Predicates retain their
failure deadlines; predicate queries cannot signal their own completion. The
server has a default no-op Rx discard callback so the stale-route regression
assertion can wait for an actual discard while preserving its sibling-delivery
assertion. No normal runtime ACK publication was changed by these fixture edits.

The Caddy fixture waits for the startup pingback used by Caddy's own launcher,
then checks the requested HTTP route once. Shutdown waits for child exit using a
`ZmThread`/`ZmSemaphore`, retaining the waitable PID until final reap to avoid a
kill/reap race. Source contract:
[Caddy startup implementation](https://github.com/caddyserver/caddy/blob/master/cmd/commandfuncs.go).
The descriptor wait blocks on readability with an absolute failure deadline;
it does not retry requests on a sleep interval. `sleepMS` remains exported
because frozen dependent fixtures still call it; there are no in-module calls.
The existing Windows unsupported-peer behavior is unchanged.

### F13 — Tx stream controls inspect Rx state; frame limit lacks publication

`Stream::controlStillValid(STOP_SENDING)` calls `resetReceived()` and
`rxComplete()` on Tx, traversing Rx-owned receive state. The off-thread stream
writer's `frameMax()` reads Tx-owned `txFrameMax`, which is initialized or
extended on Tx. Root cause: owner-only accessors were reused as shared protocol
state, rather than explicitly publishing the small values needed by readers.

Repair implemented: publish the monotonic Rx terminal bit on completion/reset,
including empty FIN and later delivery after an out-of-order FIN. Tx control
validation reads that publication. The initial nonzero Tx frame limit has its own
Tx-written atomic publication for off-thread writers. It adds one isolated cache
line per stream to keep Tx writes out of Rx's publication line. Ordinary receive
processing only checks owner-local state; it performs no added atomic write or
cross-thread post. Terminal publication occurs once per stream.

### F14 — final disconnect retains stream state across reconnect

`disconnected_0()` closes receive buffers but retains both stream registries,
the writable/credit lists, stream limits' opened counts, stream-ID ordinals and
closed-ID tombstones. `CliLink::connect_1()` reuses the link after its disconnect
continuation; neither it nor `resetLink_()` retires that state. Reusing a stream
ID can therefore find an old stream, and retained transmit ranges can survive
into a different connection. Externally retained, retired streams also lack a
terminal admission guard.

Root cause: runtime/crypto reset was treated as connection teardown, although
Retry uses the same reset entry point and must preserve the connection's stream
identity. Repair final disconnect on the owning shards, before its continuation:
detach Rx streams and closed-ID records, then retire Tx stream queues and
registries, reset stream counters, and only then notify completion. Bound the
number of streams processed per continuation, release registry iterators before
stream cleanup/callbacks, and make retired streams reject subsequent work.
Do not apply this cleanup to Retry's `resetLink_()`.

Repair implemented: final disconnect now drains the Rx stream registry and
closed-ID tombstones, then the Tx writable list, credit list, stream registry
and retained packet state, before the existing completion barrier. Stream and
tombstone walks yield after 64 entries; stopped multiplexers drain synchronously.
Retirement unregisters telemetry before releasing storage and marks each owner
half terminal. Old stream handles cannot enqueue sends/controls, re-enter the
writable list or return credit to a reused connection. Unfinished streams receive
one unsuccessful Tx completion. Queued ACK continuations stop on disconnect.
Per-stream buffer cleanup and recovery-container clearing still need the
separate liveness work below; the initial entry budget did not bound their work.

Follow-up: `resetPkts()` also omitted `txCryptoUnackd`. Those retained CRYPTO
ranges belong to the old packet-number spaces and must not survive reset or
reconnect. Include them in final Tx draining and runtime reset.
Repair implemented: runtime reset clears those queues; final disconnect drains
them under the Tx turn budget before performing the now-empty reset.

### F15 — reconnect does not restore cleared CRYPTO callbacks

`CliLink::closeEndpointDrained_()` clears the Rx CRYPTO delivery/dequeue callbacks
when the old link is closed. Those callbacks are installed only by constructors;
`connect_1()` and runtime reset do not restore them. A reused link can therefore
accept CRYPTO bytes without delivering them to TLS, or stop queued reassembly.
Repair: install both callbacks together on Rx after old-connection teardown and
runtime reset, before opening the new endpoint. Keep the destructor's callback
clearing and preserve Retry's existing callbacks.

Repair implemented: `initCryptoDelivery()` installs both CRYPTO callbacks;
`connect_1()` invokes it after reset and before endpoint initialization. Derived
client/server constructors retain their initial setup. No callback is installed
from an off-owner reconnect entry point.

### F16 — terminal container cleanup has unbounded inner work

`closeStreamsRx()`, each stream's receive-buffer cleanup, and packet/stream Tx
container clearing can walk arbitrarily many retained entries in an I/O turn.
Bounding the number of streams retired does not bound those inner loops.
The requirement is AUDIT's mixed-workload liveness rule. The repairs below bound
retired entries per owner turn; no measured latency claim is made for them.

Repair implemented: final Tx draining now charges the same turn budget for
writable-list entries, stream-owned queued/unacknowledged ranges, packet records,
retransmission entries and lost-packet records. Recovery draining updates its
outstanding-frame and recovery indexes before releasing each packet. Cleanup
continues on Tx and completes before disconnect's existing owner barrier.
Final Tx draining also budgets retained CRYPTO payloads and unacknowledged
CRYPTO ranges. Closing, discard and runtime-reset repairs are described below.

For final Rx draining, retain a detached batch in one pooled work object per
disconnect, so a stream with many receive fragments can yield without releasing
its last reference or completing teardown early. This is cold-path storage,
reused for successive batches; ordinary receive/ACK publication allocates none.
The batch contains stream references, not a reference back to its owning link.
Repair implemented: the detached batch now survives bounded Rx buffer draining;
stream callbacks see retirement before any continuation yields. Receive queue
advancement removes one buffer at a time. The completion continuation runs only
after all detached fragments and tombstones are retired. No added packet-path
allocation or normal ACK post is introduced.

Final disconnect also drains deferred peer ACKs under the shared Tx budget;
timer disarming no longer clears that queue synchronously. Runtime reset now
uses the same budgeted queue draining.
Further concerns identified here were synchronous close/reset clearing and hash
iteration scanning empty buckets outside the entry budget. Repeated disconnect
ordering is addressed separately by F17; subsequent repairs follow below.

Hash-drain repair: add Rx-owned shadow list links to the existing stream and
closed-ID hash nodes. Final draining can then take the list head directly rather
than repeatedly scanning empty hash buckets. This preserves constant-time hash
lookup and allocates no separate list nodes. Each retained object gains a pair
of list pointers (with platform/alignment padding); list maintenance occurs only
on registry insertion and retirement, not on ordinary packet/ACK processing.
Repair implemented: Rx publication, normal reaping and final draining maintain
both indexes; the shadow lists are removed before their owning hash references.

`closeStreamID()` also compacted an arbitrarily long contiguous tombstone prefix
in one Rx turn. Continue that deterministic compaction with the same turn budget,
coalescing pending work per stream-ID class and rejecting old-runtime callbacks.
Repair implemented; an interrupted runtime reset resumes any pending prefix
compaction under the new runtime identity.

For closing/draining connections, use the Rx registry's shadow-list cursor to
discard receive buffers under the same entry budget. Reaping must advance that
cursor before unlinking its node, and final disconnect must cancel the earlier
close cursor before detaching its own batches. Suppress queued delivery after
link closure. Runtime reset is not a connection-close operation: final reconnect
teardown has already emptied the registries, while Retry must preserve streams.
Repair implemented. Close callbacks use the runtime identity, and reaping updates
the cursor before unlinking a stream. Retry no longer enters connection-close
buffer cleanup through `resetLink_()`.

RESET_STREAM had a separate unbounded receive-buffer close. Its terminal state
and receive-credit retirement can be committed immediately; drain discarded
fragments under a budget and attempt stream reaping only after they are gone.
The continuation must stop on disconnect, retirement or runtime replacement.
Repair implemented: credit retirement precedes bounded discarded-buffer cleanup;
queued stream dequeue skips reset streams. Reaping follows completed cleanup.

Final disconnect, Rx close and runtime reset now budget owned entries.
This is not an absolute latency bound on framework allocators or
empty-container destruction, which remain frozen dependencies.

Reset ordering was traced through `CliLink::startHandshake`, `restartAfterRetry`,
`resetRuntimeState` and the Tx handoff in `Link::resetLink_`. Those callers queue
key/CID installation and CRYPTO output immediately after reset. Making only the
existing Tx clear loop yield would let that new-runtime work run before cleanup
finishes and then erase it. The remaining repair must preserve a setup completion
boundary, including credit published after the Rx reset boundary. The frozen
`ZmPQueue` explicitly deletes move construction/assignment, so detaching its
embedded packet/CRYPTO queues by a move is not an available repair.

Chosen reset repair: add a completion continuation to the existing reset entry
points. Invalidate the old runtime and keys immediately, drain old peer ACKs,
stream controls and packet/CRYPTO entries under the existing turn budget, then
resume client setup on Rx. Initial connection setup completes reset before
opening UDP; the subsequent handshake start does not reset a second time. Retry
chains its key installation and TLS output after reset completion. The unused
server reset helper can be removed. During cleanup, use the existing discarded
space gates and remove old Rx secrets rather than adding a normal-packet wakeup
or shared lock.

Credit publications after the Rx boundary must survive. Defer the credit scan
until cleanup completes, then consume its published sequence. Tag stream control
state with the Tx runtime: its first new-runtime mutation clears old controls,
and the bounded reset scan skips controls already updated for that runtime.
This adds one owner-local generation per stream and a check on control mutation,
not an ACK publication or packet handoff. Reset completion fixtures must wait for
the completion event rather than assume one or two Tx barriers finish the drain.

The same review found that Rx CRYPTO reset/discard still synchronously releases
all reassembly fragments, and final disconnect leaves them for a later reset or
destruction. Budget these fragments on Rx too. Queued CRYPTO dequeue callbacks
must carry their runtime and packet space and reject reset/discard/closure before
delivery; otherwise yielding cleanup can deliver old TLS bytes into a new runtime.
Complete reset only after both owners' retained fragments are gone.

Secret-retirement inspection exposed a related concrete defect:
`Crypto::discardSecret` returned early when the TLS installation counter flag
was false, although `deriveInitial`, `rxSecret` and `txSecret` can install actual
key material without setting that flag. Clear the owner-held key material
unconditionally and use actual traffic-secret validity when accounting for a
retired secret. A diagnostic flag must not decide whether reset erases keys.

Reset repair implemented and source-reviewed: both production client callers
resume setup from the reset completion continuation. Active packet-capacity
cancellation finishes before Tx cleanup; Rx cleanup follows Tx cleanup, with
runtime/disconnect guards on deferred work. Stream controls use an owner-local
runtime generation, and the deferred credit scan retains publications newer
than the Rx reset boundary. Queued CRYPTO delivery rejects retired spaces and
old runtimes. Reset fixtures now await completion explicitly; their updated
source includes a multi-batch control/credit case, but no fixtures were run.
The secret-retirement repair clears installed material independently of the
diagnostic flag. These posts belong to exceptional reset/discard/teardown;
normal ACK publication remains one atomic write without scheduler notification.

Tx closing/draining repair: share bounded writable-queue, peer-ACK and packet
draining, preserving the close deadline computed at initiation. A Tx serial and
runtime identity cancel superseded cleanup. Final disconnect invalidates these
continuations by entering Closed, then crosses an additional protocol-Tx queue
barrier before the multiplexer-Tx barrier and final Rx completion. This drains
already-queued cancelled work before a callback can release the link.
Repair implemented and source-reviewed. The stateless-reset completion also
checks its runtime identity on Rx before notifying the application.

Packet-space discard has the same unbounded packet/CRYPTO retirement issue.
The existing `txSpaceDiscarded` boundary already excludes that space from key
installation, ACK processing, packet admission, retransmission, PTO and loss
selection. Commit that boundary and release congestion credit immediately,
then retire the retained entries in bounded Tx continuations. Cancel stale
continuations on runtime replacement or disconnect, whose own drain takes over.
Keep the reported in-flight total exclusive of discarded spaces while physical
retirement is pending. Share entry-draining code with final disconnect.
Repair implemented. Source inspection traced the existing discard gates through
ACK processing, key installation, packet recording and recovery selection. The
new continuation allocates no separate work object and retains no link reference;
the disconnect owner barriers drain cancelled callbacks before releasing it.

### F17 — repeated disconnects can overtake a yielding stream drain

The client exposes repeated `disconnect`/`abort` continuations, and the endpoint
already collects concurrent disconnect callbacks. The new yielding Link drain
must do the same: a second drain cannot treat streams detached by the first as
already cleaned, reset stream counters, and complete a reconnect ahead of it.
Repair on Rx by collecting completion callbacks behind one active drain. After
the Tx/endpoint-owner barrier, detach the completed callback batch before invoking
it, so a callback that reconnects starts a distinct lifecycle. Budget callback
dispatch as well. This is a teardown-only callback queue with named pooled
storage and telemetry; it adds no normal ACK or packet handoff.

Repair implemented: requests join the Rx-owned completion queue before any
timer or packet-wait drain is posted. One pooled work object spans Rx cleanup,
Tx cleanup and the owner barrier. Only then is the callback queue detached and
the active-work pointer cleared. Callback dispatch uses the detached batch and
yields after 64 callbacks, so reconnects cannot replace the callbacks still being
completed. The new fixed queue is exposed through telemetry; the existing queue
inventory assertion was updated but not executed.

### F18 — stream capacity exhaustion can leave the connection open

`Stream::send()` and `send_()` reject a full admission queue through
`sendError()`. That helper disconnects only when an installed error callback
returns false. With no callback, or a callback returning true, the full connection
remains usable; the existing queue-limit fixture explicitly expects recovery
after a dequeue. This contradicts `IO.md`'s slow-receiver capacity rule.

Root cause: optional diagnostic callback policy controls a mandatory capacity
failure action. Give capacity exhaustion its own terminal error path: start link
disconnect regardless of the callback's return value, then report the error.
Capture the callback before teardown, which may release the stream. Keep ordinary
send rejection behavior separate. Update the existing fixture to cover absent,
true-returning and false-returning callbacks, and wait for teardown before
checking retirement. Do not execute it under the user's no-retest constraint.
Repair implemented. Only the overflow path copies the error callback before
starting disconnect; normal admission has no additional operation. The fixture
now expects permanent closure and checks all three callback policies.

### F19 — endpoint receive allocation reaches into another class's private state

`EndpointCxn::recv_0/recv_1` access `Endpoint_::m_config.rxBufAllocator` directly
through friendship. The configuration is stable and this is not an I/O race,
but it violates the explicit private-state rule in STYLE/AUDIT. Use a narrow
allocator accessor owned by `Endpoint_`; no extra reference, lock or copy is
needed.
Repair implemented: both receive sites use `rxPktAllocator()`.

### F20 — owner references in short-lived protocol handoffs

Flow-control updates, stream-credit completion and CID selection/release
handoffs capture `ZmRef<Impl>` despite already participating in Link's owner
drain. They are not lifetime-owning terminal operations. Rx closes ingress and
sets `disconnecting` before the Tx drain; final completion crosses both protocol
owners. These finite handoffs check that state and cannot reschedule work after
closure. Replace their link references with raw owner pointers; retain the
stream reference in credit completion because the stream can retire separately.
Terminal physical-disconnect and stateless-reset ownership are distinct and
remain retained.

Repair implemented for the six direct handoffs. Migration commit was traced
through `cancelPktWait_`, `finishProbe`, and `unbindEndpoint`: client teardown
retains its terminal link reference through physical endpoint drain, then crosses
application Rx and Tx before releasing it. The commit callback is covered by
those drains and now uses a raw link pointer too. The server/default commit
callback is synchronous. No packet or stream reference needed for payload
lifetime was removed.

### F21 — obsolete methods and standalone underscore names

The atomic-publication repairs left `Link::ackAckdRx_` and
`Link::notePeerPktTx_` with no callers. Their work is now performed by
`consumeAckSentRx` and `refreshPeerPktTx`, respectively. Keeping obsolete direct
mutation methods obscures the intended owner/publication boundary. Repository
source searches found only their definitions; remove them under AUDIT's dead
code rule.

Several standalone functions retain trailing underscores despite having no
wrapper or related public counterpart: the file-local crypto formatting/HMAC
utilities, test file-reading and configuration utilities, layout inspection,
and queue telemetry implementations. These names used the suffix as a generic
"internal" label, contrary to STYLE's wrapper relationship rule. Rename those
confirmed occurrences and their zquic callers. Preserve framework callback
spellings such as the `ZmPQTx` send/archive hooks and genuinely related
dispatcher/implementation names. Non-zquic definitions with similar spelling
are frozen and must remain unchanged.

The same naming pattern extends to owner-local credit/capacity/path utilities,
TLS callback adapters and private logger writers. A repository reference search
distinguishes owned call sites from frozen framework hooks: retain `sendBuf_`,
the `ZmPQTx` hooks and telemetry base callbacks. `txDequeued_` also remains the
existing callback contract overridden by the frozen QIR implementation. Rename
the remaining confirmed unwrapped utilities only within zquic. Related public
dispatchers and their implementation counterparts retain their suffixes.

Related CPP finding: client/server lifecycle and diagnostic methods and Hub's
`linkAdded_` merely forward to their base. Hoist those same-named base APIs with
`using` declarations. The CRYPTO dequeue forwarding method likewise needs no
adapter; its callers can use the inherited dequeue API directly. Stream dequeue
has retirement checks and remains a distinct implementation.

Repair implemented for the confirmed methods and utilities: declarations,
definitions, member references and zquic fixture callers use the updated names.
The two obsolete methods are removed, and the same-named base forwarders use
`using`. Frozen framework/QIR callback spellings are preserved. This does not
change owner dispatch, atomic ACK publication or packet processing. The final
suffix review retained framework/QIR hooks, `load_`/`store_`, TLS static-callback
adapters, packet-protection cores behind public long/short-header wrappers,
`retransmit_` behind `queueRetransmit`, and the related `Endpoint_`/`TxStream_`
implementation types. A name search alone does not establish an invalid API.

Final naming review confirms additional unwrapped recovery range utilities,
packet-update accumulators, the scheduler's entry conversion, and standalone
crypto/test utilities. Rename these without colliding with public data fields
such as `ackdFrames`. The byte-span utilities in seven fixture files duplicate
`Zquic::byteSpan`; remove the local copies and use that existing facility.
`handshakeDoneTx_` is an empty base method called explicitly once by the server,
so it cannot invoke an application override; remove that no-op and its call.
The associated CRYPTO fixture literals can construct `ZuBSpan` directly,
eliminating their unnecessary char-to-byte pointer casts.
Owner-local ACK commit, CID selection, congestion getters, token counters and
the owned endpoint-ready callback family also have no public wrapper requiring
the suffix. Rename those confirmed occurrences. Use `peerMaxAckDelay` for the
delay getter so it cannot be shadowed by the existing `maxAckDelay` local.
Keep the TLS object's `resetTLS`/`resetTLS_` wrapper pair; give the Link's separate
Rx adapter an owner-specific name. Frozen `disconnecting_` and `txDequeued_`
contracts remain unchanged.

The final suffix disposition also separates timer dispatch from ACK-delay
decoding: these were overloaded under `ackDelay_`, despite having unrelated
roles. Give the timer handlers and decoder plain role-specific names. Do the
same for the remaining queue counters, ACK predicate and logger worker loop.
The client token accessor can return its owner-local value directly instead of
forwarding through a second accessor; the server's token-extraction utility is
separate. These binding/name changes are implemented. Source review matched
the timer dispatcher to client/server handlers and fixture overrides, and a
repository source search found no frozen callers of the renamed methods. No
new timer work or dispatch path was introduced.

### F22 — exposed fixture storage follows behavior; structs hide private state

`EndpointDiag` and `StreamScheduleEntry` declare public fields after methods.
The same ordering
occurs in API, runtime, stream, loop, timer, socket and layout fixtures. Some
fixture/example `App` structs instead contain private `m_` state, and the
client example exposes `m_` members directly. These are explicit STYLE/AUDIT
class-shape violations; the earlier declaration repair did not cover them.

Move exposed field blocks ahead of behavior, preserving relative field order
and initialization. Types containing only encapsulated state should be classes
with a public API and trailing private data. Keep the stream fixture's directly
shared controls as struct data and expose its owned multiplexer consistently
under an unprefixed name. Give the client example a completion-wait operation
so its main function does not reach into private storage. These changes need
no packet-path work, additional storage or changes to frozen modules.

Repair implemented: public field blocks now precede behavior in the confirmed
types, with their relative member order retained. The encapsulated fixture and
example applications are classes, and the client example waits through its
public API. The stream fixture remains a data struct. The scheduler-entry and
endpoint-diagnostic changes preserve their member order and types. A duplicate
heap-ID friend declaration in the stream fixture was also removed. Source-only
review found no remaining instance in the declaration-order candidates above;
no layout or compiler test was run.

### F23 — reconnect resets Tx diagnostics from Rx

`Link::resetDiag()` assigns both `m_linkRx.rxDiag` and `m_linkTx.txDiag`.
Its production caller is `CliLink::connect_2`, running on Rx after runtime reset.
The unclean telemetry-read exception does not authorize writing another
owner's counters. The old helper treats reconnect's reset boundary as permission
to mutate both owners from one thread.

Split the reset into owner-specific operations. Clear Rx diagnostics from
`connect_2`; clear Tx diagnostics in `resetRuntimeState`'s existing Tx setup
handoff, before new endpoint/handshake output can be queued. Keep Retry's
existing diagnostic accumulation, since Retry does not call the full client
runtime reset. No new scheduler post or atomic operation is required.

Repair implemented: both resets assert their owner, and full client setup
invokes them on the corresponding existing owner turns. Retry retains its
diagnostic history. Source review only; no test was run.

### F24 — physical endpoint and protocol owners are conflated

The multiplexer Rx thread and application protocol Rx thread can differ (the
examples use multiplexer threads 1/2 and protocol threads 3/4). Endpoint storage
belongs to the multiplexer owner. `Endpoint::connected()` nevertheless reads
its plain Rx-owned readiness flag from the many client Tx send paths; protocol
Rx also reads physical endpoint addresses during handshake, close and preferred
address migration. Physical rebind/promotion can mutate those addresses on
multiplexer Rx while protocol Rx is using them. Calling both threads "Rx"
does not establish exclusive ownership.

Publish readiness as one atomic in the existing aligned endpoint-publication
storage. `connected()` and `listening()` represent the same UDP-ready state;
all existing lifecycle assignments agree, so they can share that publication.
Publish the physical target and readiness before dispatching initial receive
work. This adds an atomic readiness read at existing readiness checks and a
write at lifecycle transitions, with no additional per-packet post or ACK
publication. Do not lock mutable address storage: the address repair must carry
setup/promotion snapshots to protocol Rx and use protocol-owned path state on
Tx.

The same owner distinction affects `Server::addrValidationDiag`: its deferred
branch posts to multiplexer Rx while its direct branch recognizes protocol Rx.
Use the protocol dispatcher consistently for its callback.

Readiness and diagnostic-dispatch repairs are implemented. For addresses,
capture the physical local/remote tuple in the existing endpoint-ready callback
before dispatching to protocol Rx. Retain that tuple in client Rx storage so
Retry can reuse it after the base runtime reset. Extend the existing active-path
Rx handoff with the local address and a runtime guard; a default no-op CRTP
callback updates the client snapshot after promotion. Client Tx accessors use
the Tx-owned active path. This adds two fixed-size addresses per client and
bounded copies on setup/path changes, with no per-packet metadata copy or new
cross-owner post. Existing asynchronous path-info APIs remain available to
callers outside either protocol owner.
The server's public bound address likewise needs one protocol-Rx snapshot,
captured by endpoint-ready and installed before the started/listening callbacks.
This adds one fixed-size address per server; readiness still uses the endpoint's
shared publication.

Address repair implemented: client endpoint-ready captures the physical tuple
on multiplexer Rx, then installs it on protocol Rx before handshake setup.
Active-path publication now carries both addresses and rejects old runtimes;
the client updates its Rx snapshot there, while Tx accessors read its active
path. The server installs its captured local address before reporting startup.
Source inspection found no remaining `Endpoint::local()`/`remote()` reads from
the client/server protocol implementation and no plain endpoint readiness
fields. Direct endpoint fixture reads occur after their completion events;
they are not evidence of concurrent protocol-owner access. No fixtures were run.

## Items requiring contract-sensitive disposition

* `EndpointTxGate` disposition: retain it. It counts locally queued UDP
  datagrams/reservations, not peer acknowledgments or receiver flow credit.
  `Link::m_capacity.wait` permits one outstanding request per link; grants and
  cancellation use bounded asynchronous owner turns. A parked link does not
  block a scheduler thread, and unused grants are cancelled. Peer congestion
  and flow-credit state remain per link. Sustained producer overflow is handled
  by F18; packet-allocation failure already closes the affected link through
  `pktAllocFailed()`. This does not justify replacing protocol congestion
  control with shared-socket teardown.
* Timed semaphore waits are event-driven completion with a failure deadline;
  they are not equivalent to sleeping for successful completion. The polling
  waits in the runtime and interop fixtures were replaced under F12.
* Alignment concern closed by source inspection: the current frozen heap uses
  aligned allocation both for disabled heap IDs and pooled fallback allocation.
  No framework change is required. Runtime alignment has not been tested.

## Verification

The static audit and repairs for F1–F24 are complete. Final source review traced
normal ACK publication, owner-specific reset and endpoint metadata, timer
cancellation, bounded stream/CRYPTO/packet retirement, and callback completion
barriers. `git diff --check -- zquic` and the staged equivalent pass.

The final category inspection covered all 65 C++ source/header files. It found
no anonymous namespaces, default lambda captures, named C++ enums, constexpr
spans, small explicitly typed constexpr constants, raw malloc-family calls,
custom `operator new` definitions or lines exceeding 98 tab-expanded columns.
The three identifiers over 28 bytes are external picotls names. These searches
support the specific categories; the ownership conclusions also depend on the
call-path review described in the findings.

No build, compiler check or test has been run, as instructed. Template binding,
platform behavior and runtime results therefore remain unverified by execution;
old QIR results do not validate these edits. No performance measurement or
runtime-correctness claim is made. In particular, F4's idle final-ACK completion
may wait for an existing recovery deadline rather than posting immediately.

All audit edits are under `zquic` apart from this requested report. Existing
staged work and intentional framework reverts remain present; this audit does
not restore those reverts, change frozen modules, commit or push. The original
`zquic_findings.md` is unchanged. There is no unresolved confirmed finding from
this static review; that is not a claim that the module is defect-free.

## Final contract and category dispositions

| Category | Source evidence and disposition |
| --- | --- |
| Normal packet/ACK handoffs | `publishAckRx` and the ordinary branch of `processAckFrame` publish a single sequence; `ackSentTx` publishes one completion generation. `serviceAckRx` requests Tx only on expiry, and the peer-ACK wake is gated by the consumer's explicit wait. Tx admission and Rx delivery still use their own physical I/O owner; no reciprocal normal packet post was added. |
| Owner initialization and diagnostics | `initQueues_`/initial setup precede publication. The stopped disconnect branch accesses both owners only after scheduler shutdown. Runtime diagnostics reset through `resetDiagRx`/`resetDiagTx`. Telemetry reads scalar counters; `QueueCatalog` protects membership/lifetime, not protocol state. |
| Endpoint ownership | `publishTargetRx` publishes identity after queuing mx-Tx ownership; admission compares against its locally retained connection. Readiness is atomic. Client/server endpoint-ready callbacks capture addresses on mx Rx and transfer them to protocol Rx. `publishActivePathRx` rejects stale runtime generations before updating the client cache. |
| Reset, teardown and callbacks | `resetLink` waits for `resetTx` and bounded Rx CRYPTO draining before setup continuation. `beginDisconnectRx` cancels Rx ACK work, drains Tx timers/capacity, retires Rx then Tx queues, and crosses protocol/physical owner barriers before `completeDisconnectRx`. Callback batches are detached before invocation. A yielding drain retains its work, not a container iterator. |
| Storage, allocation and intrusion | Queue nodes and concrete work objects use named framework heaps. Empty heap IDs on inner intrusive nodes are not independent allocation sites: outer stream/link nodes or named I/O allocators supply the allocation. CRYPTO and handshake-fixture buffer nodes likewise use their named buffer allocator. Logger singleton allocation is the documented exception. No generic allocator shim was introduced. |
| Bounds and reclamation | Protocol constants bound packet spaces, frame ranges, key/CID metadata and publication slots. F16 budgets inner as well as outer terminal work. Normal retirement removes final objects deterministically; no timer-driven GC was added. `EndpointTxGate` retains its local admission contract described above. |
| Errors, logging and data movement | Public error callbacks retain `ZeException`; wire/crypto return codes keep their typed/protocol meaning. `ZeString` is used for owned log text. Debug/qlog captures contain bounded values, not owners, payload or secrets. Retained packet slices and direct packet protection remain intact; CRYPTO reassembly/key-trial copies have documented contracts. |
| Naming, API and layout | F8/F21/F22 repair owned declarations and uses. The final suffix list consists of related wrappers/cores and external callback contracts. Standard streams in examples/fixtures remain presentation facilities. Wire-representation and external C API casts remain where they are necessary. |
| Synchronization and fixtures | Production protocol code has no manually blocking completion wait. Fixture waits use completion events; the unused-in-zquic `sleepMS` helper remains because frozen zhttp fixture code calls it. No fixture was executed. |
| Modules and persistence | zquic adds no dynamically loaded component or persistent data store, so the dynamic-module factory/unload and persistence rules require no repair here. Existing build inputs and dependency boundaries are retained. |

## Current coverage ledger

| Guidance | Source evidence / disposition |
| --- | --- |
| `AUDIT.md` | Findings F1–F24 have implementation changes; F16 now includes bounded runtime reset and Rx CRYPTO retirement as well as final draining, Rx/Tx closing, packet-space discard and tombstone compaction. Final naming and owner review is complete. |
| `IO.md` | Normal ACK publication sites and exceptional posts traced; endpoint admission, handshake state, stream control validation and frame-limit publication repaired. Final disconnect now retires stream registries before reconnect; CRYPTO callbacks are restored on Rx. F23–F24 also distinguish protocol owners from multiplexer owners for diagnostics, readiness and endpoint addresses. Final owner/callback review is complete; see the dispositions above. |
| `CPP.md`, `STYLE.md` | Category searches across all C++ directories found no remaining anonymous `.cc` namespaces, default lambda captures, named enums, prohibited small constexpr variables, constexpr spans, overlength owned identifiers or lines over 98 columns. Additional nondependent storage types were moved out of templates, including Link Tx storage. F21–F22 repair confirmed standalone names, pure base forwarders, exposed-field ordering and class/struct ownership shape; suffix/API disposition is complete. |
| `FRAMEWORK.md` | Named heaps/intrusive ownership, timer lifecycle, error/event paths, telemetry lifetime and event waits reviewed on affected paths; final dispositions are recorded above. |
| `GUIDELINES.md` | Repairs retain sharding, in-place packet data and pooling. Added allocations are confined to exceptional ACK handoffs, disconnect callback storage and one pooled work batch per final disconnect; frame-limit publication costs one isolated cache line per stream. Rx registry draining adds two intrusive list pointers per stream/tombstone, without separate nodes; terminal retirement flags use existing owner storage. No measurement claim. |
| `BUILD.md`, `TESTING.md` | Build/test execution explicitly overridden by the user. Existing fixture coverage retained; kernel/QIR configuration in frozen modules untouched. |
| `JSON_FIXTURES.md` | No maintained JSON inputs added; qlog remains generated output in owned test residue. The explicitly requested findings Markdown is written despite the repository ignore rule. |
| `DEPENDENCIES.md`, `ROSETTA.md`, API-equivalence reference | Used as dependency/facility references. No new build dependency or frozen-module API requirement introduced. |
| `zquic/GUIDELINES.md` | qlog secret exclusion and packet/stream ownership applied; obsolete Initial-key cross-owner exception replaced with the repaired owner contract and explicit normal ACK atomic-publication rule. |

This ledger records completed static audit coverage, not runtime validation or
a guarantee that every function is defect-free.

## Subsequent rebuild and test validation

The user subsequently authorized rebuilding and testing zquic, then zhttp,
then the expanded QIR matrix. The existing Clang release configuration was
explicitly selected because frozen dependency binaries use that ABI; no frozen
library was rebuilt or edited. The earlier no-build statements describe the
static audit phase, not this later validation.

The first builds/tests exposed gaps in the static repairs, corrected as follows:

- Telemetry-node inheritance exposed `Node`/`data` through the queue wrapper and
  collided with storage APIs. `QueueInfo` now embeds the intrusive registry node
  and inherits only the telemetry interface, preserving allocation-free lifetime
  registration.
- Enum lengths caused narrowing in two byte-span constructors; those constructors
  now use the existing unsigned `length()` accessor.
- Bounded teardown called a nonexistent range-container `shift()`. The retained
  range container now supplies budgeted draining for inline and indexed storage;
  both callers use it. Existing PQueue tests now cover partial/zero budgets, FIN
  accounting, completion and reuse for both storage forms.
- Stream lifecycle helpers lacked access to protected Link methods. Stream
  friendship supplies that access without exposing protocol storage. The narrow
  physical endpoint allocator accessor was renamed to avoid colliding with the
  Hub accessor. A fixture now constructs its tuple explicitly for templated push.
- Fixtures bypassing TLS setup did not publish local/peer transport parameters to
  the new Tx copy. API and stream fixtures now install the same snapshots used by
  runtime setup. Closed-stream checks now commit RESET_STREAM before injecting
  late credit; GC checks occur before final teardown clears runtime tombstones.
  The original diagnostic assertions remain.
- Endpoint queue registration incorrectly depended on an optional telemetry hub,
  hiding queue pressure from hubless diagnostics. UDP registration now always
  occurs. Diagnostics select the published active generation; detached sockets
  leave external telemetry on mux Rx. Normal disconnect removal also runs on mux
  Rx through the existing continuation, avoiding competing Rx/Tx removals while
  retaining lifetime protection. Socket and integration assertions are unchanged.
- Two API fixture functions stopped never-started multiplexers, causing three
  bad-descriptor logs. Those unnecessary stop calls were removed; frozen `zi`
  remains unchanged.

Completed validation:

- zquic: full module build clean; 25 unit executables / 247 test groups pass;
  endpoint integration executable / 6 test groups pass.
- zhttp: full module build clean; 27 unit executables / 278 test groups pass;
  8 integration executables / 91 test groups pass; 5 local interoperability
  executables / 31 test groups, QIR script checks and 7 H2 peer checks pass.
- Expanded QIR: all 176 cells completed (22 cases, four peers, both roles),
  using the kernel stack. There were 94 passes, 78 unsupported cells and four
  raw failures, all diagnosed as peer defects below. No zquic defect was
  identified by QIR. Unsupported cells are not counted as passes.
- No benchmarks or performance measurements were run. Only zquic and zhttp
  were rebuilt; frozen dependencies and other modules were not rebuilt/retested.

| Server / client | Passed | Unsupported | Peer defects |
| --- | ---: | ---: | ---: |
| zquic / ngtcp2 | 13 | 9 | 0 |
| ngtcp2 / zquic | 13 | 9 | 0 |
| zquic / quiche | 11 | 10 | 1 |
| quiche / zquic | 10 | 10 | 2 |
| zquic / quic-go | 13 | 9 | 0 |
| quic-go / zquic | 12 | 10 | 0 |
| zquic / msquic | 12 | 10 | 0 |
| msquic / zquic | 10 | 11 | 1 |

The runner returned exit 1 because it reports the four raw peer failures.
The expanded coverage and raw classifications were retained without new waivers or
changes to make peer defects appear as passes. The current endpoint and its
source-tree Z shared libraries were staged together and verified before running.

Current-run peer defect diagnosis (these are not zquic failures):

- quiche client, multiplexing: 1,999 requests were attempted, but only 1,961
  streams sent FIN; exactly 1,961 responses completed. For example, stream 908
  sent only 17 bytes of a 29-byte request, without FIN. The server received those
  bytes; the client never sent the suffix. Disassembly of the actual peer image
  confirms that its HTTP/0.9 request driver ignores the accepted byte count from
  a successful stream send and advances to the next request. Partial writes are
  permitted. Connection, stream-data and stream-count credit were sufficient.
- quiche server, port rebinding: a permanent response hole at offsets
  [220768, 220839) was transmitted only to the old port, in packet numbers 262,
  373, 476 and 574. None reached the client or was acknowledged. After validating
  the new port, quiche received 1,086 further ACKs but never retransmitted the
  missing bytes there. Other response holes remained too.
- quiche server, address rebinding: the permanent response hole
  [305519, 317454), totaling 11,935 bytes, was sent in packets 490–522 only to the
  old address. Those packets never reached the client and were never
  acknowledged. The new path delivered the rest of the response through EOF;
  quiche received 1,163 ACK frames after observing that path but never
  retransmitted the missing bytes before idle timeout.
- msquic server, address rebinding: its single new-address PATH_CHALLENGE was
  lost before reaching zquic. Four challenges to the abandoned old address also
  never arrived. Msquic did not retry the new-address challenge, and abandoned
  the transfer despite receiving subsequent new-path ACKs. Neither capture
  contains CONNECTION_CLOSE, RESET_STREAM or STOP_SENDING; zquic received no
  challenge requiring a response. The peer's application subsequently logged
  `StreamSend` failure `0x1` (INVALID_STATE), a secondary attempt to send on its
  locally disabled stream. The exact image source implements silent local
  closure when validation timeouts remove the last path, and its interop
  application ignores canceled send completions. This explains a consistent
  local-close sequence; which internal timeout fired and why the new-address
  retry was omitted remain unproven without internal peer traces.

The two rebinding classifications follow current client/server packet captures
and qlogs, including correct ACK gaps and continued new-path traffic. The precise
internal per-path recovery mechanism is an inference, not an established source
revision diagnosis. The quiche image is pinned by digest
`sha256:8a83d170807e1c43b22637a10ea3172d7813a92040f148d69f87117eadaae6af`;
its exact Git revision is unavailable. No peer implementation was changed, and
no zquic workaround was added for these peer defects.

The msquic image is pinned to revision
`42376ae4b414ff80d8317aadb3e9e789400e7638`, digest
`sha256:d84972f0cf55e0427daeacd39e3c846f5b412ebdd7b9a36a7e696173472126c3`.
Its classification rests on observed missing path-validation recovery; the
internal silent-close sequence is explicitly an inference. No extra peer reruns
were performed merely to obtain a passing result.

Final staged and unstaged `git diff --check -- zquic` checks pass. Owned test
logs, packet captures, runtime staging and the temporary QIR image were removed
after diagnosis, as required by `REBUILD.md`; pre-existing artifacts and changes
were preserved. No commit or push was performed in this validation task.
