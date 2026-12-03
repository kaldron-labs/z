# Zutcp: user-mode TCP over AF_XDP

## Publication complete — 2026-11-14

The author's current endpoint is complete. Commit `fec7a2c4f5b2d8fe70e7e116340f995a9b7fed05` was pushed to
`origin/work`; `git ls-remote` verified that exact remote head. The tracked
worktree/index is clean. Stop implementation work here: performance tuning is
a separate future plan, as the author directed. Physical Ethernet acceptance
remains unverified; this is not a full physical Phase 8 certification.

Audit covered all 183 C++ files across Zi, Zpkt and Zutcp roles. Current validation:
Zi145 unit cases plus38 integration cases and residue helpers; Zpkt9 unit and7
privileged cases; Zutcp236 unit and108 native cases with zero skips;36 independent
Linux-peer cases. Optimized -O3 -DNDEBUG -pg closure has no sanitizer symbols,
15 short functional FIX rows passed, nine independent capture analyses passed,
and30 role profiling files were retained. No dependent libraries were rebuilt.
Only current source/docs/build inputs were committed; private plans, captures,
logs, build products and scratch reports remain outside the published commit.
Final evidence: review_context/zutcp-execution/phase8-current/guidelines-audit/.
Older active-work/no-commit/process instructions below are historical.


## Latest author steering — audit and publication

The author requested documentation, commit and push of Zutcp and Zpkt after
functional verification, then a stop before a separate performance-tuning plan.
The subsequent audit request explicitly adds **Zi** to the docs/AUDIT.md audit
and repair scope. This supersedes the earlier Zi source freeze only for these
authorized repairs. Zu/Zm/Zt/Ze/Zf remain frozen (486 baseline files unchanged;
32 authorized Zi deltas at the pre-sync checkpoint, zero unexpected deltas).
No potential dependent libraries are to be rebuilt for this work. Ztls/Ztcp are
optional consumers, not Zutcp dependencies.

Current audit repairs are applied in the actual workspace: typed I/O/formatting,
ZiFile, async value-owned logging, concrete NHeaps, declaration/naming/layout
repairs, and Zi's event-driven local Tx sync join with a saved-context guard.
Root is performing scoped validation; no commit/push has happened yet. Current
ASan configuration was regenerated with z.config -c and exact config comparison
passed. Separate optimized/profiling closures need refreshing after the audit;
all pre-audit timing/profile source hashes remain historical observations.
Physical Ethernet acceptance remains unverified; do not claim full physical
Phase 8 acceptance or a performance advantage from veth fixtures.

Latest evidence: review_context/zutcp-execution/phase8-current/guidelines-audit/.
All older live-process, no-commit-request and Zi-frozen statements below are
historical and superseded by this steering where they conflict.


* **Author:** hrogers-kaldron
* **Status:** Phases 1–7 complete; Phase 8 active: final TCP wire and interoperability
* **Date:** 2026-11-14
* **Predecessor:** [Concepts brief](concepts_brief.md)

## Current scope and next action

The author's current freeze applies to every remaining phase: **zu, zm, zt, ze,
zf and zi are frozen at their current source state**. Do not change their source,
APIs, tests, documentation or build inputs as part of Zutcp work. Necessary
rebuilds and existing tests may reuse that frozen source. Historical checkpoint
descriptions below do not authorize further lower-layer changes. Follow the
agreed plan; do not turn improvement opportunities into new requirements.

The frozen baseline includes the reverted Zm scheduler extension. Zutcp uses the
existing Zm::now() clock and mx add() timer API. ZiConnection exposes the author's
requested inline rxUp()/txUp() accessors returning ZmAtomic<unsigned> references,
in place of rxDown()/txDown(). These flags are intentionally mutable shared,
contended atomics and may be updated from any thread. Prefer the corresponding
Rx/Tx thread when otherwise convenient; they are not thread-owned fields.
Zutcp uses those accessors alongside existing context completion.

Phase 1 is a stripping and transport-wiring conversion of the working Zquic
implementation. Preserve its protocol behavior except for removing TLS and the
carriage changes required to replace UDP with direct IP through Zpkt. Do not
redesign recovery, packetization, congestion control or flow control in this
phase. Consolidate Stream into Connection as already directed; there is one
connection byte path and no separate Stream owner or API.

The work is: copy/rename, remove TLS/crypto, replace UDP with IP/Zpkt, consolidate
the connection names/owners, then test the resulting protocol. The current
source has these structural changes. The retained unit suite and native
client/server regression pair now pass using the reused ASan build. Phase 1 is
complete under this boundary. Phase 2 integration now passes the exit checks below;
Phase 3 byte-sequence conversion/recovery and Phase 4 receive windows,
establishment and lifecycle are complete. Phase 5 SACK/DSACK, scaling and
timestamps/PAWS is complete. Phase 6 RACK-TLP and TCP congestion signaling are complete. Phase 7 Fast Open is complete through the intermediate envelope. Phase 8 now
completes the standard TCP wire and independent-peer acceptance.

The live path is mx Rx/Tx -> Zutcp/Stack -> Zpkt -> NIC. Keep Zpkt thin and Zi-free:
named interface/optional mask/pools/Rx callback, preallocated UMEM, allocate/free/
send, rx/wake, internal configured spinning followed by epoll/eventfd. Zutcp
supplies Zi buffer providers to mx; it never requests its own transport storage
from ZiMultiplex::allocator. Accepted native output detaches submitted Zi metadata;
caller and kernel backing lifetimes remain independent. There is no Tx-completed
callback and no retained Zi object solely for DMA completion.

Keep the agreed TCP-aligned IP carriage: protocol 6, base header, endpoint ports
and checksum. Retain the intermediate plaintext Initial/response/ACK exchange,
bootstrap CIDs, packet numbers, ACK ranges and the copied transport algorithms.
This is not full TCP sequence/state/window interoperability yet. Zutcp depends
on Zi and Zpkt and their dependency closure, with no transport TLS dependency.

## Current Phase 8 checkpoint — 2026-11-14

Phases 1–7 are complete. Phase 7 passes 26 unit programs / 319 cases and nine
scoped native/Zpkt programs / 115 cases with ASan/LSan. All 112 completed wire
sets are hash-verified; builds are warning-free and all 518 frozen inputs match.
See [Phase 7 results](../../review_context/zutcp-execution/phase7-current/full-final/results.json)
and [exit evidence](../../review_context/zutcp-execution/phase7-current/full-final/phase7-exit.md).

The pair preserves application-owned Fast Open eligibility, same-Stack cookie
continuity, exact early/fallback delivery and original backing under setup loss.
Phase 8 replaces the remaining Initial/frame/CID/PN representations with standard
TCP, retaining the accepted byte/recovery/ownership algorithms. It then verifies
both kernel peer roles and the selected native/application scenarios. Do not
build/test Ztcp/Ztls adapters until Zutcp is a complete TCP implementation; do
not build potential dependents beyond the explicitly selected Phase 8 fixtures.

Current Phase 8 evidence and outstanding requirements are tracked in the
[acceptance ledger](../../review_context/zutcp-execution/phase8-current/acceptance-ledger.md).
The prior-source functional checkpoint passes23 programs /236 unit cases,
nine native/Zpkt programs /117 cases and36/36 Linux interoperability cases.
The selected optional Ztcp/Ztls profiles then passed8/8. The required concurrent
FIX benchmark subsequently exposed a Core receive-continuation bug. Its reviewed
repair passes236 unit cases,12 repeated four-flow bursts and all96 functional
FIX profiles; full native/Linux revalidation is in progress. Prior checkpoints
do not establish acceptance of the repaired source. Release profiling,
optimization, comparable before/after measurements and physical-peer evidence
remain outstanding; Phase8 is not complete.

## Scope correction

The earlier execution work turned native covering retransmission, path-cap
resegmentation, queued-buffer migration, CQ waiter scheduling and extensive
pressure/fairness/observation work into additional Phase 1 gates. That was scope
drift. The new covering/resegmentation paths and CQ waiter machinery are
removed; recovery and packetization use the pre-extension implementation.
Keep the direct native first-send integration and the verified backing-lifetime
fixes required by the Zpkt handoff. No new control-pressure or first-Initial
retry feature is being implemented as part of this correction.

The [scope-correction checkpoint](../../review_context/zutcp-execution/phase1-scope-current/results.json)
records the actual diff and test result. The corrected src and top-level default
builds pass without warnings. Reused Clang/debug/ASan with leak detection passes
23 unit programs / 171 cases and eight privileged packet programs / 21 cases,
without skips. The six native pair scenarios cover both IP families, exact
7200-byte request/echo, setup-flight loss and duplication with clean process drain.
Source/dependency checks confirm the removed transport machinery and ownership
boundaries below.
The [prior execution plan](../../review_context/zutcp-execution/phase1-scope-current/prior-plan.md)
and its checkpoints are historical evidence, not additional Phase 1 requirements.

## Phase 1 exit

* No TLS/protection/CRYPTO transport machinery or Ztls dependency.
* No UDP endpoint/envelope or kernel UDP fallback; live traffic uses IP/Zpkt.
* Connection owns the surviving byte, recovery and lifecycle state; no separate
  Link/Stream transport owner, stream IDs, registries or factories.
* Retained unit regressions pass, including connection data, ACK/loss recovery,
  flow/congestion state, codec and ownership tests.
* Native client/server exchange exact application bytes over IPv4 and IPv6,
  including the existing setup-loss and duplication scenarios, and drain cleanly
  under ASan/LSan. Add a case only to demonstrate a conversion regression or
  restore coverage lost during stripping.

MxPlugin application connection mapping was completed in Phase 2: CliCxn for connect,
SrvCxn for accept, common Connection::mxCxn and mxCxn->plugin(cxn). Callbacks
navigate those pointers directly without a hash/tree association lookup. Keep
packet-ingress demultiplexing separate from that callback association.
TCP protocol conversion remains in the later ordered slices below. Broader
resource-pressure, fairness, lifecycle-race, observation, hardware and performance
matrices are separate subsequent work, not new Phase 1 exit gates. This current
scope takes precedence over older Phase 1 hardening wording in the detailed plan.

## Phase 2 connection integration — complete

Use the same intermediate protocol and preserve the now-passing Phase 1 pair.
The roles are CliCxn/SrvCxn, with matching headers and callers and no old
role aliases. The existing Connection owner has ZiConnection *mxCxn, initialized
to nullptr for native connections. See the
[connection-naming checkpoint](../../review_context/zutcp-execution/mx-connection-current/results.json).

Connection now delivers queued ordered bytes to the current ZiRxContext through
mxCxn. An unarmed context retains queued data. Each delivery re-reads the current
stub, preserves partial framing bytes, retires accepted byte credit once and
updates Zi receive counts. Reentrant receive notifications defer through the
existing mx Rx queue with the connection generation. Exclusive registered
backing transfers into the supplied stub without changing its allocator, type
or application owner; shared backing uses generic heap growth/copy. Physical
return remains independent of byte-credit retirement. No embedded attachment
allocator or extra backing reference count is added to receive nodes.

The [receive-context checkpoint](../../review_context/zutcp-execution/mx-rx-current/results.json)
passes the warning-free reused Clang/debug/ASan build, 23 unit programs / 176
cases and eight privileged packet programs / 21 cases. Its tests cover exclusive
transfer, heap replacement, shared-packet copy, queued ordered delivery, partial
framing, context replacement and deferred reentry. The native protocol pair
continues to pass; no protocol algorithm changed.

Stack now creates the existing CliCxn/SrvCxn roles for Zi connect/accept. Each
publishes its common Connection pointer through plugin(cxn), with mxCxn pointing
back to the Zi connection, before observer/application callbacks. Connect keeps
its explicit local IP and port. ZiCxnInfo carries native tuples/MPS and an invalid
socket; the integration creates no placeholder kernel socket. Plugin-owned apps
adopt the already configured Stack and its lower-level allocator directly.

Receive uses plugin() to navigate directly to the native role; close/disconnect
enter on Zi Tx and post owner-directed Rx work. Native endpoint/protocol drain
precedes Zi Tx-context cleanup and Rx notification. Both association pointers are
cleared before disconnected(). Stopping accepts preserves established connections;
final endpoint release waits for those connections to retire. Plugin stop cancels
pending setup and drains active connections before closing Zpkt. Its private apps
keep the existing mx Rx/Tx continuations available during mx stopping, until the
plugin drain completes. No connection-association hash/tree or wrapper owner is
introduced; the intrusive lists retain cold native app/connection ownership.

The [live mapping checkpoint](../../review_context/zutcp-execution/mx-live-current/results.json)
passes the reused warning-free Clang/debug/ASan build, 23 unit programs / 176
cases and nine privileged packet programs / 25 cases, without skips. Four new
IPv4/IPv6 cases cover connect/accept pointer publication, explicit local ports,
receive-hook dispatch, close, stopped accepts with a live accepted connection,
active plugin stop and cancellation of a pending connect. The six native protocol
pair scenarios remain unchanged and pass.

Stack::send now navigates plugin() directly to the same native connection and
services its current ZiTxContext on Tx. Local admission reports a positive result
in length and updates Zi progress counters once; the completion callback controls
offset advancement. A full native queue preserves the next context, and existing
Tx dequeue credit resumes it. Same-owner reentry defers through the existing Tx
queue. Zero-byte completion does not add progress counts.

Registered application buffers use the existing retained-range node's PacketBuf
base as a borrowed wire view. It adds no separate per-packet allocation or source
copy. Application Tx geometry now reserves the same intermediate protocol prefix
as native writers. Partial input offsets keep stable payload coordinates. Queued
storage retains the application metadata until raw acceptance; accepted first send
detaches both the wire view and original metadata. Recovery retires its caller
lease through the original allocator; kernel retirement at CQ remains independent.
There is no pool lookup or Tx-completed backend callback. Recovery and packetization algorithms
remain the inherited implementation.

The [Tx-context checkpoint](../../review_context/zutcp-execution/mx-tx-current/results.json)
passes the warning-free reused Clang/debug/ASan build, 23 unit programs / 177 cases
and nine privileged packet programs / 25 cases, without skips. The four mapped
IPv4/IPv6 cases now exchange exact application bytes in both directions, including
nonzero offsets and traffic after stopListening(). One-slot Tx pools prove that
metadata is detached/destroyed while caller/kernel backing remains held, before
CQ processing. The new queue unit case checks replacement/reentry, blocked-context
resumption, cursor ownership and zero-byte counts. The original native protocol
pair scenarios continue to pass.

Zi owner-state publication, watch/unwatch and enumeration are implemented. Zi's
plugin interface now initializes its association pointer and supplies Rx/Tx-owned
down-state hooks, so `up()` and contexts reflect teardown before notification.
Observation links are embedded in the existing native connection base. Connection
enumeration retains Zi owners; queue enumeration captures telemetry values under
the registration lock, then invokes callers outside the lock. The live test closes
the connection and stops its listener inside a queue observer, then reads both
snapshots safely. These cold operations add no association lookup to I/O callbacks.

The existing Ztcp client/server API now exchanges an exact 4096-byte request and
echo over Zpkt in IPv4 and IPv6, with application Rx/Tx threads separate from the
network owners. Both sides verify the plugin association and absence of a kernel
socket; peer close and shutdown drain cleanly. This exposed one inherited timer
bug: peer draining tested a `ZuTime` for zero instead of its null sentinel, leaving
the close timer unarmed. The single sentinel check is corrected; no recovery,
congestion or packetization redesign accompanies it.

The [state/application checkpoint](../../review_context/zutcp-execution/mx-state-current/results.json)
records the evidence. The affected src and integration builds are warning-free;
the final privileged suite passes ten programs / 27 cases, with no skips. The final
Zutcp unit rerun passes 23 programs / 177 cases; Zi's 144 and Ztcp's six unit cases
also pass. The full dependent ASan default build passes without warnings.
Rapid repeated Mx startup uses
the existing fixture-only bounded retirement wait for AF_XDP EBUSY.

The [TLS/application checkpoint](../../review_context/zutcp-execution/mx-tls-current/results.json)
closes Phase 2. The shared application driver runs Ztcp and Ztls over both the
Zutcp plugin and the kernel backend, in IPv4 and IPv6. Each case verifies an exact
4096-byte request/echo and clean shutdown. The TLS cases use an explicit ephemeral
CA, validate the negotiated version/ALPN and exercise the existing packet-output
and incremental receive APIs. The native cases assert a plugin association and
no kernel socket; the equivalent kernel cases assert a real socket and no plugin.
Application callbacks run on the configured application Rx owner, independently of
the mx I/O owners. Default Tx factory count forwarding is checked before start;
the existing Stack fixture covers explicit counts, different geometries and
separate control backing. TLS is linked only into its test executable.

The warning-free reused Clang/debug/ASan default build passes. The full privileged
suite passes 11 programs / 33 cases, without skips. Production sources are unchanged
from the preceding state/application checkpoint, whose 177 Zutcp unit cases and
Zi/Ztcp unit checks remain valid. Ztcp, Ztls, Zi, Zpkt, recovery and packetization
were not modified for this application-fixture checkpoint.

Phase 2 exit evidence combines that application checkpoint with the existing
[mapped connection/state tests](../../review_context/zutcp-execution/mx-state-current/results.json),
[Tx-context tests](../../review_context/zutcp-execution/mx-tx-current/results.json) and
[Stack provider/lifecycle tests](../../../zutcp/itest/zutcpstacktest.cc). These cover direct
association navigation, owner-affined callbacks and timers, local send results,
metadata/backing lifetime separation, asynchronous start/stop, count forwarding,
queue telemetry keys/counts, observation and shutdown with an observer attached.
The checkpoint records the requirement-to-evidence mapping.

## Phase 3 byte acknowledgment and recovery — complete

The existing `PktTxSpace` now has cumulative byte retirement
through `ackBytesBatch()`. A byte-ordered shadow-tree hook is embedded in the existing
sent-packet node, with no additional allocation or reference count. Bounded batch
continuations select only the affected byte prefix; packet-number ordering does
not determine which DATA bytes are acknowledged. Partial ACK updates retain the
original covering packet/frame coordinates and storage. Bootstrap, pure control
and empty DATA history remain outside byte retirement. Legacy packet-ACK cleanup,
discard, rejection, lost-history trimming and reset unlink the embedded index.

The [initial byte-history checkpoint](../../review_context/zutcp-execution/byte-ack-current/results.json)
records the initial history-only implementation. The
[live byte-ACK checkpoint](../../review_context/zutcp-execution/byte-wire-current/results.json)
now records a warning-free reused ASan build, 23 unit programs / 181 cases and
11 packet programs / 33 cases, without skips. AppData ACKs carry the contiguous
accepted receive frontier in the intermediate envelope. Tx validates that frontier
against successfully submitted bytes and uses it to retire DATA history; packet
ACK ranges retain bootstrap/control bookkeeping but cannot retire DATA. Partial
ACKs preserve the original backing and report only newly acknowledged bytes.

ACK-eliciting input is acknowledged immediately; duplicate pure ACKs do not cause
ACK loops. Byte-flight RTT samples use no peer ACK-delay subtraction and have a
conservative retransmission ambiguity fence. The final acceptance checkpoint
below verifies RTO and Karn behavior directly. The mapped live fixture verifies that both one-slot producer pools
return their backing after acknowledgment and independently completed NIC use,
then send a second exact exchange while the connections remain open.

The [DATA RTO checkpoint](../../review_context/zutcp-execution/data-rto-current/results.json)
records the warning-free reused ASan build, 23 unit programs / 184 cases and
11 packet programs / 35 cases, without skips. DATA history is excluded from the
packet-number/time-threshold recovery index and control PTO selection. Its own
connection-owned RTO timer uses accepted sends and cumulative ACK progress:
new DATA does not postpone the oldest flight, partial progress restarts the timer,
full acknowledgment disarms it, and expiry doubles the timeout within the configured
bounds. HubParams forwards initialRto/minRto/maxRto/rtoGranularity with the adopted
1 s / 200 ms / 60 s / 1 ms defaults. Invalid bounds fail before provider setup.

Expiry reclaims the transmissions covering the oldest unacknowledged byte through
bounded history continuations, then submits one retained retransmission. The
congestion window returns to one segment; repeated timeout of the same covering
range preserves ssthresh. ACK receipt restarts RTO before bounded ACK processing
yields, and older continuations cannot overwrite a newer timer restart. Bootstrap
and pure-control recovery retain their existing packet-based path. Timer teardown
includes the new RTO in cancellation, deletion and owner draining.

The native pair now tests IPv4/IPv6 loss specifically of large established DATA
packets while excluding Initial and small ACK/control packets from the fault band.
Both directions recover and exchange the exact 7200-byte request and echo. Unit
checks cover injected-time deadline boundaries, backoff cap, partial progress,
reset, repeated transmissions, control/DATA recovery separation, configuration
forwarding and actual RTO timer firing/cancellation/disconnect.

The scheduler extension introduced during Phase 3 was scope creep and is
reverted at the author's direction. Zutcp reuses Zquic's existing Zm::now() time
base and mx add() timer API. Do not modify ZmScheduler or add a replacement
clock/wait facility to this port. The prior
[clock checkpoint](../../review_context/zutcp-execution/scheduler-clock-current/results.json)
is historical, superseded evidence; it is not a dependency or acceptance gate.
The [revert checkpoint](review_context/zutcp-execution/zm-revert-current/results.json)
records restoration of the four changed Zm files and removal of their Zutcp
call sites. Other in-progress Zutcp changes are preserved, not extended by this
correction. Future work must follow the agreed plan and keep frozen lower layers
unchanged; an improvement opportunity is not a new requirement.

At the author's direction, ZiConnection rxDown/txDown helpers are replaced by
inline rxUp()/txUp() accessors returning mutable ZmAtomic<unsigned> references.
These are intentionally shared/contended atomics, not thread-owned fields;
plugins may set or clear them from any thread. Prefer the corresponding Rx/Tx
thread when otherwise convenient. Zutcp clears them alongside context completion
at its existing shutdown sites. Its own protocol state remains authoritative,
and the direct plugin-pointer association is retained.

Registered DATA recovery now retains the originating raw pool directly in the
existing TxBacking node. IOBufAllocator::provider() exposes the provider already
owned by IOBufPluginAllocator; it returns null for builtin allocators. Resolve that
association once when retaining a producer buffer. No pool scan, packet search,
allocator-template cast, per-buffer allocation or registry is added. This bounded
Zi accessor is the only additional lower-layer change for covering retransmission;
Zpkt remains unchanged.

Registered retransmission selects the complete original packet when any of its
sequence space remains unacknowledged. It preserves the original payload address
and covering range across partial ACKs. Resubmission reconciles CQ if necessary
and checks the retained pool's writable() state before changing headers. Busy
backing refuses submission without replacement allocation or mutation. Accepted
resubmission retains the same caller lease and detaches the temporary wire view.
Payload and an attached FIN both gate final backing return. Large piggyback ACKs
remain pending for control output instead of splitting the retained packet. The
existing Stack CQ retry timer uses the existing mx add() timer API.

The reused ASan unit suite passes 23 programs / 188 cases. New registered recovery
cases check exact payload addresses, no fallback allocation, header immutability
while NIC use is simulated outstanding, full covering selection after an unaligned
cumulative ACK, sequential resubmission and final once-only allocation return.
The DATA-plus-FIN case also retransmits the original payload when only FIN remains
unacknowledged. These deterministic cases do not simulate a NIC; live native and
mapped regression checks remain required.

The [registered recovery checkpoint](../../review_context/zutcp-execution/tx-provider-current/results.json)
records 23 unit programs / 188 cases and 11 privileged packet programs / 37 cases,
all passing without skips. The raw Stack fixture verifies exact payload-address
reuse with no packet allocation. Separate mapped IPv4/IPv6 DATA-loss children
verify middle-bridge drop witnesses in both directions, exact delivery, return of
one-slot producer pools and another live exchange using those slots. Their child
TAP output is parsed as well as their exit status. Native loss and the unchanged
Ztcp/Ztls application fixtures also pass. The batched repository default rebuild
has completed successfully without warnings. Refreshed regression
runs pass 22 Zi programs / 144 cases, 3 Ztcp programs / 6 cases and 5 selected Ztls
I/O programs / 29 cases. These direct prove runs launched no compilation jobs.
The copied clipping/repacketization fixtures for unregistered test storage are not
a production transport mode or evidence for registered covering retransmission.

The [captured recovery experiments](../../review_context/zutcp-execution/recovery-wire-current/results.json)
add six passing runtime cases using the existing ASan native binaries, with no
compilation input changed during the ongoing build. IPv4 and IPv6 netem runs
produce actual DATA reordering in both directions. Captured first-seen request
positions include 1072, 3216, 5360 and 6432 before position 0 arrives; every decoded
slice matches the expected byte stream. Separate established byte-ACK loss runs
retain drop witnesses and show the same original offset-0 / 1072-byte packet
payload sent four times, at approximately 200 ms, 400 ms and 800 ms retry intervals.
A successful final cumulative ACK follows. Both runs compare the complete 7200-byte
request / 7206-byte echo, and captures report no kernel capture drops.

The two live partial-ACK cases inject a valid cumulative frontier of 536 bytes
about 150 ms after the first 1072-byte request packet. The peer PING is acknowledged,
and the first retransmission occurs about 200 ms after that partial ACK instead
of at the original deadline. Captures show offset 0 / length 1072 with identical
payload, including the acknowledged edge bytes. Later retries retain exponential
backoff, the final cumulative ACK succeeds, and application delivery remains exact.
The runtime recipe, injected ACK details, offline decoder and packet captures are
retained with the checkpoint. No compilation input was changed during these runs.

The [final Phase 3 acceptance checkpoint](../../review_context/zutcp-execution/recovery-acceptance-current/results.json)
closes these remaining gates. All six captured fault scenarios are permanent named
IPv4/IPv6 regressions in the normal native pair fixture. They assert exact byte
coverage, actual reordering, identical covering retransmission, backoff, and
partial-progress timer restart. The controlled Connection RTT case proves Karn
sample exclusion after retransmission, resumed sampling on fresh DATA, and no
peer ACK-delay subtraction. Busy-NIC header immutability and attached-FIN backing
retention remain covered by deterministic registered-buffer tests and complemented
by live Stack/CQ and one-slot mapped recovery fixtures.

The final reused Clang/debug/ASan runs pass 23 unit programs / 190 cases and
11 privileged packet programs / 43 cases, without skips or sanitizer reports.
The complete dependent default build and final top-level refresh pass. Zi's
22 programs / 144 cases, Ztcp's 3 programs / 6 cases and the selected Ztls I/O
5 programs / 29 cases pass in the combined dependency checkpoint. Production
Zutcp still depends only on Zi/Zpkt and their closure. A final admission correction
rejects heap or foreign-mx Tx backing before retaining a native send, enforcing
the already agreed pool-only path without copying or detaching rejected storage.
The final requirement-to-evidence audit is retained with the checkpoint. Linux
is runtime-validated; Windows remains SDK syntax-checked only.

## Current: Phase 4 flow control and connection lifecycle

Reuse the existing Connection receive-credit, completion, reset and setup paths.
Port absolute receive credit to advertised byte windows, reopening and zero-window
persist; adapt FIN/half-close/reset sequence effects and establishment toward
SYN/SYN-ACK/ACK semantics within the existing intermediate envelope. Replace CID
reliance with endpoint demultiplexing where appropriate. Keep both native roles
and Zi callbacks working throughout, preserving direct association pointers,
owner affinity, original backing and phase 3 recovery. The ordered Phase 4 slice
below defines its working result and exit tests; options, RACK/TLP and final TCP
wire conversion remain in their subsequent slices.

The first Phase 4 change makes the existing intermediate blocked-window record
request a current receive-edge advertisement. The response does not retire bytes
or grant credit; repeated probes coalesce, and a sender that missed a reopening
update can recover it. The controlled connection regression covers a closed
window, application consumption, a dropped reopening update and repeated probes.
The [receive-side checkpoint](../../review_context/zutcp-execution/window-persist-current/results.json)
passes 23 unit programs / 191 cases and 11 privileged packet programs / 43 cases,
with warning-free affected and top-level builds. Sender persist now has its own
Tx-owned timer: initial max(current RTO, one second), exponential
backoff capped at 60 seconds, and independent cancellation/drain. Probes use the
existing intermediate blocked-edge record and reserved control backing without
reliable packet-history or congestion-flight ownership. Repeated closed-window
responses preserve the schedule; usable credit cancels it and makes pending DATA
ready immediately. Window-response/update handoffs carry the connection generation.

The [persist checkpoint](../../review_context/zutcp-execution/persist-timer-current/results.json)
records passing validation of deadline/backoff, refusal, unchanged congestion/flight,
reopening, reset, stale window work and actual scheduler firing/cancellation.
Credit exhaustion arms persist for both batch and single-packet sends; the latter
remains armed for queued bytes after the transmitted prefix is acknowledged.
Reused Clang/debug/ASan passes 23 unit programs / 194 cases and 11 privileged
packet programs / 43 cases without skips. Affected and top-level builds pass
without warnings. The following live window checkpoint now covers native stalls
and ordinary reopening; advertised-window conversion and TCP lifecycle remain
Phase 4 work.
The [Phase 4 source map](../../review_context/zutcp-execution/window-persist-current/phase4-map.json)
records the existing mechanisms to adapt and the remaining slice requirements.

The [live window checkpoint](../../review_context/zutcp-execution/window-live-current/results.json)
adds named IPv4/IPv6 mapped cases using the existing native endpoints and direct
Zi associations. StackConfig now forwards maxData to the mapped application owners;
its default remains 16 MiB. Each direction exhausts a configured 1024-byte window
while its receive context is unarmed. The first packet is byte-ACKed and its
one-slot Tx backing returns; the next locally admitted packet retains metadata
and backing while waiting for credit. After a 3.3-second pause, arming receive
consumes the first packet and resumes the queued packet without another send.
Both original slots then return and connection/plugin teardown drains cleanly.

Middle-bridge captures independently verify exact 2048-byte coverage per direction,
actual probes near one and three seconds, replies preserving the closed edge,
and reopening to edge 2048. Measured probe spacing is 2.0001–2.0003 seconds and
queued DATA follows the opening advertisement in 120–148 microseconds in these
software-veth runs. These are fixture observations, not hardware performance
claims. Captures have no kernel drops. The full reused ASan run passes 23 unit
programs / 194 cases and 11 packet programs / 45 cases; affected and top-level
builds pass without warnings. Captures, decoded evidence and exact source hashes
are retained with the checkpoint.

The [same-instance restart checkpoint](../../review_context/zutcp-execution/window-restart-current/results.json)
closes the cached active-open settings finding. Once full connection retirement is
complete, the stopped mapping owner finalizes/releases its private active-open
app. The next start therefore initializes it from current Stack configuration.
This adds no packet-path work or provider replacement. The IPv4/IPv6 regression
reuses the same mx, Stack and registered allocators for two complete lifetimes,
changing the initial receive window from 1024 to 512 bytes. Both incarnations
must fill the new limit, retain the next packet, exchange persist probes, reopen,
return original one-slot backing and drain callbacks/observers. Captures separate
the intermediate destination IDs and verify exact bytes and timer behavior in
each incarnation. They do not claim final TCP closed-tuple history behavior.

The reused Clang/debug/ASan unit suite passes 23 programs / 194 cases and the
packet suite passes 11 programs / 47 cases. Affected and top-level default builds
pass without warnings. The full packet run includes one existing bounded AF_XDP
retirement retry (two startup attempts); it has no skips or sanitizer reports.
The checkpoint retains both incarnation captures and source/log hashes.

The native TCP header now carries connection-owned sequence, cumulative byte ACK,
FIN and receive-window values. Ingress passes that bounded header snapshot to the
connection; generation-bound Rx snapshots publish local ACK/window state to Tx.
Modulo-32-bit window freshness prevents older segments from replacing a newer
advertisement, and window shrink preserves already-sent byte accounting. Producer
notification follows bounded ACK retirement and backing return.

Native packet ACK ranges now serve bootstrap/control bookkeeping only. Extended
byte-ACK, MaxData and DataBlocked records no longer carry live byte delivery or
credit. The configured maxData default remains 16 MiB; the unscaled native profile
caps the effective initial receive limit at 65535 bytes until Phase 5 scaling.
A responsive zero window pauses DATA RTO without a congestion loss response.
Persist remains armed for queued or outstanding bytes, and fresh window replies
restart progress. Its current intermediate PING uses SEQ one behind the send
frontier; final TCP wire conversion remains later work.

Focused IPv4/IPv6 captures verify that dropping the first reopening ACK on both
bridge ports recovers through later persist probes near seven seconds, fresh
opening responses and queued DATA. Recovery fixtures now select TCP header ACKs
and delay every reverse DATA/FIN segment, including small final segments whose
headers also acknowledge bytes. The earlier large-packet-only delay let those
ACKs escape and caused four recovery assertions to fail; correcting the fault
preserves the existing backoff and covering-retransmission assertions.

The [TCP header/window checkpoint](../../review_context/zutcp-execution/tcp-window-current/results.json)
passes the reused Clang/debug/ASan unit suite (23 programs / 195 cases) and native
packet suite (11 programs / 49 cases), without skips or sanitizer reports.
Affected and top-level default builds pass without warnings. Two startup attempts
hit the existing AF_XDP retirement EBUSY condition and pass on their bounded
second attempt. Focused captures retain ACK-loss backoff near 0.2/0.4/0.8 seconds,
partial ACK 536 with RTO restarting about 0.2 seconds after progress, and original
covering-packet identity. Lower-layer source hashes remain unchanged.

Native DATA now clips duplicate prefixes and bytes beyond the current receive
edge before reassembly and retention. Wholly duplicate, future or zero-window
DATA requests a current ACK without allocating a receive slice or failing the
frame-policy check. FIN is accepted only when its sequence position falls within
the window. Controlled parser/reassembly tests verify exact delivery and original
payload addresses after trimming both edges, including a prefix across sequence
wrap. This covers DATA admission; whole-segment sequence gating before applying
peer ACK/window fields remains part of the connection conversion.

Live validation also exposed an application-lifetime error during mapped stop:
association retirement could delete the private client application while a late
endpoint-close continuation still held its connection. Native client object
retirement now follows the complete derived/base destructor chain through a
Tx-to-Rx drain before allowing application finalization. Existing stop-active
tests issue duplicate close requests and retain their once-only Zi notification
and observer-drain assertions. This adds cold close bookkeeping only.

The [receive-window and teardown checkpoint](../../review_context/zutcp-execution/rx-window-current/results.json)
passes 23 unit programs / 196 cases and 11 privileged packet programs / 49 cases
using the reused Clang/debug/ASan build. Affected and top-level default builds
pass without warnings. The initial ASan failure and its symbolized stack are
retained alongside the repaired run; the accepted full run has no sanitizer
reports or skips. Three existing AF_XDP retirement EBUSY attempts recover through
their bounded second startup attempts.
Two additional mapped-suite runs each pass all 12 cases without sanitizer reports,
including duplicate close/stop and same-instance window reconfiguration.

Instance connection admission now uses maxCxns (default 1024) and
maxPendingCxns (default 128), with the pending cap a subset of the total cap.
Both HubParams and stopped StackConfig reject zero limits or a pending cap above
the total cap. Rx reserves both charges before constructing native active or
passive connections. Establishment releases only the pending charge; complete
native object retirement releases the total charge after its Tx-to-Rx destructor
drain. Listener lifetime also covers its outstanding server objects. Backing-only
application/DMA references remain independent of those connection charges.

The Rx-owned/stopped CxnAdmission snapshot exposes the configured limits, total,
pending and refusal-attempt counts. Focused IPv4/IPv6 cases separately exhaust
total and pending active-open capacity, require once-only failure without a new
native owner, and verify zero charges after established close and cancelled
setup. Same-instance window restart also changes maxCxns from two to one and
checks the active snapshot. The following checkpoint adds excess passive-open
and multiple-listener acceptance. Separate closing-state telemetry remains with
the remaining lifecycle conversion.

The [connection admission checkpoint](../../review_context/zutcp-execution/cxn-admission-current/results.json)
passes the reused Clang/debug/ASan unit suite (23 programs / 196 cases), focused
mapped/Stack checks (2 programs / 15 cases) and final native packet suite
(11 programs / 51 cases), with no skips or sanitizer reports. Affected and
top-level default builds pass without warnings. No frozen lower-layer source or
production dependency changes are part of this checkpoint.

The [passive admission checkpoint](../../review_context/zutcp-execution/passive-admission-current/results.json)
adds IPv4/IPv6 total- and pending-cap cases. With one established connection and
maxCxns=1, a second listener refuses a valid new Initial; a listener sharing its
instance with an outbound connection also refuses it. With maxCxns=3 and
maxPendingCxns=1, one active handshake occupies pending capacity on each mixed-role
instance and passive opens are refused despite spare total capacity. Each refusal
increments the instance counter once, adds no native connection charge or
application notification, and leaves established byte transfer working.

The fixture transmits each extra Initial before an established DATA marker on
the same queue. After receiving the marker, a cold route-worker barrier orders
asynchronous Initial setup completion before checking admission snapshots. No
fixed delay, counter polling or production test hook is added. Stop cancels both
pending active opens exactly once, returns total/pending counts to zero and
preserves once-only observer/connection retirement.

Focused mapped tests pass 18 cases and the final reused ASan packet suite passes
11 programs / 55 cases without skips or sanitizer reports. The root default build
passes without warnings. Production sources match the preceding checkpoint;
the unchanged 23-program / 196-case unit result is reused. This closes the mapped
factory's passive saturation acceptance gap without changing packet layout,
buffer ownership, dependencies or the remaining TCP lifecycle requirements.

The [connect deadline checkpoint](../../review_context/zutcp-execution/connect-timeout-current/results.json)
adds the adopted positive connectTimeout setting (default 30 seconds) to HubParams
and stopped StackConfig. Tx arms a separate deadline on its first
Starting-to-Handshaking transition. Retransmission and repeated handshake state do
not restart it. Establishment, close and reset cancel it through the existing
timer inventory; stale callbacks recheck the current deadline and Rx generation.
This bounds native handshaking; preceding DNS/route work remains separate cold
setup. Active expiry fails transiently and aborts; passive expiry retires its
unaccepted connection without publishing an application acceptance.

Mapped setup-failure notification now follows complete connection destruction
and admission release. The existing destructor drain releases total/pending
charges, invokes the saved failure callback, then checks stop completion. This
permits an immediate retry from that callback with maxCxns=1 and preserves
once-only cancellation notification before stop returns. No additional packet
allocation, owner registry or dependency is introduced.

Controlled-clock checks cover arming, early/duplicate callbacks, once-only expiry,
reset/new generation and cancellation of the scheduler node on establishment.
IPv4/IPv6 live cases expire an unanswered passive setup, then an active setup;
the failure callback observes zero charges and immediately establishes a new
connection against the same one-slot limits. Both directions exchange exact bytes
and stop with zero charges. The initial unit run exposed a fixture that destroyed
an unclosed handshaking object; it now closes and drains before destruction.

Reused Clang/debug/ASan passes 23 unit programs / 197 cases, focused mapped/Stack
checks (2 programs / 21 cases), and the full packet suite (11 programs / 57 cases),
without skips or sanitizer reports. Affected and top-level default builds pass
without warnings. This checkpoint leaves the independent application and close
deadlines for the following Phase 4 work.

The [user deadline checkpoint](../../review_context/zutcp-execution/user-timeout-current/results.json)
implements userTimeout in HubParams and stopped StackConfig: default 120 seconds,
with explicit zero disabling it. Unset, negative and malformed durations are
rejected before publication. A Tx-owned timer bounds continuously
pending DATA/FIN, including admitted data queued behind a zero receive window.
Partial cumulative byte ACK progress restarts the interval. New sends,
retransmission, packet-range/duplicate ACKs, persist probes and NIC retirement
do not extend it. Full acknowledgment cancels the episode; later data starts a
fresh one. Close, reset and teardown use the existing timer cancellation/drain.

Expiry closes Tx protocol work and posts a generation-checked Rx abort through
the existing client/server owner teardown. Original backing remains independently
retained until its actual owners and kernel retire it; no packet copying, source
replacement, Zpkt API change or dependency is introduced. This is application
policy expiry in the intermediate protocol, not a claim of final TCP RST or
half-close behavior.

Controlled-clock tests cover partial progress, old/duplicate callbacks, new
sends/retransmission, packet-range/duplicate ACKs, persist, queued zero-credit
data, DATA/FIN quiescence, fresh episodes and explicit disabling. IPv4/IPv6 live
tests establish against a zero-window peer, admit one original registered buffer,
then observe sender expiry while both packet services remain running and the
disabled peer remains connected. Stopping drains all connection charges and
returns the original unsent slot with once-only notifications.

Reused Clang/debug/ASan passes 23 unit programs / 198 cases, focused mapped/Stack
checks (2 programs / 23 cases), and the full packet suite (11 programs / 59 cases),
without skips or sanitizer reports. Affected and top-level default builds pass
without warnings. The 19 frozen lower source hashes and production dependency
closure remain unchanged. The following slice adds the native close-policy core;
the remaining sequence/lifecycle conversion stays in Phase 4.

The [native close deadline checkpoint](../../review_context/zutcp-execution/close-deadline-current/results.json)
adds positive closeDrainTimeout (default 30 seconds) and finWaitTimeout (default
60 seconds) to HubParams and stopped StackConfig. The native FIN path now tracks
Tx-owned CLOSE-WAIT, FIN-WAIT-1, FIN-WAIT-2, CLOSING, LAST-ACK, TIME-WAIT and
completed passive close separately from the inherited connection-close record.
Local FIN intent starts an absolute drain deadline, including data still queued
behind zero credit. FIN acknowledgment cancels it and starts the independent
FIN-WAIT-2 deadline while the peer direction remains open. Repeated FIN calls,
probes and peer traffic do not extend either deadline.

Contiguous peer FIN receipt publishes a generation-checked Tx transition;
out-of-order FIN cannot advance it ahead of missing data. Gap filling can deliver
inline, so capture prior completion before queue delivery. Local FIN leaves Rx
open. Active/simultaneous close reaches TIME-WAIT when both FIN directions finish;
passive LAST-ACK finishes without creating a TIME-WAIT timer. These states do not
yet implement the planned capacity-bounded closed-tuple ring or final retirement.
Policy expiry uses the same owner-directed abort and independent backing lifetime
as userTimeout. Close, reset and teardown cancel/drain the embedded timer nodes.

Controlled-clock tests exercise queued-data-before-FIN, repeated close/probes,
active/passive/simultaneous transitions, FIN ahead of a gap and subsequent gap
fill, separate 30/60-second deadlines, completed handshake cancellation and
once-only expiry without early backing release. The first run exposed the inline
gap-fill ordering error; the corrected test passes. Mapped Zi disconnect still
uses the inherited close record. Its cutover to FIN/drain, final ACK-safe
notification/retirement and live close-deadline acceptance are the next work;
this core checkpoint does not claim that integration is complete.

Reused Clang/debug/ASan passes 23 unit programs / 199 cases and the full native
packet suite (11 programs / 59 cases), without skips or sanitizer reports. The
existing bidirectional FIN/data and loss/recovery fixtures remain passing.
Affected and root default builds pass without warnings; all 19 frozen lower
source hashes and the Zi/Zpkt production dependency closure are preserved.

The [closed tuple storage checkpoint](../../review_context/zutcp-execution/closed-ring-current/results.json)
adds the adopted closedTupleRingSize setting (default 4096, positive, configurable
while stopped) and Stack-owned Rx history. Each preallocated slot holds the
local/remote tuple within that Stack's interface scope, sequence/ACK/timestamp
evidence and a record identity. It retains no application, packet, provider or
connection reference. An intrusive hash and FIFO index the same inline slots;
insertion/replacement/eviction allocate no per-close objects or growing history.
Remove old lookup membership before overwriting a full ring's oldest slot.

Late evidence updates require the matching record identity and preserve closure
order. A newly closed incarnation of the same tuple gets a fresh identity and
its new position in closure order. Stopped resizing preserves the newest
min(oldCount, newCapacity) records in order and keeps their identities; an
unchanged size reuses the existing storage. The ring survives same-instance
stop/start and has no elapsed-time expiry, eviction timer or sweep.

Unit tests cover evidence snapshots, stale updates, oldest eviction, reclosure,
shrink/grow/unchanged configuration, repeated wrap and capacity one. The live
Stack fixture inserts records on Rx, stops, shrinks capacity from three to two,
then restarts and verifies the two newest identities and sequence evidence.
The first ring test exposed a duplicated record subobject in the container
intrusion; the FIFO now extends the hash node so both index the same record.
This is storage acceptance. Transport close snapshots, repeated-FIN responses,
tuple reuse classification and mapped FIN/drain retirement are not connected to
the ring yet. Wire those before retiring a connection that may need to answer a
repeated FIN after final-ACK loss; do not retain full connections as ring storage.

Reused Clang/debug/ASan passes 23 unit programs / 200 cases and the full packet
suite (11 programs / 59 cases), without skips or sanitizer reports. Affected and
root default builds pass without warnings. All 19 frozen lower source hashes and
the Zi/Zpkt production dependency closure remain unchanged.

The author resolved positive-window handling on2026-11-13: keep the original
packet intact and send it (the1000byte example) when the peer has positive receive
credit; a zero window still stalls. Do not split the backing or reintroduce
per-buffer segmentation. Account actual bytes so this allowance does not permit
unlimited output against a stale positive advertisement. This supersedes the
previous pending question about successive contiguous backing views.

The author resolved the HMAC dependency on2026-11-13: Zutcp may depend directly
on OpenSSL libcrypto through configure.ac's existing CRYPTO_LIBS/CRYPTO_CFLAGS.
Use HMAC-SHA256 directly for ISNs and Fast Open cookies. Regenerate Makefiles with
z.config -c while retaining the current build configuration. Keep Ztls/TLS and
unrelated crypto facilities outside the transport dependency; frozen lower modules
remain unchanged. Both previously pending implementation decisions are resolved.

Next in Phase 4: resolve positive windows smaller than an original retained packet
and whole-segment sequence admission, then port establishment,
FIN/half-close/reset and tuple lifetime. Sequence positions are still relative
byte offsets: SYN/ISN anchoring and final tuple-incarnation protection remain
unimplemented. Keep the intermediate bootstrap and preceding recovery/application
gates while converting both endpoints together; this is not full TCP acceptance.

## Current Phase 4 close acceptance and FIN/window work

The [close repair checkpoint](../../review_context/zutcp-execution/close-repair-current/results.json)
passes the reused Clang/debug/ASan/ZDEBUG source and dependent builds, 23 unit
programs / 199 cases, focused mapped/Stack/TLS 3 programs / 39 cases, and the full
11-program / 71-case packet suite without skips. All 518 frozen source hashes
match, and the production dependency closure excludes Ztls/SSL/crypto.
The preceding root rebuild also passed with no compiler warnings/errors.

Mapped disconnect now drains admitted DATA before FIN, preserves an armed reverse
reader, and retires full native owners only after both FIN directions and final
ACK acceptance complete. Closed history stores bounded tuple/sequence evidence
and current-envelope CID/PN metadata without retaining connections or buffers.
Four real final-ACK-loss cases (both IP families and initiating roles) retire the
ACK sender before allowing the surviving peer's repeated FIN to recover through
closed history. Packet captures and ring progress prove that recovery. Remove
intermediate envelope fields with the envelope in Phase 8.

The initial TLS regression exposed a completed-reader deadlock: local TLS
disconnect stops rearming input, leaving peer close_notify bytes queued while
native EOF waits for reader delivery. Explicit local close intent is now handed
to Rx; a completed application context abandons only in-order queued input and
retires its byte credit. Armed-reader reverse delivery and pending reassembly
remain intact. Four completed-reader cases and native/kernel TLS wrappers pass.
The first new loss fixtures collided with outer routes; their scoped fix uses
existing private bridge .20/.21 endpoints. Failed logs remain archived.

The [FIN/window checkpoint](../../review_context/zutcp-execution/fin-window-current/results.json)
now passes source/dependent builds, 23 unit programs / 200 cases, focused
mapped/Stack/TLS 3 programs / 43 cases and the full 11-program / 75-case packet
suite, with ASan/LSan enabled and no skips. Frozen hashes and production closure
remain unchanged. Native FIN requires its own position below the peer right
edge. Exact-window DATA sends in its original backing without FIN; queued FIN
participates in zero-window persist until reopening permits standalone FIN.
Payload-only credit accounting remains independent of FIN sequence consumption.

Four live family/role cases block receiver reopening on a FIFO until a middle
bridge monitor observes zero-window ACK and an actual persist probe. Captures
then require positive reopening before standalone FIN. All four raw capture sets
and four cumulative final-ACK-loss capture sets are archived with SHA256s. The
prior close-only run validated loss cases in TAP, but its successful fixture
directories were cleaned before archival; these later cumulative captures retain
the unchanged close implementation's wire evidence. Controlled tests also cover
empty zero-window FIN, piggyback when one extra position fits and ACK cancellation.

The [whole-segment admission checkpoint](../../review_context/zutcp-execution/segment-admission-current/results.json)
passes source/dependent/top-level builds, ASan/LSan 23 unit programs / 202 cases,
focused 3 programs / 43 cases and full 11 programs / 75 packet cases. Frozen
hashes and dependency closure remain unchanged. The last edge expansion changes
only tests; its production header exactly matches the full live pass.

Native sequence admission now precedes duplicate-PN, header ACK/window and
intermediate control effects. Application DATA plus FIN contributes sequence
length; envelope bookkeeping does not. Rejected persist gets current ACK/window
without recording its packet number, including unchanged edges. Direct short
ingress tests cover wrap overlap, right clipping/out-of-window FIN, original Rx
addresses and real retained Tx backing: zero-window DATA/FIN cannot release it;
a later admissible empty segment releases it once. Eight cumulative wire capture
sets retain FIN/window and retired-history recovery evidence.

The [abrupt RST checkpoint](../../review_context/zutcp-execution/native-rst-current/results.json)
passes corrected source/dependent/top-level builds, ASan/LSan 23 unit programs /
203 cases, focused 3 programs / 47 cases and full 11 programs / 79 packet cases.
All frozen hashes and the production closure remain unchanged. Received reset
is sequence-qualified before ACK/window or envelope effects; ineligible RST is
silent and accepted RST aborts both directions without reflection. Meaningful
local abrupt close, native reset and policy expiry send nonreliable control-pool
RST; successful graceful completion is separate and emits none.

Four live family/role cases drop original DATA, verify backing remains after
submitted metadata destruction, call public close twice, check once-only local
and peer teardown, then reuse the listener/pools for exact fresh exchange and
graceful FIN. Twelve current wire capture sets retain reset, FIN/window and
closed-history recovery evidence. Initial access/type fixture compile errors
and obsolete timeout peer-up expectations were repaired with logs preserved.
Timeout tests now require peer RST teardown while retaining packet-service and
original-backing checks.

The [unpublished setup history checkpoint](../../review_context/zutcp-execution/unpublished-history-current/results.json)
passes corrected source/dependent/top-level builds, ASan/LSan 23 unit programs /
203 cases, focused 3 programs / 47 cases and full 11 programs / 79 packet cases.
Rx snapshots valid native tuples independently of Zi publication, Tx adds its
owner-local evidence, and Rx inserts bounded history before native destruction
or failure callbacks. Zero/unbound tuples are excluded. Published callbacks and
plugin flag work remain conditional on mx. Active/passive timeout cases in both
families prove history before immediate replacement; frozen518 and closure match.

The [native half-close proof](../../review_context/zutcp-execution/native-half-close-current/results.json)
passes module/top-level builds, the expanded 16-case native pair suite and full
11-program / 81-case ASan/LSan packet regression. Unchanged library/unit targets
reuse the accepted 203-case result. Frozen518 and closure checks pass. Optional
sample server `--wait-eof` mode preserves default streaming and echo framing,
buffers only the bounded fixture request in its existing reader, and generates
fresh positive DATA after complete peer EOF. Both IP families have causal
application markers and FIN-before-response captures; fourteen cumulative raw
wire sets are retained. The draft cross-owner FIN-flag check was removed before
application; the Rx EOF guard and successful send establish the proof.

The [meaningful abort checkpoint](../../review_context/zutcp-execution/meaningful-abort-current/results.json)
passes warning-free source/dependent/root builds, 23 unit programs / 206 cases,
focused 3 programs / 53 cases and full 11 programs / 87 packet cases under
ASan/LSan. Native client abort, publication rejection and fatal DATA send RST
before existing owner retirement. Abort intent gates delayed endpoint readiness
and ingress; repeated aborts preserve each completion while coalescing owner
notification, including reentrant connect. Completed native FIN cleanup sends no
RST. Six live family/role cases prove NULL-factory rejection or retained-OOO/
conflicting-FIN abort, once-only callbacks, original pool release and exact fresh
exchange through the surviving listener. Twenty cumulative wire sets are retained.
All 518 frozen hashes and the Zi/Zpkt dependency closure match.

The [direct native history checkpoint](../../review_context/zutcp-execution/direct-native-history-current/results.json)
passes warning-free source/dependent/root builds, ASan/LSan 23 unit programs /
209 cases, the native pair's 16 cases and the full 11-program / 91-case packet
suite. Native retirement now waits for the drained reader, accepted peer-FIN ACK,
local-FIN ACK and empty unacknowledged queue, preserving positive output after peer
EOF. Common owner drain publishes closed history once before callbacks, using the
actual server packet destination even for wildcard listeners; private manager
publication is removed. Native graceful disconnect keeps each completion on Rx
and uses FIN/recovery policy instead of the legacy immediate close timer.

Four live cases destroy the active full owner before releasing actual final-ACK
loss, require a same-record ring response, and reuse the live listener/Stacks for
a second connection whose unread reader delays retirement. Twenty-four cumulative
wire sets are retained. Initial callback/timer and fixture-wakeup failures are
preserved; queued-owner regressions and deferred run/wake repair cover them. A
capture buffer increase preserves the strict zero-kernel-drop gate after one
observed loss. All 518 frozen hashes and dependency closure match.

The [shared admission checkpoint](../../review_context/zutcp-execution/shared-admission-current/results.json)
passes warning-free source/dependent/root builds, ASan/LSan 23 unit programs /
213 cases and full 11 programs / 95 packet cases. One Stack Rx ledger now charges
direct/mapped active and passive setup before route/factory work. Move-only tokens
transfer through the existing pending CID table; establishment releases pending,
and history/endpoint/Zi/owner retirement releases total before callbacks. Separate
internal object fences preserve application lifetime after slot release.

Four live cases cover a native pending attempt denying mapped creation while
total capacity remains free, two native Hubs sharing full slots, two listeners
sharing passive capacity, continued exact I/O after refusal, and fresh opens while
retired wrappers remain application-held. A denied reused wrapper and explicit
abort preserve its earlier closed identity. Coalesced connect claims one setup
generation with a matching validated IP/port snapshot. Twenty-eight cumulative
wire sets, both focused IPv4 probes, all 518 frozen hashes and closure are retained.
No per-Hub cap, second registry or broader Stack-stop hook is added.

The [conservative client tuple checkpoint](../../review_context/zutcp-execution/conservative-tuple-current/results.json)
passes warning-free source/dependent/root builds, ASan/LSan 23 unit programs /
217 cases and full 11 programs / 97 packet cases. Active cold binding consults
the existing endpoint index and remote-qualified closed history. Automatic ports
use the bounded 49152..65535 search; fixed conflicts and full-range exhaustion
report per-attempt failure without changing history or poisoning Stack state.
Listeners preserve their prior binding behavior. Client history now requires
successful binding in the current attempt, excluding refused-bind snapshots.

Four controlled policy cases cover IPv4/IPv6 selection, all-port exhaustion,
owner preservation, unrelated remote tuples, FIFO evidence and capacity eviction.
Two live cases prove real reused-wrapper refusal with slot release before failure
notification, unchanged old history after explicit cleanup, and exact fresh I/O
on automatic port49153 after retaining49152. Restart tests use18192+turn and retain
the first tuple across stop/start. Thirty cumulative wire sets, all518 frozen
hashes and dependency closure match. This is conservative client selection;
SYN/ISN anchoring and passive incarnation classification remain incomplete.

The [native lifecycle checkpoint](../../review_context/zutcp-execution/native-lifecycle-current/results.json)
passes warning-free source/dependent/root builds, ASan/LSan 23 unit programs /
224 cases and full 11 programs / 101 packet cases. Native literal/typed zero and
default server disconnect now use FIN without the legacy immediate-close timer.
One atomic queue count carries the closed admission bit: new span/retained offers
are refused benignly while already admitted handoffs drain before FIN. Generation
checks protect replacement connections; the final stale credit wakes the existing
flush. Late handoffs after abrupt drain cancel without reviving protocol work.
Pending cancellation and repeated abort preserve every Rx completion.

Native Hub stop, rejected input and connect expiry explicitly use meaningful
reset/drain; configured idle expiry uses the existing timer policy, disabled by
default. Seven controlled cases cover these paths, original backing and owner
races. Four live family/mode cases prove zero/default FIN, positive reverse DATA,
late producer refusal, Hub stop with lost DATA, surviving listener reuse and
independent registered backing through service stop. Focused IPv4 probes pass;
34 cumulative wire sets, all518 frozen hashes and dependency closure match.
Initial fixture overload and missing peer-credit failures remain archived.

The [native numeric error checkpoint](../../review_context/zutcp-execution/native-numeric-close-current/results.json)
passes warning-free source/dependent/root builds, ASan/LSan23unitprograms/226cases
and full11programs/105packet cases. Nonzero native numeric disconnect emits a
meaningful reset before role-safe drain and preserves its full64bit local error
and application classification. Repeated pending abort continuations retain first
close evidence and every callback; legacy nonnative behavior remains unchanged.
Four live family/role cases prove lost outstanding DATA, oneRST/noFIN/noresponse,
local error/peer0, once callbacks, slot/history retirement and surviving listeners
with exact fresh I/O. Thirty-eight wire sets and all518 frozen hashes match.
Initial fixture visibility compile failure is preserved with a test-only fix.

The author-authorized CRYPTO_LIBS/CRYPTO_CFLAGS wiring and z.config -c regeneration
retain exact configure arguments and unchanged config.h; evidence is in
hmac-isn-current/regen-result.json. No ISN implementation is claimed by wiring.

Native terminating send-error dispatch, SYN/ISN anchoring and passive incarnation
classification remain incomplete. Whole-packet output with positive receive credit
and OpenSSL libcrypto through CRYPTO_LIBS are authorized above; both earlier author
decisions are resolved.
Phases 5–8 remain unchanged. Frozen dependencies stay unchanged.

The [positive-window checkpoint](../../review_context/zutcp-execution/positive-window-current/results.json)
passes ASan/LSan24unitprograms/238cases and scoped10packet programs/103cases.
A whole original native packet starts on positive remaining credit and charges
its full length; zero remains stalled. Both send paths preserve original payload
coordinates, saturate credit and block repeated spending of stale advertisements.
Three controlled cases and two live family cases prove1000-byte originals against
400-byte windows, exact bounded400/400/200 reads, original covering recovery,
persist and independent FIN sequence credit. Forty wire sets and all518 frozen
hashes match. An old Stack test now expects whole8 onremaining4 and fullbyte charge;
backing, allocation and recovery assertions remain. Initial fixture/parser failures
and their narrow corrections are preserved.

The same gate accepts [native terminating send-error dispatch](../../review_context/zutcp-execution/native-error-passive-current/results.json):
four controlled cases prove generation capture before user callbacks, Rx-directed
meaningful reset and role drain, arbitrary-producer full queues, foreign registered
backing refusal, replacement generation protection and unchanged true/absent/benign
policies. Passive pre-reservation and post-route history checks are implemented;
focused actual passive-admission cases remain pending and are not claimed complete.

[ISN StageA](../../review_context/zutcp-execution/hmac-isn-current/results.json) passes
five deterministic/entropy-failure cases using direct OpenSSL HMAC-SHA256 and
RAND_priv_bytes, inline256bitsecret, explicit failure and canonical tuple/scope
encoding. Both z.config-c regenerations preserve exactconfiguration/config.h.
The primitive is not yet connected to Stack or SYN sequence anchors. StageB
production/tests are isolated scratch drafts; no wire ISN completion is claimed.

The author directed concurrent ztls work to be ignored. Its changing headers
currently reference format_error absent from its library, so zutcptlsapptest is
excluded from current scoped builds/tests; the10program/103case result records
that exclusion. Do not repair/rebuild ztls or run a rootbuild that consumes its
concurrent changes. Earlier full11program/105case acceptance remains historical.
The corrected scoped Stack probe passes57assertions. No change to frozen modules.

## Build and validation

Reuse Clang/debug/ASan with ZDEBUG and
ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 through development and acceptance.
Adopt REBUILD.md dependency order, completed-layer freeze, build reuse, batching
and eight total make jobs, with the author's ASan override. Do not clean or
reconfigure an unchanged build. Rebuild affected src before dependent default
all targets, then run tests. Preserve unrelated worktree changes, including the
existing ZiConnection plugin-pointer additions. Do not add unrelated dependent
features or tests to this phase.

Keep zu/zm/zt/ze/zf/zi frozen throughout development, validation and acceptance.
The current rebuild incorporates the explicit scheduler rollback and requested
Zi atomic accessors; it is not permission for further edits to those modules.

## Overview

Introduce `zutcp`, a user-mode TCP implementation derived from `zquic`, for short FIX order, execution, and market-data messages. Zutcp implements the existing `ZiMxPlugin` interface and is registered with `ZiMultiplex` while stopped, before start and I/O use. Applications continue to use `ztcp` and `ztls` through ZiMultiplex; Ztls already supplies packet-oriented Tx output; the direct incremental receive migration in the recorded incremental Rx execution evidence remains separate. An installed Zutcp plugin supplies user-mode transport, while an mx without that plugin retains its regular kernel transport. This supersedes the earlier Hub::utcp proposal; backend selection remains fixed for the active mx lifetime.

The starting point is a verbatim copy of `zquic` into `zutcp`, followed by global renaming of identifiers and names with case preserved. Remove encryption, the TLS handshake, connection migration, and multiple-stream facilities from the renamed copy; exclude QIR integration from Zutcp. Consolidate the copied `Stream` state and behavior into `Connection` in phase 1. TCP has one ordered bidirectional byte flow per connection, so the separate `Stream` concept disappears entirely, including its types, object, IDs, registries, APIs and callbacks. TLS remains available through `ztls` above the selected TCP backend.

QIR means the open-source [QUIC Interop Runner](https://github.com/quic-interop/quic-interop-runner). The Zquic integration lives in [zhttp/interop](../../../zhttp/interop/README.md), with integration coverage in zhttp/itest, because its HTTP/3 (H3) tests require Zhttp. QIR is external test infrastructure, not a QUIC transport mechanism to delete from the copied runtime. Existing Zhttp QIR facilities remain; Zutcp will use TCP-specific testing instead.

Use the independently exercised thin `zpkt` AF_XDP backend through raw packet and pool operations. Zutcp owns Zi buffer/provider composition and mx integration. Zpkt owns the configurable spin-before-epoll receive loop and its wake mechanism. Do not add transport, allocator-adapter or scheduler-runtime layers to `zpkt`.

Preserve Zquic's dedicated Rx/Tx roles and thread-exclusive state. As a ZiMxPlugin, Zutcp runs directly on the multiplexer's Rx and Tx threads from the first working phase, configured exclusively through ZiMxParams. It has no separate protocol threads or thread selectors. Threads serve multiple connections, not one thread pair per connection.

The first Zutcp deliverable is a working client and server exchanging application bytes through `veth` and `zpkt` on one host, after copying, renaming, and removing excluded features. This milestone establishes TCP-aligned IP carriage (protocol number, base header, ports and checksum) while retaining the intermediate Initial/ACK payload. It does not yet implement complete TCP state/sequence semantics or interoperability. Incrementally convert that working client/server to TCP, verifying communication throughout the conversion.

## The Problem

The target workload sends streams of short FIX messages, each individually small enough to fit in one Ethernet packet. The current kernel TCP path incurs syscall and network-stack work. The motivating hypothesis is that a user-mode implementation can reduce that work and improve both message latency and throughput for this workload. The benefit must be demonstrated against the kernel path under comparable traffic and resource conditions; the design does not assume a measured improvement in advance.

Applications need to retain ordinary address resolution, address types, and host networking while selecting a different TCP data path. `ZiResolver`, `ZiIP`, and the kernel network stack continue to serve their existing roles. OQ-2 and DP-12/15 specify packet steering, host-stack coexistence and resource retirement alongside those ordinary address facilities.

A conversion directly from copied QUIC code to interoperable TCP would change packet I/O and transport behavior at once. The intermediate client/server milestone establishes a working packet path and retained transport behavior before TCP-specific changes, so each subsequent change can be checked against an executable baseline.

## Goals

* Request zero-copy packet I/O from the kernel and preserve an implementation that does not obstruct it: register application Zi::IOBuf backing for NIC use and avoid userspace payload staging or configuration that prevents supported zero-copy operation. Actual kernel-side copying and capability selection are the responsibility of the kernel/NIC driver and outside this work's scope.
* Independently demonstrate `zpkt` raw packet exchange, ring ownership, pool recycling and clean shutdown before Zutcp integration.
* Deliver the first Zutcp client/server over single-host `veth`/`zpkt` using the copied protocol after excluded-feature removal, without requiring TCP interoperability or introducing TCP-specific mechanisms.
* Preserve a working client/server as the implementation is converted incrementally to TCP.
* Implement SACK, timestamps with PAWS, window scaling, DSACK, RACK-TLP, ECN, and TCP Fast Open. Negotiate peer extensions optionally under the adopted OQ-4.B profile.
* Establish eventual interoperability against the independent kernel TCP stack over single-host veth loopback, including reliable ordered byte delivery, connection lifecycle, flow control, and recovery from loss and reordering.
* Support both single-host `veth` testing and two hosts connected over Ethernet. Use physical-host measurements to evaluate the hardware packet path.
* Implement Zutcp as a ZiMxPlugin registered on mx before start, using the current Ztcp runtime geometry and implemented Ztls packet-output path, with the separate incremental receive path.
* Use one `Connection` for application byte delivery, reassembly, receive-credit retirement, transmit retention, recovery and lifecycle. Consolidate copied `Stream` behavior into it during phase 1; remove the separate stream types, IDs, registries, factories, `streamed(...)` notification and stream-level API. Adapt the native application receive/send interface to the connection and map it beneath ZiConnection in phase 2. Accepted Fast Open data may be delivered before `connected()`; that callback signals completed establishment.
* Follow repository shard ownership, retained-buffer lifetime, bounded-memory, and asynchronous teardown rules. Avoid input rejection solely for conformance policing while retaining checks needed for message integrity and safe protocol operation.
* Preserve the copied transport's dedicated Rx/Tx thread model, functionality placement, and thread-exclusive data ownership through every intermediate protocol. Port TCP mechanisms into that model using explicit owner-directed handoffs.
* Evaluate latency and throughput for the target short-message workload against the kernel backend using Clang release builds and author/agent optimization guided by -pg profiles. Record measurements without imposing hard CPU budgets, throughput targets, or latency-percentile acceptance thresholds at this stage.

## Non-Goals

* MPTCP, TCP-MD5, and TCP-AO.
* Encryption or a TLS handshake inside Zutcp; this does not exclude TLS through `ztls`.
* Connection migration, multiple streams per connection, or QIR in Zutcp.
* Switching backends during the active mx lifetime.
* Adding Hub::utcp or introducing a second backend interface alongside ZiMxPlugin. Ztls packet output is implemented; the separate receive prerequisite is specified in the recorded incremental Rx execution evidence.
* Implementing DPDK or vendor-specific packet-I/O backends in the initial delivery.
* TCP or QUIC wire interoperability for the first intermediate-protocol milestone.
* Preserving message boundaries through TCP: applications must continue to frame FIX messages across arbitrary receive-buffer boundaries.

## Resolved Questions and Decisions

The transport slices remain adopted. The corrected raw packet boundary and current checkpoint supersede earlier expanded backend responsibilities; OQ-1 through OQ-7 and DP-1 through DP-19 below use that boundary. Question IDs remain permanent decision references; retained alternatives are historical and do not reopen the selected design. Implementation, runtime verification and performance measurement remain execution work.

* **OQ-1 — Intermediate protocol (resolved: OQ-1.A):** Exchange the surviving encoded transport parameters directly in plaintext Initial payloads, retaining Initial/bootstrap, connection-ID routing, and ACK/recovery. Use the Initial → ACK-bearing Initial response → ACK setup described below.
* **OQ-2 — Kernel coexistence (corrected):** Select traffic by the optional destination network mask supplied at instance creation. Without a mask the whole interface is taken over. Reserve the captured address range for Zutcp; kernel services use traffic outside that selection. Endpoint/connection demultiplexing belongs in Zutcp. No endpoint registration or shared-interface registry is required in Zpkt; see DP-15.
* **OQ-3 — Packet I/O (corrected):** Direct AF_XDP/BPF implementation with preallocated Rx/Tx arena regions, caller-owned intrusive pools and raw callbacks. Zutcp implements Zi providers, original-buffer DMA retention, admission and mx scheduling. Zpkt has no dependency on Zi buffer/plugin types or mx. See the corrected public boundary and DP-2/3/4/9/10.
* **OQ-4 — Extension negotiation (resolved: B):** Negotiate all agreed peer extensions optionally. Accept connections without SACK or timestamps and implement the corresponding recovery/RTT behavior. Use window scale zero when scaling is absent; ECN and Fast Open are optional. RACK-TLP remains a local mechanism used with SACK. See the selected profile below.
* **OQ-5 — Backend integration (resolved: ZiMxPlugin):** Zutcp implements the new interface in zi/src/ZiMultiplex.hh/.cc; Ztcp uses its current runtime allocator geometry and Ztls supplies implemented packet output and the separately scoped incremental receive prerequisite. Use plugin registration, allocator/lifecycle hooks, ZiConnection contexts/callbacks, rx/wake, and mx.rxQuantum directly. The earlier Hub::utcp and Ztcp/Ztls adapter alternatives are superseded. The separate incremental receive migration in the recorded incremental Rx execution evidence is required before phase 2; packet output is already implemented.
* **OQ-6 — Conversion stages (resolved: slices adopted):** Each phase extends the previous working client/server and ports existing QUIC mechanisms toward TCP, ending with a working intermediate protocol. The final slice establishes TCP interoperability. Zutcp uses mx Rx/Tx throughout; phase 2 extends ZiConnection/application integration without changing thread placement. Independently tested Zpkt and mechanical copy/rename remain prerequisites.
* **OQ-7 — Performance methodology and configuration (resolved for this stage):** Use -pg profiling of Clang release builds to guide author/agent optimization against representative short-message workloads. Provide configuration equivalent to Zquic::HubParams, with maxCxns connection-count equivalents replacing maxStreams limits. Measure results without hard CPU budgets, throughput targets, or latency-percentile acceptance thresholds.

## Technical Plan (Architecture)

### Preserve the Zquic Rx/Tx ownership model

Preserve the copied association between Rx/Tx functionality and thread-exclusive state, including applicable cache-line separation. Zutcp protocol and packet I/O run directly on mx's Rx/Tx owners from phase 1 onward, configured through ZiMxParams. Remove copied HubParams rxThread/txThread selectors during initial adaptation after the mandatory mechanical copy/rename. Control/startup and logging do not become protocol-data owners.

The starting ownership map comes from the copied implementation, including the explicit Rx/Tx sections and assertions in [ZquicStream.hh](../../../zquic/src/ZquicStream.hh) and [ZquicLink.hh](../../../zquic/src/ZquicLink.hh). Adapt protocol semantics within those ownership boundaries. Do not consolidate the connection into a shared mutable TCP control block accessed from either thread.

The ownership table applies in every phase. Packet I/O and Zutcp share the corresponding mx owner. Keep the Rx-to-Tx and Tx-to-Rx handoffs required by state ownership; introduce no independent Zutcp worker pair or packet-I/O-to-protocol queue.

| Owner | Functionality and exclusively owned state to preserve or adapt |
| --- | --- |
| Rx thread | Packet reception/parsing, receive sequence/reassembly state, receive credit and application delivery, incoming connection acceptance, and receive-side lifecycle. Own AF_XDP RX consumption and FILL publication. |
| Tx thread | Application transmit processing, packet construction/submission, retained sent data, sender acknowledgment/SACK processing, retransmission/loss timers, RTT estimation, congestion control/pacing, peer-advertised send credit, and transmit-side lifecycle. Own AF_XDP TX publication and COMPLETION consumption. |

Receiving an ACK on Rx does not move sender recovery to Rx. Parse and capture its bounded evidence, then post processing to Tx, which updates its own sent-data, recovery, RTT, and congestion state. Similarly, Rx owns receive-window/reassembly state and hands the information needed to advertise a window or send an ACK to Tx; Tx does not inspect Rx-owned structures while constructing a packet. Hand off peer window updates to the Tx owner of send credit. Tx completion/close events affecting Rx are posted back to Rx rather than mutating receive state directly.

Keep cross-thread entry points as thin dispatchers, with owner-only implementations and thread assertions, following [IO.md](../../docs/IO.md). Transfer original buffer references and fixed metadata; use destination-owned storage/handles for larger handoffs. A retained packet can cross threads without copying payload, but a reference does not grant concurrent mutation of its metadata, headers, or protocol state. Maintain explicit ownership and in-flight retirement rules. The selected contended allocator free slists are a deliberate cross-thread reclamation mechanism; they do not authorize cross-thread ring or connection-state access.

Keep protocol timer callbacks and telemetry observation consistent with the same ownership map: execute mutable work on its owner and observe through the established snapshots/enumeration contracts. Preserve the Rx-drain then Tx-drain shutdown sequence. Do not introduce connection locks, shared mutable queues, or arbitrary atomics as substitutes for the copied shard boundaries.

For every conversion slice, record the source QUIC function/state owner, its TCP counterpart, and required handoffs. Verify owner assertions while the actual client/server runs under bidirectional traffic, ACK/loss processing, timer expiry, backpressure, observation, and teardown. This makes preservation of the thread model part of each phase's exit evidence, rather than a later optimization. Evaluate the resulting latency under OQ-7; thread isolation is a design commitment, not evidence of a performance result by itself.

### OQ-1: Establishment after deleting encryption and TLS

Deleting TLS does not delete the transport's need to identify a connection, learn its peer's receive limits, and determine whether the peer received its response. The natural remainder is an Initial/response/ACK exchange using the copied transport mechanisms. It does not require a second, independently designed hello protocol or TCP SYN semantics. This is the adopted intermediate protocol; standard QUIC does not provide this unencrypted mode.

#### What is already independent of TLS

* [ClientBootstrap](../../../zquic/src/Zquic.hh) creates initial destination and source connection IDs.
* The server routes an unknown Initial to `App::accepted(...)`, obtains the application's link, and retains it; see the server's `routeLong_()` and `accept_()` in [Zquic.hh](../../../zquic/src/Zquic.hh).
* [ServerBootstrap](../../../zquic/src/Zquic.cc) records the client's source ID and original destination ID, chooses a server source ID, and supplies bootstrap metadata. Bootstrap reset-token generation and state have now been removed; transport identity does not require them. Remaining excluded-feature dependencies still require removal.
* Packet numbers, ACK ranges, retained control output, loss recovery, and PTO provide transport delivery evidence and recovery independently of TLS message contents.
* The lifecycle already separates Starting, Handshaking, and Established in [ZquicLink.hh](../../../zquic/src/ZquicLink.hh). A pending setup state can remain after the TLS machinery is deleted.

The current coupling is explicit: `readyToEstablish()` requires `oneRTTReady()` and installed transmit/receive AppData secrets. Client startup still emits TLS output to cause the first Initial. Peer transport parameters have now moved into the Rx-owned link, with a bounded owner-directed Tx snapshot for ACK timing and stream limits. The remaining crypto readiness and initial-output dependencies still need replacement; removing the cryptographic code without doing that leaves a silent client or a connection that never becomes established.

Transport parameter serialization itself is reusable: `TransportParams::encode()` and `decode()` are independent of Crypto. The forwarding codec methods and peer-parameter storage have been removed from Crypto. The duplicate TLS extension carrier, local parameter storage and peer delivery callback are now removed. Plaintext Initial input installs values directly in link-owned state. Preserve the required transport values and codec when deleting Crypto. Standard QUIC carries those values in TLS; their new placement is an intermediate-protocol decision. [QUIC transport handshake](https://www.rfc-editor.org/rfc/rfc9000.html#section-7), [TLS integration](https://www.rfc-editor.org/rfc/rfc9001.html#section-8.2).

#### Natural packet exchange

```text
Client                                                   Server
  |                                                         |
  | Initial: original DCID, client SCID,                     |
  |          ack-eliciting setup content ------------------->| accept link
  |                                                         | choose server SCID
  |<---------------- Initial response: DCID = client SCID,   |
  |                  SCID = server SCID, ACK of client setup,|
  |                  ack-eliciting setup content             |
  |                                                         |
  | ACK of server setup response -------------------------->| setup confirmed
  |       (may be carried with first connection data)            |
  |                                                         |
  |<============ retained connection protocol ===========>|
```

The server retains the mapping from the client's original destination ID so retransmitted client Initial packets reach the same pending link. The client adopts the server's source ID for subsequent destination addressing. Bind the connection to its peer tuple; keeping bootstrap IDs at this milestone does not retain connection migration.

The adopted completion semantics are asymmetric, as in many transport exchanges: the client has peer-response evidence when it receives the server's setup response; the server has response-receipt evidence when its setup output is acknowledged. These become establishment events in place of TLS completion. Prepare the connection byte path while mapping the plugin path onto the existing ZiConnection callback contract described in OQ-5. Publish connection receive state and peer limits before application output, and publish establishment once the corresponding setup evidence is received, through the DP-1/7/8 mapping. Initial-stage application early data is not required; the previously accepted TCP Fast Open behavior applies when Fast Open is implemented later.

Do not require an acknowledgment of the final pure ACK. If that ACK is lost, the server's outstanding ack-eliciting response drives recovery, and the client acknowledges the repeated setup output. Retransmissions use the copied packet-number/recovery conventions, with new packet numbers for retransmitted content. A duplicate Initial, response, or confirmation must not recreate the link, reset parameters, reinitialize the connection byte state, or repeat `connected()`. Apply setup deadlines and drain pending output on failure.

Packet receipt is transport delivery evidence, not cryptographic peer authentication. With protection removed, define the plaintext packet layout without header-protection sampling or AEAD tag assumptions and retain accidental-corruption detection covering setup metadata and application bytes. An AF_XDP transport constructs and checks its packet integrity explicitly; packet I/O alone does not replace the deleted authentication tag.

#### Selected policy: OQ-1.A, plaintext transport parameters

The author selected OQ-1.A. Both endpoints exchange the surviving encoded TransportParams directly in plaintext Initial payloads, install peer limits before allowing dependent transmission, and use the existing ACK/recovery mechanisms to complete setup. The fixed-profile option below is retained only as a considered alternative.

| Option | Mechanism | Trade-off and failure condition |
| --- | --- | --- |
| **OQ-1.A — Retain parameter exchange** | Put the surviving encoded TransportParams directly in a bounded, explicitly identified plaintext Initial payload. Initial packet context distinguishes this from normal frame payload; no TLS records or CRYPTO byte stream remain. Both parameter-bearing setup packets elicit ACKs. | Preserves independent endpoint settings and tests receive-credit initialization. Requires a small temporary payload-format change and recovery retention for those values. Fails if the server assumes receipt of a header means the parameter payload was processed, or if bounds/credits are installed after application transmission begins. |
| **OQ-1.B — Fixed initial profile** | Configure an explicitly matching initial profile for the paired test applications. Send existing PING frames in the Initial and its ACK-bearing response to make setup ack-eliciting. No parameter payload is needed. | Uses existing frame types and minimizes the intermediate wire change. Cannot negotiate independently configured receive limits; it fails when peer profiles differ or when bootstrap defaults leave zero transmit credit. Document and test the shared profile rather than assuming equality. |

OQ-1.A preserves the mandatory copy/rename/delete sequence and retained setup payload. The early carriage change now uses TCP base-header ports/checksum over IP; complete TCP protocol behavior remains in its later conversion slices. Establishment follows the existing Initial and ACK machinery; the transport-parameter exchange replaces its TLS carrier.

Acceptance tests must cover normal setup, loss of each flight, duplicate setup packets, a lost final ACK, setup timeout, consistent connection-ID routing, exactly-once callbacks, differing receive limits, and bidirectional application byte exchange on the connection. No kernel TCP or standard QUIC interoperability is expected at this stage.

### OQ-2: Kernel coexistence following Yasukata's work

Retain the same-NIC control/data-plane separation illustrated by
[bench-iip](https://github.com/yasukata/bench-iip/blob/master/README.md#optional-sharing-a-network-interface-with-the-kernel-space-network-stack)
and [iip-af_xdp](https://github.com/yasukata/iip-af_xdp/blob/master/main.c).
The author's corrected selection contract is an optional destination network
mask, supplied at creation. It supersedes the former OQ-2.3 endpoint classifier
and endpoint-map shutdown design. With a mask, unmatched traffic passes to the
kernel; without one, all traffic on the interface belongs to the raw backend.

Zutcp configures the interface and optional mask while stopped and uses one
backend instance for that interface's connections. A captured address/prefix is
reserved for userspace traffic; sharing ports with kernel services inside that
selection is not promised. Reserved client/server ports remain Zutcp/deployment
policy, not dynamic BPF entries. Linux continues to configure addresses, routes
and static neighbors. Zutcp reads that state for source/next-hop selection and
encodes/parses Ethernet/IP/transport packets. Zpkt performs no route lookup,
connection demultiplexing, ARP/ND discovery or per-endpoint registration.

Use the existing mx Rx-then-Tx asynchronous shutdown in Zutcp: stop new protocol
work, drain Rx, drain Tx and outstanding continuations, then drive backend close
until kernel retirement completes. Keep pools/providers and application backing
alive through final returns. Captured traffic remains selected while the backend
drains; unavailable XSK destinations discard it rather than leaking it to kernel
transport. Final owned-attachment removal restores ordinary interface handling;
there is no independent endpoint tombstone/exclusion lifetime in Zpkt.

Verify masked traffic beside an unrelated kernel service outside the selected
range, unmasked whole-interface capture, occupied-program refusal, route/neighbor
setup failures, pending Tx, retained Rx and stop/restart. Static neighbor setup
must match the actual captured address families; do not assume every control
protocol bypasses an address-mask classifier.

### OQ-3: Adopted packet-I/O interface and execution model

The public API is [Zpkt.hh](../../../zpkt/src/Zpkt.hh) and
[ZpktAlloc.hh](zpkt/src/ZpktAlloc.hh). Create one instance with named parameters:
interface, optional network mask, head of the intrusive Tx-pool list, one Rx pool,
raw Rx callback and Tx-completed callback. Each pool supplies count and packet
size. Allocate a Tx packet, build it in place, send it, observe completion and
return it to its originating pool. Receive callbacks similarly return or retain
a raw packet from the dedicated Rx pool.

Zpkt knows nothing about `Zi::IOBuf`, `Zi::IOBufPlugin`, `ZiIOBuf.hh`, connection
objects or `ZiMultiplex`. Their composition is exclusively Zutcp's responsibility.
There is no separate interface handle, arena-start API, endpoint claim operation
or transport-control priority argument. Zpkt owns its receive spin-count/wait
configuration without depending on mx or implementing another scheduler.

#### Allocation, ownership and layering

Zutcp's allocator factory publishes stable provider size/headRoom/tailRoom before
Zi constructs its adapter. Embed or retain a caller-owned physical pool alongside
the provider. Preserve the requested count; derive packet geometry from actual
Ethernet/IP/intermediate or TCP framing and the interface MTU. Zi App/RxTLS/TxTLS
heap storage remains independent; application Rx contexts remain backingless
stubs until Zutcp attaches received packet backing. Only Zutcp implements the Zi
provider contract. Rx metadata keeps its existing application references; Tx
metadata detaches after acceptance. Raw transport allocation leases and kernel
submission leases preserve recovery/DMA lifetimes independently.

Zpkt preallocates its arenas, rings and packet bookkeeping during creation. Each
pool recycles through the agreed non-sharded ZmHeap payload-overlay slist, with
null exhaustion and no fallback allocation. Packet address/slot resolution is
direct and constant-time; no packet/buffer search or hot-path heap allocation is
permitted. Free-list links occupy free payload, not separately allocated nodes.
Rx and Tx arena regions are disjoint; the Rx arena belongs to exactly one pool.
The Tx arena is partitioned according to the intrusive list's counts and sizes.

Construct complete outgoing Ethernet packets directly in registered backing.
Zutcp accumulates lower-layer framing reservations and keeps registered writers
within fixed packet capacity. Zi's generic heap-growth behavior is unchanged;
Zutcp rejects heap/foreign/oversized packet output before raw submission. Ztls
writes ciphertext directly into registered packet backing while retaining its
ordinary record-sized heap plaintext storage. Receive parsing/slicing changes
views rather than moving payload. TLS incremental Rx remains a phase-2 input.

Retain original packet ranges for recovery. Resend the original packets bracketing
missing byte ranges instead of repacketizing payload to match partial ACK/SACK
boundaries. Keep backing and headers immutable while any accepted DMA use remains;
CQ completion is separate from transport acknowledgment. Raw slot bookkeeping
releases the kernel lease directly; transport retains its allocation lease until
recovery permits return. No original-object completion association is needed.

#### Ring service and scheduler integration

Keep RX/FILL on mx Rx and TX/COMPLETION on mx Tx. Zpkt exposes `rx()` and
`wake()`. Zutcp's `ZiMxPlugin::rx()` delegates to `zpkt.rx()` on the dedicated mx
Rx thread; its `wake()` delegates to `zpkt.wake()`. Mx retains its existing
scheduler wake callback, which reaches the plugin through the established hooks.

`Zpkt::Instance::rx()` processes received packets and invokes the configured raw
Rx callback. When no packet is available, it spins for the configured spin count,
then blocks using the most efficient suitable kernel readiness mechanism. With
epoll, block in `epoll_wait()` on the AF_XDP readiness descriptor(s) and an
internal `eventfd`, following the `ZiEventLoop`/`ZiMultiplex` pattern. Packet
readiness resumes packet processing inside the same call. It returns when `wake()` is called. The wake must interrupt both
the spinning and blocked states and remain observable during continuous traffic;
a wake racing with entry into epoll must not be lost. A zero spin count goes
directly to the readiness wait after checking available work. This policy is
required, not a choice among separate spinning/blocking service modes.

`wake()` is callable by Zutcp from another thread and signals Zpkt's internal
wait mechanism so the active `rx()` call returns. For epoll, `wake()` posts to
the internal `eventfd`; its readiness interrupts the wait and causes `rx()` to
return. The event notification must also remain observable while spinning or
processing packets, without allocating a per-wakeup object. Internal descriptors
and their lifecycle stay in Zpkt. No futex is involved in AF_XDP socket readiness. Zpkt also retains
kernel NEED_WAKEUP handling, which is a distinct userspace-to-driver operation.

Zutcp owns callback/protocol processing, mx scheduling and lifecycle, Tx completion
pump scheduling and return notifications. An off-owner pool return can request
receive re-entry through the existing mx/plugin wake path; it must not be lost
when the NIC is depleted. Where mx.rxQuantum requires yielding during traffic,
Zutcp requests wake through the same interface; the raw receive loop does not
return merely because its internal processing batch finished. No extra worker
pair, competing scheduler callback or same-owner packet handoff is introduced.

The public implementation now exposes `rx()`/`wake()` with named `Params::spin`
(default 1000). The former nonblocking receive entry and public readiness FD are
removed. Kernel tests exercise zero-spin blocking, queued/concurrent wake pulses,
epoll-entry races, continued processing after packet readiness and active-callback
wake. Stack integration must delegate to this implemented pair.

Internally, query all four ring mappings, preserve acquire/release publication
and keep descriptor release distinct from backing retirement. Multiple hardware
Rx queues share the registration with their required ring pairs and dedicated
shares of the Rx reserve; Tx currently uses queue zero. Whole-interface selection
must not silently ignore other queues. Kernel queue bookkeeping stays private.

#### Independent prerequisite

The thin backend's executed tests cover ring wrap/publication, reserve exhaustion,
contended/off-owner recycling, kernel mask classification, multi-queue veth,
actual CQ completion, late returns and independent raw packet processes. Complete
the current-source ASan follow-up in the checkpoint before accepting the refreshed
prerequisite. Do not carry forward the removed adapter/registry test counts.
Veth establishes software-copy correctness; it establishes no physical DMA or
performance claim. Direct BPF syscalls and guarded rtnetlink attachment remain
the selected implementation, without libxdp/libbpf or an external loader.

### OQ-4: Peer extension profile

Implementation scope remains SACK, timestamps/PAWS, window scaling, DSACK, RACK-TLP, ECN, and TCP Fast Open. The author selected **OQ-4.B**: none of these peer extensions is mandatory for connection establishment. The table retains OQ-4.A as a considered, unselected alternative.

| Mechanism | OQ-4.A: require SACK and timestamps | OQ-4.B: optional peer extensions |
| --- | --- | --- |
| SACK | Advertise permission and require it from the peer; refuse unsupported connections with a specific local diagnostic. | Advertise permission; use SACK when available and cumulative-ACK recovery otherwise. |
| Timestamps/PAWS | Offer timestamps and require negotiation; use PAWS and timestamp RTT handling. | Offer timestamps; if absent, use timestamp-free RTT/retransmission rules and do not assume PAWS protection. |
| Window scaling | Offer and use when negotiated. An absent option means scale zero, not connection refusal. | Same. |
| DSACK | Generate/process duplicate reports under SACK rules; do not require the peer to generate them. | Same when SACK is enabled. |
| RACK-TLP | Local recovery strategy, enabled on every accepted connection because SACK is required. Keep timeout/persist behavior needed for progress. | Use with SACK; implement separate loss recovery for connections without SACK. |
| ECN | Offer/negotiate support and use only when negotiated. Absence does not reject the connection. | Same. |
| TCP Fast Open | Support cookie/data exchange and use when available and requested by the application. Retain ordinary establishment if absent or declined. | Same. |

OQ-4.A eliminates the no-SACK recovery path and makes timestamp protection available on every accepted connection. It narrows interoperability to peers permitting those features; a configured modern peer with either feature disabled cannot connect. This is a supported profile decision, not input rejection solely for syntactic conformance.

OQ-4.B admits peers without those extensions, with additional recovery, RTT ambiguity, and sequence-lifetime paths to implement and verify. Verify fallback recovery, RTT handling, and sequence-lifetime behavior; the implementation must not assume SACK or PAWS when negotiation omits them. Apply and verify the timestamp-free operating rule in DP-13.

RACK-TLP is not separately negotiated with the receiver. It requires SACK and local per-transmission timing, but does not require the wire TCP Timestamp option. DSACK is not a separately negotiated capability bit either. [RFC 8985](https://www.rfc-editor.org/rfc/rfc8985.html#section-4). Window scaling and timestamps have their own handshake rules. [RFC 7323](https://www.rfc-editor.org/rfc/rfc7323.html). TCP permits basic interoperability without these common options, so requiring them must be documented as this implementation's selected peer profile. [RFC 9293](https://www.rfc-editor.org/rfc/rfc9293.html#section-3.2.1).

In both profiles, parse options with bounds sufficient for integrity and safe operation, accept supported encodings without conformance-only policing, and skip unsupported optional options where their wire format permits it. Do not confuse offering an option with successful negotiation. Preserve packet-buffer retransmission and bracketing recovery; selecting a peer profile does not reopen those decisions. Peer extension negotiation starts at the TCP conversion stages, not the first intermediate-protocol milestone.

**OQ-4 resolved: Option B.** Accept absent SACK/timestamps without an extension-based connection refusal. Use SACK and RACK-TLP when available; supply cumulative-ACK loss recovery when SACK is absent. Use timestamp RTT handling and PAWS only when negotiated, with timestamp-free RTT/sequence-lifetime handling otherwise. Window scaling defaults to scale zero; DSACK processing/generation follows SACK availability, and ECN/Fast Open absence uses ordinary operation. DP-13/14 specify negotiated and extension-absent behavior, including timeout/persist and Fast Open fallback; verify both paths without assuming optional features were enabled.

### OQ-5: Integrate through ZiMxPlugin

**Selected integration boundary.** Zutcp implements `ZiMxPlugin` as declared in [ZiMultiplex.hh](../../../zi/src/ZiMultiplex.hh) and dispatched by [ZiMultiplex.cc](../../../zi/src/ZiMultiplex.cc). Do not introduce the earlier Hub::utcp boolean or dual-adapter design. Zi and Ztcp remain frozen; Zutcp encapsulates transport state and lifecycle within the existing plugin interface under DP-1. Ztls packet output is part of the implemented baseline; the recorded incremental Rx execution supplies the separate receive prerequisite. Register the plugin on mx while stopped, then create dependent allocators through mx's factory, all before start and I/O use. Registering after allocator creation would leave those existing allocators on the no-plugin builtin path. Keep the plugin fixed while its factory-created allocators or I/O depend on it. Preserve the upper-layer client/server, TLS, stream, allocation, and connection callback contracts.

The inspected interface supplies the responsibilities that previously appeared open:

* `ZiMxPlugin::allocator(Zi::IOBufType::T type, unsigned size, unsigned align, unsigned count)` returns `Zi::IOBufPlugin *`, a backing provider rather than an IOBufAllocator. Handle RxUDP, TxUDP, RxTCP and TxTCP, using each request's geometry and desired buffer count, separate reserves, and intrusive recycling. There is no headRoom argument in this hook; keep framing headroom/tailroom in the existing layer geometry. Use the plugin's `mx()` accessor for its existing scheduler/configuration context.
* `mx->allocator<Type, Buf, Size, Align, HeapID, VHMaxSize, Grow>(count)` registers the adapter while stopped. With a plugin installed, the factory calls `plugin->allocator(Type, Size, Align, count)` only for RxUDP, TxUDP, RxTCP and TxTCP. App, RxTLS and TxTLS use the builtin allocator on either backend. VHMaxSize is VHeap policy and Grow is heap growth policy. Use public allocator fields for size, framing geometry, type and mux association.
* `start()` and `stop()` are idempotent plugin hooks with completion through `mx()->pluginStarted(StartResult)` and `mx()->pluginStopped(StopResult)`, where each result is `ZuUnion<void, ZeException>`. Mx starts its scheduler before invoking plugin start and waits for completion on the scheduler control thread. During shutdown mx performs its connection/listener stop sequence, invokes plugin stop, and waits for its completion before stopping the scheduler and final cleanup. Respect the interface's Rx-owned runtime work through the existing dispatchers and perform three-phase teardown asynchronously; do not block an I/O shard or signal pluginStopped before backend work/backing use retires.
* `listen()` and `stopListening()` use existing local addresses, ports, callbacks, receive allocator, and options. `connect()` and `udp()` additionally receive `ZiIPType::T ipType`, local/remote addresses and ports. Callback types remain ZiListenFn, ZiFailFn, and ZiConnectFn; the latter returns the application's ZiConnection from ZiCxnInfo. Keep the passed receive allocator and options rather than inventing an upper-layer transport API.
* `send(ZiConnection *)` consumes the connection's Tx context on Tx. `ZiConnection::send()` dispatches to this plugin hook when installed. Use `ZiConnection::txContext()` only on Tx and `rxContext()` only on Rx; preserve callback, local-send-result, and buffer-retirement semantics. A NIC completion must not become a peer acknowledgment.
* `disconnect(ZiConnection *, bool peer)` and `close(ZiConnection *, bool peer)` are pure virtual Tx hooks for graceful draining and abrupt close. ZiConnection's owner-directed entry points delegate before kernel handling and preserve peer. Implement plugin-owned transport shutdown, once-only notifications and safe retirement through these existing hooks; see resolved DP-1.
* `rx()` runs on mx's Rx thread until woken or `mx()->rxQuantum()` packets have been processed; `wake()` is callable from a non-Rx thread and causes rx to return. Mx already installs its scheduler wakeFn, dispatches rx/wake to the plugin, and re-queues servicing through wakeRx. Use these hooks and the existing default/validation rather than adding another scheduler, wake owner, or quantum setting.
* Implement the inherited `Ztc::Mx` connection/queue enumeration, watch/unwatch, and telemetry obligations. With a plugin, mx's allCxns/watch/unwatch delegate to it; allQueues adds the plugin queues to the scheduler queues. Do not report the same connection or scheduler queue twice.

Keep provider and buffer lifetimes consistent with the factory: the adapter owns a ZmRef<IOBufPlugin>, mx holds the plugin reference, and allocator objects survive stop until mx destroys its allocator list. Complete all buffer callbacks before destroying backing providers or unmapping UMEM. Registration, allocator factory calls, and startup are serialized by the application while stopped. The existing plugin setter and allocator factory assert that stopped-state precondition; neither retrofits already created allocators.

#### Required Ztc::Mx telemetry and observability implementation

ZiMxPlugin inherits [Ztc::Mx](../../../zi/src/ZtcMx.hh). Implement all six inherited virtual functions in addition to the main transport functions; satisfying listen/connect/send/rx alone is insufficient:

| Required member | Implementation obligation |
| --- | --- |
| `TelKey telKey() const` | Supply the telemetry key for the plugin's mx view, consistent with its owning mx and the ownership keys used for its connections/queues. |
| `void telemetry(Ztc::MxTelemetry &data) const` | Populate the existing mux telemetry model from mx's scheduler, configuration, and lifecycle context. Do not invent another schema or omit this method because packet I/O bypasses kernel sockets. |
| `unsigned allCxns(AllCxnsFn fn) const` | Enumerate the plugin's live `Ztc::Connection` objects and return the enumeration count. Mx delegates this view to the plugin when installed. |
| `unsigned allQueues(Ztc::QueueMgr::AllFn fn) const` | Enumerate the backend's observable `Ztc::Queue` objects with consistent ownership and capacity/occupancy units. Mx adds its scheduler queues separately, so the plugin must not enumerate those again. |
| `void watch(AddCxnFn add, DelCxnFn del)` | Retain and deliver connection-add/remove notifications at the corresponding registry publication/removal points. Mx delegates subscription to the plugin. |
| `void unwatch()` | Remove the subscription and honor its lifetime during teardown; callbacks must not reach a destroyed subscriber. |

Each enumerated connection also supplies the `Ztc::Connection` key and `telemetry(CxnTelemetry &)`, and each enumerated queue supplies the `Ztc::Queue` key and `telemetry(QueueTelemetry &)`. Reuse the vocabulary in [ZtcMx.hh](../../../zi/src/ZtcMx.hh) and [ZtcQueue.hh](../../../zm/src/ZtcQueue.hh). Connection snapshots must describe the user-mode transport's endpoints, traffic, and buffering; kernel socket queries are not a substitute for backend state. Keep keys and objects valid during enumeration/watch callbacks using the framework's established lifetime and observation conventions, without moving mutable protocol work onto an observing thread.

Add integration verification for inherited-interface completeness, mux/connection/queue snapshots, enumeration counts and uniqueness, watch add/remove delivery, unwatch, and shutdown with an observer attached. Verify allocation plumbing through mx's actual factory as well: registration precedes factory creation, explicit and default counts reach the correct backing providers unchanged, independently sized/count-configured pools preserve their requested capacities, initial plugin allocation/free flags are preserved, Rx growth/free routes through ZmVHeap while Zutcp writers respect fixed Tx capacity and reject invalid backing before submission, and final callbacks precede provider destruction. Existing generic plugin-backing tests in [ZiIOBufTest.cc](../../../zi/test/ZiIOBufTest.cc) exercise both initial and growth callbacks; add backend-specific coverage rather than changing their generic growth expectations.

Phase 1 consolidates the native transport into `Connection`, including all surviving receive/transmit state formerly held by `Stream`; the plugin maps that connection beneath ZiConnection. There is no separate stream object or API. Preserve the agreed early-data ordering for the native interface and existing callback expectations of upper layers. This integration change does not put encryption back into Zutcp: unchanged Ztls supplies TLS above the selected mx transport.

**Connection association:** Active connect associates the application's
`ZiConnection` with a `Zutcp::CliCxn`; passive accept associates it with a
`Zutcp::SrvCxn`. Both specialize the same consolidated `Zutcp::Connection`,
which has a `ZiConnection *mxCxn` data member. Once the application connection
exists, Zutcp sets `cxn->mxCxn = mxCxn` and `mxCxn->plugin(cxn)`, where `cxn`
points to the common `Zutcp::Connection` base, before callbacks or I/O can use
the association. The plugin context identifies that existing transport owner;
do not introduce a parallel Link/Connection adapter. Every connection-directed
`ZiMxPlugin` callback navigates directly from its `ZiConnection *` through
`plugin()` to the stored `Zutcp::Connection *`; every callback into Zi navigates
through `cxn->mxCxn`. No hash/tree lookup or separate association table is used
in either direction. The raw pointer does not
add ownership: fence queued Rx/Tx work and clear the association before either
object can be destroyed, using the existing owner-directed teardown contract.

The first deliverable remains independently tested Zpkt followed by the copied/renamed/stripped Zutcp client/server over veth, with TCP-aligned IP carriage and the retained intermediate payload before complete TCP sequence/state conversion. Add the ZiMxPlugin implementation in the staged conversion/integration plan without making kernel TCP interoperability a prerequisite for that first milestone. Validate the eventual plugin through existing Ztcp/Ztls applications and external integration fixtures without changing those modules.

### OQ-6: Vertically sliced protocol conversion

**Selected phasing principle.** Each Zutcp phase builds on the previous phase and ends with a working client/server exchanging application data over Zpkt using that phase's protocol. The intermediate protocol evolves toward TCP; the final slice establishes TCP interoperability. A completed codec, recovery engine, or plugin in isolation does not complete a phase. Each phase includes the necessary endpoint integration, ownership, diagnostics, and end-to-end verification.

**Invariant in every slice:** Preserve copied Rx/Tx state ownership while executing directly on mx's corresponding I/O threads. A slice is incomplete if it accesses another shard's state directly or moves sender recovery onto Rx. Extend the ownership/handoff map alongside each port and exercise it in the working pair.

Most transport work is a port or adaptation of mechanisms already present in Zquic. Identify the retained implementation first, then change its semantics and signaling as needed for TCP. ACK ranges, stream offsets/reassembly, flow control, RTT/loss timers, congestion control/pacing, ECN, and early-data machinery are starting points, not missing facilities to recreate. Their QUIC wire formats and rules are not automatically TCP-compatible. TCP-specific work includes, for example, PAWS, the window-scale option, DSACK semantics, and Fast Open cookies. Early-data behavior retained after TLS deletion must be assessed separately from the original TLS-dependent machinery.

The previous OQ-6.A/B ordering alternatives are retired. The adopted eight slices remain cumulative working-pair milestones. The latest author clarification supersedes the earlier phase-1/phase-2 thread-binding transition: Zutcp always runs on mx's I/O owners. Do not maintain intermediate protocols as parallel production modes.

#### Prerequisites — Recorded baseline and corrected raw-backend refresh

The working-source snapshot, verbatim copy and case-preserving rename are complete.
Their manifests and baseline runtime results are linked in the current checkpoint.
Preserve the 67-file baseline and original Zquic source; do not repeat the copy.
Refresh the thin backend's ASan build and raw kernel/pool tests after the recorded
utility compile repair (now completed), then continue phase-1 feature stripping and adaptation.
Zi object/provider composition, mx scheduling and transport-pressure/lifetime
checks belong in Zutcp's subsequent working pair. The required internal
spin-before-epoll receive loop and wake tests remain a raw-backend gate.

#### Phase 1 — Copied-and-stripped protocol over Zpkt

**Reuse and change:** Retain owner-directed connection dispatch, connection-ID routing, packet numbers, ACK ranges, recovery, congestion control, and applicable integrity checks from the renamed copy. Exclude copied QIR references; delete encryption/protection, TLS/CRYPTO handshake machinery and migration. Consolidate `Stream` into `Connection` now: remove the distinct types/objects, stream identifiers and lookup, stream-count configuration, stream factories and callbacks. Reassembly, receive credit, Tx retention, send/receive APIs and lifecycle belong directly to the connection, preserving their Rx/Tx ownership. Preserve the separate QIR implementation/tests in Zhttp. Implement OQ-1.A's plaintext transport parameters and Initial/response/ACK establishment. Carry that payload through Zpkt using IP protocol TCP, the TCP base header with endpoint ports and a valid TCP checksum, and the configured network-mask selection. Require ACK evidence for the server response before server establishment and opening its initial send budget. Connect the connection application-byte path to fixed UMEM backing using the agreed headroom/tailroom layering, without redundant plaintext-to-wire staging after encryption is removed.

Use the existing UMEM pool/provider and control-buffer wiring needed for the Zpkt carrier. Preserve buffer ownership and the copied protocol behavior. Extensive admission, saturation, fairness and resource-driven retry work in the detailed design is subsequent work, not an additional Phase 1 exit gate.

**Working result:** Native client and server exchange bidirectional application bytes over veth/Zpkt using IP protocol TCP, its base header/ports/checksum and the retained Initial/ACK payload, through the consolidated `Connection`, with no separate `Stream` concept. Execute protocol Rx/Tx directly on the corresponding mx I/O owners configured through ZiMxParams, removing the copied independent Zutcp rxThread/txThread selectors. Preserve owner-directed Rx/Tx evidence and retained-buffer handoffs. This is the first Zutcp deliverable. It includes the TCP-aligned carriage foundation; complete TCP sequence/state/window semantics and interoperability remain later slices.

**Exit evidence:** Pass the retained unit regressions and the native IPv4/IPv6 application-byte pair, including existing setup-loss/duplication and clean shutdown checks. Verify direct mx Rx/Tx ownership, required backing handoff and absence of TLS/crypto, UDP and separate Stream/Link owners. Preserve the copied ACK/loss, congestion and flow-control behavior; repair only conversion regressions. Record this veth milestone without adding new resource-pressure, performance or hardware gates. The later transport slices carry their own protocol and interoperability validation.

#### Phase 2 — The same working protocol through ZiMxPlugin

**Reuse and change:** Map the consolidated native `Connection` beneath ZiConnection through ZiMxPlugin. Reuse its allocator, lifecycle, listen/connect, send, rx/wake and scheduler contracts; implement all inherited Ztc::Mx observation functions. Keep phase-1 protocol/recovery behavior and mx Rx/Tx placement while extending application integration. Preserve only the handoffs required between Rx-owned and Tx-owned state; phase 2 introduces no thread migration or separate Zutcp thread settings.

Use `CliCxn` and `SrvCxn` for connect and accept respectively, with the
`Connection::mxCxn` / `ZiConnection::plugin()` association specified in OQ-5.
The role rename, common association, live connect/accept and receive/close
pointer dispatch are implemented. The live mapping checkpoint verifies both
establishment paths, explicit local ports and owner-directed retirement, including
active stop and cancelled setup. The Tx-context checkpoint adds registered-buffer
submission and a bidirectional byte exchange through Zi contexts. State publication,
observation and both application fixtures are verified. Phase 2 exit evidence is
recorded in the TLS/application checkpoint at the top of this plan. UDP remains
explicitly unsupported.

Verify multiple mx allocator-factory requests with different application geometries and counts, including explicit count forwarding and the current default, plus the separate transport control pool. Preserve their independent capacities and recycling through plugin lifecycle, telemetry, and shutdown.

**Working result:** Client/server fixtures using existing Ztcp and Ztls APIs communicate through the intermediate Zutcp protocol, after the separate Ztls packet-output and incremental receive migrations. That migrated Ztls supplies TLS above this transport even though the intermediate transport itself has no encryption. Keep the native pair working too; both use the same transport implementation.

**Exit evidence:** Run both application paths over veth. Verify protocol processing, callbacks, and timers execute on the configured mx I/O owners; ensure no stale protocol-thread settings or dispatch targets remain. Verify registration before allocator creation/start, Tx/Rx affinity, local-send-result semantics, buffer/provider lifetimes, asynchronous start/stop, telemetry counts/keys, watch/unwatch, and shutdown with an observer attached. The equivalent fixture without a plugin continues to use kernel transport. Carry these integration checks forward through every later protocol slice.

#### Phase 3 — Port acknowledgment and retransmission to byte sequence space

**Reuse and change:** Adapt existing stream offsets/reassembly, ACK-range tracking, retained sends, RTT estimation, and loss recovery to TCP-style byte sequence ownership and acknowledgments. Carry the changed fields in the intermediate envelope while keeping the working bootstrap. Replace packet-number-based delivery evidence where it no longer applies; TCP retransmissions retain byte sequence identity rather than acquiring a new identity for the same bytes. Preserve the useful recovery/diagnostic structure instead of introducing a second transport engine.

Use DP-5's buffer:packet 1:1 layout and keep acknowledgment bookkeeping separate from backing lifetime. Retransmit retained covering packet ranges for unaligned missing ranges, pairing each header with its original payload slice without changing the application skip field. Retain partially acknowledged backing, tolerate duplicate edge bytes, and update headers only after preceding NIC use retires. Port cumulative-ACK loss recovery and RTO behavior so operation does not depend on SACK or timestamps. Selective range behavior can remain in the intermediate protocol pending the next slice's TCP adaptation.

**Working result:** The same client/server pair delivers ordered bytes under byte-based acknowledgments and packet-granularity retransmission over the intermediate wire format.

**Exit evidence:** Inject loss, duplicates, reordering, partial ACKs and ACK loss. Verify exact application delivery, retained-buffer bounds, sequence accounting, RTT behavior, and independent NIC/peer retirement. The unchanged application/telemetry fixtures from phase 2 continue to work.

#### Phase 4 — Port flow control and connection lifecycle

**Reuse and change:** Adapt existing receive limits/backpressure to TCP's advertised byte window, including reopening and zero-window persist. Port stream completion/reset and connection lifetime handling to TCP FIN/half-close/reset semantics, including their sequence-space effects. Adapt establishment toward SYN/SYN-ACK/ACK semantics within the intermediate envelope and remove dependence on connection IDs where endpoint-based demultiplexing replaces them. Keep each transition wired through both endpoints and the existing application callbacks.

**Working result:** The pair connects, transfers bidirectionally, pauses/resumes for receiver pressure, half-closes, resets, and reconnects using TCP-oriented connection semantics carried by the intermediate protocol.

**Exit evidence:** Test zero windows/reopening, lost setup and close messages, simultaneous activity, reset, repeated endpoint reuse, outstanding frames during close, and safe sequence lifetime handling. Preserve once-only notifications and bounded, asynchronous teardown. Retain working recovery from phase 3.

#### Phase 5 — Port selective acknowledgment and RTT handling; implement TCP option semantics

**Reuse and change:** Port existing ACK-range and receive-reassembly logic to TCP SACK block semantics and sender bookkeeping; implement DSACK duplicate reporting and SACK-reneging retention. Adapt existing receive-window accounting to negotiated window scaling. Reuse RTT sampling/timing infrastructure while implementing TCP timestamp exchange and PAWS. Represent the necessary negotiation/fields in the evolving intermediate envelope until final wire conversion. Existing internal send timestamps are not the TCP timestamp option or PAWS.

**Working result:** The same pair transfers and recovers with SACK, DSACK, scaled windows, and timestamps/PAWS semantics, each enabled or absent according to OQ-4.B.

**Exit evidence:** Run enabled/absent combinations through the actual endpoints, including SACK holes/reneging, duplicate reports, scaled/unscaled window limits, timestamp wrap/old segments, and cumulative-ACK/timestamp-free fallback. Verify these paths with application traffic rather than only option-codec tests.

#### Phase 6 — Port loss probing and congestion signaling

**Reuse and change:** Adapt the existing time-based loss detection, send history, RTT timers, probing, congestion control, and pacing to RACK-TLP. QUIC PTO is a starting mechanism to adapt, not already TCP TLP. Keep RTO and persist. Port existing ECN marking, accounting, and congestion response to TCP negotiation and feedback semantics; preserve useful path machinery when deleting migration-related facilities. Do not recreate ECN as if Zquic lacked it, or retain QUIC ACK_ECN counters as TCP wire feedback.

**Working result:** The pair recovers tail loss and reordered traffic using TCP-oriented recovery and responds to congestion marking through the intermediate protocol. It also works without ECN and, where SACK is absent, through the selected cumulative-ACK recovery path.

**Exit evidence:** Exercise tail/multiple loss, reordering, spurious retransmission, timer cancellation during close/reuse, CE marking, feedback, and congestion response. RACK uses local send-time information and does not depend on negotiating the TCP timestamp option. All previous application, ownership, and lifecycle checks still pass.

#### Phase 7 — Port early-data delivery to Fast Open semantics

**Reuse and change:** Reuse the retained application early-data ordering, buffering, and duplicate-suppression facilities where applicable. Implement TCP Fast Open cookies, establishment-data sequence accounting, acceptance/rejection, and ordinary-handshake fallback. Do not describe TLS-dependent QUIC 0-RTT authentication as a reusable TCP cookie implementation. Carry Fast Open semantics through the current intermediate setup messages before the final TCP encoding.

**design-1-3 resolution — Preserve application-owned early-data eligibility.** Port Zquic's existing default-off policy: Hub::earlyData and Hub::allowEarlyStream deny early transmission by default, while Hub::maxEarlyData defaults to zero for receive acceptance. Preserve the applicable application hooks and explicit authorization for the connection when adapting them to Fast Open; replace TLS ticket/key prerequisites with the required TCP cookie/establishment mechanisms. Transport availability alone must not enable early application data. Eligibility and replay safety belong to the application, which can authorize replay-safe data or use its own transaction deduplication. Zutcp does not implement transaction deduplication or promise once-only execution across connection incarnations. Preserve this policy through native/plugin operation without changing Ztcp/Ztls.

Port the existing early-stream policy tests: default denial leaves data queued, explicit permission permits early transmission, and rejection preserves data for ordinary delivery. Add Fast Open cases distinguishing connection-local retransmission suppression from replay on a new connection; when application authorization is absent, queued data waits for ordinary establishment. Keep these checks in the working phase-7 pair and carry them through final interoperability.

**Working result:** The pair delivers early application data when accepted and completes ordinary establishment when early data is unavailable or rejected, preserving one accept/stream creation and data delivery.

**Exit evidence:** Test first contact, accepted subsequent early data, stale/rejected cookie, lost/duplicate setup messages, failed early-data attempts, and disabled Fast Open. Confirm accepted data may precede connected(), and neither fallback nor retransmission delivers bytes twice.

#### Phase 8 — Complete TCP wire conversion and interoperability

**Reuse and change:** Encode the preceding slices' connection, acknowledgment, window, recovery, option, ECN, and Fast Open behavior in TCP headers/options over IP/Ethernet. Replace remaining intermediate bootstrap/frame/parameter representations and classifier assumptions with their TCP equivalents. Complete checksum, segment-size/option-space, sequence-wrap, demultiplexing, and endpoint-lifetime details that depend on the final wire representation. Delete obsolete intermediate codecs/state and their replaced tests; maintain one production protocol implementation.

Wire-dependent work can begin in earlier slices where it simplifies their implementation, provided every slice still ends with a working pair. This phase is the complete TCP interoperability acceptance point, not a requirement to defer all TCP header work until the end.

**Working result:** The accumulated client/server implementation speaks interoperable TCP. Existing native and Ztcp/Ztls application fixtures continue to work, and either endpoint can be replaced by a kernel TCP peer.

**Exit evidence:** Run the selected independent-peer interoperability scenarios. Verify Zutcp client → kernel server and kernel client → Zutcp server over single-host veth loopback, plus Zutcp → Zutcp on veth and physical Ethernet. Exercise enabled/absent extension paths, data integrity under loss/reordering, advertised-window pressure, Fast Open fallback, FIN/reset, connection reuse, telemetry and clean shutdown. Check actual integrity and operation rather than input rejection solely for conformance. Capture packets to confirm standard TCP signaling and absence of intermediate framing.

#### Measurements carried through the slices

Collect functional throughput/latency and buffer-pressure observations from the first working pair onward so regressions can be located. Once the final protocol is interoperable, compare short FIX traffic against kernel TCP using equivalent framing, affinity, scheduler/wait settings, reserve geometry, connection counts, and NIC/offload settings. Measure latency distributions, throughput, CPU use, drops, and reserve pressure. Veth results establish functionality; physical-NIC runs evaluate the intended deployment path. Trace userspace backing identity separately from kernel/driver capability.

Use OQ-7's Clang release-build profiling and optimization methodology for tuning and performance evaluation. Performance tuning is not a substitute for a vertical slice's working protocol, and OQ-6's final result is the interoperable transport rather than an isolated benchmark deliverable.

### OQ-7: Clang release profiling, optimization, and equivalent configuration

**Selected performance posture.** Here, profile-guided optimization means the author and agent use profiles collected with -pg from Clang release builds to decide and evaluate source-code and configuration changes. It does not prescribe compiler feedback-directed optimization or a profile-use rebuild pipeline. Do not set hard CPU budgets, throughput targets, or latency-percentile acceptance thresholds at this stage. Report CPU use, throughput, and latency distributions as observations that guide changes, rather than pass/fail limits. The motivating improvement over kernel TCP remains a hypothesis to measure.

#### Configuration derived from Zquic::HubParams

Use [Zquic::HubParams](../../../zquic/src/Zquic.hh) as the parameter/getter/default/initialization model for applicable resource, flow-control, idle/heartbeat, ECN and error settings. Remove copied independent rxThread/txThread selectors in phase-1 adaptation. ZiMxParams exclusively configures the threads running Zutcp in every phase. Equivalent configurability does not retain QUIC-only settings.

Replace maxStreams* limits with maxCxns connection-count equivalents. TCP connections each have one bidirectional stream; configuration must limit connections rather than expose obsolete multiplexed-stream counts. These are local resource/admission controls, not a new TCP wire negotiation. DP-13 specifies the adopted maxCxns/maxPendingCxns names, defaults, instance scope and slot accounting for active establishment, accepted connections and failure/close retirement. Do not mechanically preserve a simplex/duplex distinction that has no corresponding TCP connection meaning.

Remove settings for deleted TLS/ALPN, migration, and other excluded facilities. Adapt packet-size controls to the selected Ethernet/IP/TCP geometry instead of retaining a misleading maxUDP setting. Keep mx's existing allocator geometry/count factory and rxQuantum as their configuration sources, and Zpkt-owned ZmRing-style configurable spinning before blocking in epoll. Avoid duplicate controls for the same setting. Throughout the phases, the params object configures the native transport and its ZiMxPlugin integration without separate protocol-thread selectors; it does not revive the superseded Hub::utcp switch and consumes the completed Ztls Tx and incremental Rx prerequisites before phase 2.

Exercise applicable configuration in the working client/server slices, including connection-limit admission and capacity recovery after failure/close. Record effective HubParams, mx, and backend settings with profiles and benchmark results so tuning remains reproducible. Backend selection remains fixed for the mx lifetime as already decided.

#### Profile, inspect, optimize, and remeasure

Use a separate profiling build for Clang release measurements through [z.config](../../z.config), using -L for Clang and -p for -pg profiling; release is the default there. Keep the active development/acceptance build in Clang/debug/ASan mode. Run representative client/server workloads and inspect the resulting profiles together to identify expensive functions, call paths, and avoidable work. Use that evidence to change code or configuration, rebuild, rerun the workload, and compare results. Preserve the dedicated Rx/Tx ownership model and zero-copy contracts while optimizing.

Exercise short FIX order/execution and market-data messages across the Rx/Tx pair, relevant connection counts, request/response, and sustained/bursty streams. Include recovery and control activity. Record compiler, source revision, target architecture, flags, workload, runtime settings, profile artifacts, and the rationale and measured effect of each optimization. Compare against the kernel backend with equivalent application framing and documented build/execution settings; separate veth functional observations from physical-NIC measurements.

Use profiles to locate work and comparable release measurements to assess the resulting changes. Record whether each measurement includes -pg instrumentation so its overhead is not confused with a transport difference. Follow [BUILD.md](../../docs/BUILD.md): configure through z.config and perform clean top-level rebuilds when switching build modes. Keep sanitizer correctness runs separate from release performance measurements. No llvm-profdata merge, compiler profile ingestion, or new compiler-PGO build mode is required by this decision.

**Acceptance at this stage:** Deliver reproducible -pg profiles, author/agent analysis, source/configuration optimizations supported by those profiles, and before/after release measurements, with the functional client/server checks and active Clang/debug/ASan acceptance still passing.

### Selected TCP interoperability testing

**Author clarification:** Interoperability validation means running Zutcp against an independent TCP implementation, analogous to QIR's real implementation-to-implementation matrix. A scripted packet generator/assertion tool alone does not meet that requirement. The previously adopted packetdrill work is therefore withdrawn: do not build its adapter, patch, scripted suite or tool-pinning workflow for this project.

[Packetdrill's documented execution model](https://github.com/google/packetdrill#packetdrills-design) replays timed scripts, injects packets and verifies outputs. In remote mode its wire server injects/sniffs packets and prevents its kernel TCP from processing the test traffic. It is an independent behavioral test tool, but that does not make its scripted wire endpoint an independent TCP implementation. [QIR](https://github.com/quic-interop/quic-interop-runner) instead pairs actual implementations. This distinction, rather than tool quality, determines selection here. Packetimpact and IxANVL remain unselected; do not substitute another scripted conformance harness for the requested peer interoperability.

Retain the already selected Linux kernel TCP peer over single-host veth loopback, with Zutcp as both client and server. The peer uses ordinary kernel sockets; Zutcp uses its native/plugin endpoint backed by actual Zpkt packet I/O. Verify backend identity so a successful kernel-to-kernel exchange cannot be mistaken for Zutcp coverage. Preserve reserved ports, static neighbors, endpoint steering and unrelated kernel services. These tests begin when a slice emits peer-compatible TCP; phase 8 completes the standard wire transition. Native Zutcp-to-Zutcp pairs remain the working gates for intermediate protocols and deployment topology checks.

Build the interop runner around complete application transfers and connection lifecycle, exchanging sequence-tagged/checksummed payloads through the real endpoints. Exercise both roles, concurrent/short/bursty transfers, FIN/half-close/reset, loss/reordering, receive-window pressure, enabled/absent negotiated extensions and TFO authorization/fallback where supported by the peer. Use peer configuration and controlled network faults to obtain those scenarios; the peer's actual TCP state machine generates its packets. Preserve independent unit/native integration coverage for exact internal algorithm behavior; a successful peer transfer does not by itself prove every recovery branch or conformance rule.

Record the peer OS/kernel build, effective TCP settings/features, Zutcp/backend revision and configuration, test roles/scenario and packet traces. Report unsupported peer features explicitly rather than claiming they were tested. Linux supplies one independent peer implementation; multiple kernel versions/configurations add coverage but do not constitute multiple independent stacks. No four-peer matrix is claimed. Additional independent peers can extend the same application-level runner if separately selected; no unspecified peer/tool is an implementation prerequisite.

Alipay TLDK remains a reference for user-mode TCP implementation work, not an adapter to port or a selected execution peer. No public source for Alibaba Cloud LUNA is assumed. There is no remaining packetdrill/TLDK test-adapter inspection or pinning task.

Follow [BUILD.md](../../docs/BUILD.md): external-peer drivers/assertions live in zutcp/interop; isolated self-tests in test; native networking/end-to-end tests in itest; independently usable endpoint/fixture tools in util. Repository-owned drivers use ZuTest/ZuTestUtil, emit TAP and run through make test. The existing kernel socket utility and shared fixture provide the independent peer without production POSIX emulation, Ztcp/Ztls edits or a new test-framework dependency.

### File mapping and verification discipline

The copied `ZutcpPacket`, `ZutcpFrame`, `ZutcpCrypto`, `ZutcpPath`, `ZutcpLink`, `ZutcpCliLink`, `ZutcpSrvLink`, `ZutcpSock`, `ZutcpStream`, `ZutcpRecovery`, `ZutcpSched`, and buffer helpers are the initial change map, not a requirement to retain obsolete QUIC file boundaries. Remove crypto files after their callers are stripped; retain reusable scheduling/recovery pieces where their behavior still applies. The subsequent unified file inventory specifies the new Zpkt/plugin declarations, source/header files, tests and build/documentation changes. Inspect `configure.ac`, top-level/module `Makefile.am` inputs, and `z.config` for actual registration needs; do not assume every candidate must change. Ztcp and Ztls sources remain outside the modification set.

Follow the module roles in [BUILD.md](../../docs/BUILD.md): test for isolated unit/self-tests; itest for networking/setup and native complete endpoint-pair integration tests; interop for tests specifically exercising third-party implementations or conformance frameworks, including the independent kernel TCP peer; util for reusable tools/scripts; and bench for measurements. Preserve the stated traversal of src, test, util, itest, then other directories in dependency order. Keep external-framework dependencies out of native itest drivers by putting the corresponding tests in interop. Repository-owned unit/integration drivers emit TAP through ZuTest/ZuTestUtil and run under their directory's make test target; external harness scripts may remain native. Retain the veth smoke test throughout the conversion, updating it to the current protocol rather than requiring compatibility with previous intermediate revisions. Use controlled loss/reordering fixtures and deterministic mechanism tests where practical. Check actual integrity and operation rather than adding input rejection solely to satisfy conformance tests.

Build changed libraries before their dependents and build `all` before running the applicable `make test` targets. Retain Clang/debug/ASan for development and acceptance, and apply the REBUILD.md dependency procedure with the ASan override above. Reuse unchanged builds; separate release profiling from correctness validation. Document privileged network setup/cleanup and preserve existing port reservations, neighbors, and unrelated XDP users. Each phase records its evidence and outstanding failures; adoption of the slices does not claim these tests have already run.

## Detailed Implementation Plan

This section expands the adopted slices. It enumerates the intended change set and the contracts/tests to implement; execution follows the author's current authorization to resume. The feature design passed Stage 8 before this section was added. Implementation-readiness results for the updated Registered/stub model are recorded in implementation_readiness_report.md; the specification describes future code changes and verification, not an implemented transport.

### DP-1 — Plugin-owned connection lifecycle and traffic accounting (adopted)

Use the current ZiMxPlugin interface with Zi and Ztcp frozen. ZiConnection::disconnect and close marshal to mx Tx, where disconnect_1 and close_1 delegate to the installed plugin before kernel handling and preserve the peer argument. Implement send, disconnect and close in Zutcp::Stack using plugin-owned transport state; no additional Zi direction flags, admission helpers or lifecycle APIs are required.

Zutcp owns receive closure, Tx availability, graceful draining, FIN/recovery and final retirement on the appropriate mx Rx/Tx owners. Peer FIN closes receive delivery after preceding bytes while the surviving Tx direction remains usable. Graceful disconnect drains admitted transport work under the existing close contract; abrupt close cancels pending work and releases its references. Keep once-only application notification, registry removal, late-work suppression and original-buffer/NIC retirement consistent with the copied owner-directed lifecycle. Never fall through to kernel shutdown/close for a plugin connection.

Trailing sends may reach a disconnecting or closed connection, including setup callbacks that run before plugin dispatch. Once the connection is unable to transmit, discard those sends and release their buffers through the existing context/queue cleanup path. Notify the application of disconnection; resend and recovery are application responsibilities. There is no requirement to fence every setup callback before it executes. Preserve existing ZiTx/Ztcp send guards and queue limits.

ZiConnection::up() exists primarily for telemetry and is not Zutcp's transport-state authority. Zutcp uses its own connection state for transmission, half-close and retirement; no change to up() or the base direction flags is required. Report actual transport state through plugin connection telemetry.

Application producers retain their existing drain responsibilities. Zhttp already postpones close while its pending producers remain, and Ztls orders close_notify before physical disconnect. The plugin drains work admitted to the transport after those existing upper-layer decisions. Do not add generic connection drain holds or modify Zhttp/Ztcp admission and continuation paths for this purpose.

The supplied ZiConnection::rxCall(uint64_t n) and txCall(uint64_t n) hooks update the base call/byte counters used by unchanged Ztcp/Ztls link telemetry. Call rxCall on mx Rx once immediately before each positive receive completion delivering newly accepted ordered stream bytes. Call txCall on mx Tx once for each positive local send-progress result before exposing it through ZiTxContext. Count stream bytes once, including serialized TLS bytes when applicable; exclude packet headers, ACK/control traffic, duplicate bytes, retransmissions and DMA completions. Zero-byte events do not create progress counts. Completion grouping may differ from kernel syscall grouping. Keep packet/recovery counters separate in plugin telemetry, and do not invoke kernel completion functions to update counters.

Implement all inherited Ztc::Mx enumeration, watch/unwatch and telemetry methods alongside the transport hooks. Use current recv notifications and exposed receive/transmit contexts. Verify plugin connection snapshots and unchanged Ztcp/Ztls link traffic fields through the real getters populated by rxCall/txCall.

Exercise public disconnect/close through native and plugin-backed endpoint fixtures: graceful drain, abrupt close, trailing sends discarded after transmission becomes unavailable, new sends after peer FIN while Tx remains usable, outstanding NIC completion, repeated close, stop and once-only notification. Verify mx Tx dispatch, preserved peer indication and original-buffer release. Put isolated checks in zutcp/test/ZutcpPluginTest.cc and real endpoint checks in zutcp/itest/zutcpplugintest.cc. No Zi, Ztcp or Zhttp lifecycle source/test edits are required.

### DP-2 — Per-pool regions and payload-overlay recycling (adopted)

Zutcp derives each physical Tx/control pool's packet size and count from its
provider request and framing budget. The caller owns pool objects and intrusive
links; keep them stable through instance close and final packet return. One
separate Rx pool supplies the entire receive arena. Zpkt computes and checks
strides, region sizes and alignment at creation, then initializes one free head
per pool. A small control pool gets correspondingly sized backing, not full-sized
application slots. Zero-count optional Tx pools never allocate packets.

Reuse the non-sharded alloc_()/free_() contention protocol in
[ZmHeap.hh](../../../zm/src/ZmHeap.hh): claim the atomic head's low bit before reading its
overlaid next pointer, publish the next head, and CAS-push returned canonical
backing. Preserve ordering/alignment and null exhaustion. No sharded branch,
heap fallback, mutex, extra return-node allocation or replacement search algorithm.
Only free payload contains a link, after all application/transport/DMA use ends.

### DP-3 — Zutcp-owned provider list and single creation call (adopted)

Zutcp::Stack owns stable pending Zi providers and their physical pool objects.
Provider creation publishes geometry immediately; raw backing remains unavailable
until start. Link physical Tx/control pools intrusively and supply the separate
Rx pool to `Zpkt::Instance::create(Params, error)`. This single named-parameter call
provisions arenas and kernel resources and installs raw callbacks. Zpkt neither
collects application requests nor creates Zi providers. Metadata-only application
Rx stubs contribute no physical pool to this list.

Complete plugin startup only after the returned instance is ready and its running
MTU agrees with published provider geometry. Normally failure returns null; a
non-ready returned handle means rollback is pending and must be retained through
successful close. Preserve the stable providers for diagnosis/retry. Configuration
and list mutation remain stopped/control-path operations, never packet service.

### DP-4 — Zutcp provider composition over raw pools (adopted)

Zutcp::Allocator implements `Zi::IOBufPlugin` and owns or retains its caller-owned
`Zpkt::BufPool`. Its alloc delegates to `pool.alloc()`; final registered free
returns canonical backing through `pool.free()`. Publish size/headRoom/tailRoom
before Zi creates the adapter. Neither pool inheritance from a Zi provider nor
any Zi buffer/plugin implementation in Zpkt is required.

Zutcp attaches raw received backing to its own original Zi object/receive context.
Accepted Tx detaches metadata; retain any transport recovery allocation lease in
the raw packet record until ACK/recovery retirement. Zpkt's preallocated slot
counter arbitrates that allocation lease and the kernel lease without application
objects, per-packet heap bookkeeping or payload staging. Providers/pools outlive
final releases, including application releases after backend close.
Test this composition in Zutcp; standalone Zpkt tests use raw pointers only.

### DP-5 — MTU-capped packet allocation and contiguous Tx (adopted)

Zpkt provisions raw packet backing from the supplied pool sizes; Zutcp chooses MTU-bounded provider geometry. Zutcp derives the payload limit from requested size and the IP MTU after subtracting the supported IP/TCP overhead. Store the sum of payload capacity, lower-layer header reservation and trailer reservation in provider size. Include Ethernet in headRoom and account for it outside the IP MTU. Use the intermediate framing budget in phase 1.

For a slot base P, headRoom H and tailRoom T, the adapter sets data_() to P, size to the provider size, and skip to H. Writable payload starts at P + H and has capacity size - H - T. Publish the actual header-to-payload wire range within that slot and recycle P through free(ptr). For a 1500-byte IP MTU, 14-byte Ethernet header, 40 bytes of IP/TCP headers and zero trailer reservation, a full-size provider advertises size 1514, headRoom 54 and capacity 1460. A larger header budget reduces payload capacity. Kernel chunk padding remains outside the advertised size.

Use allocator size/headRoom/tailRoom for TxStream geometry. Current Ztcp initializes its stream with these runtime fields and applies the stream's cumulative skip when allocating. Verify rollover and detached/adopted output with capped provider geometry and nonzero headroom. Ztls reserves chunks using TxTCP payload capacity and preserves the initialized skip.

Each registered Tx buffer holds one packet with contiguous lower-layer headers and payload. Zpkt supplies interface MTU/MAC metadata; Zutcp supplies Ethernet framing geometry; Zutcp constructs the complete Ethernet/IP/TCP packet in the reserved space before raw instance submission. Submit the complete wire range in one Tx descriptor with no XDP_PKT_CONTD or XDP_USE_SG requirement. Batch independent packet descriptors where useful. The previous large-buffer header table, K/N header reuse, chunk-split vectors and per-buffer segmentation are deleted from this design.

Ztls packet output is implemented and forms part of the existing phase-2 baseline. TxTLS plaintext is unregistered and record-sized. TxTCP output uses this packet allocator. Before detached application protection, Ztls reserves every packet for that operation and any KeyUpdate prefix. Failed reservation releases the chain and disconnects before application cipher state or wire output changes. Handshake/control output uses a per-record reservation boundary, can retain already-advanced handshake state or preceding complete flight output on failure, and then terminates that session. It then encrypts serial chunks into the reserved packet buffers, completing one TLS record across them before ordered publication. Ztls never needs lower-layer header/MTU knowledge.

Zutcp owns TCP sequence/window/congestion/pacing and recovery; Zpkt owns descriptor submission/completion. Retain each packet's raw allocation lease through TCP recovery, independently of the kernel submission lease. Transport records retain the originating pool and canonical backing after Zi metadata detaches; return the allocation lease only when transport ownership ends. Do not mutate an in-flight header, reuse backing after only a partial ACK, or interpret ring consumption as DMA completion. Retransmit covering original packets at their original TCP byte positions, not newly encrypted/application-appended copies. Native transport wiring of these records passed Phase 3 acceptance; generic fire-and-forget Stack submission alone does not provide recovery retention.

Populate ZiCxnInfo::mps during connection establishment before connected/accepted callbacks can send. Zutcp::Stack reads its retained raw instance's `mtu()` after creation. For TCP, derive the effective send MSS by subtracting applicable IP/TCP overhead from that link-payload limit and intersecting with the peer MSS allowance. For intermediate TCP-aligned carriage, subtract actual IP, TCP and retained intermediate payload-header overhead from the running interface MTU; do not retain UDP framing or a UDP payload-limit calculation. Keep mps positive for established plugin packet paths. Kernel Zi already supplies TCP MSS in executedConnect and the connected UDP payload limit during setup. UINT32_MAX denotes unknown, including unconnected UDP and failed kernel queries. For an absent peer MSS option, use the TCP defaults of 536 bytes for IPv4 and 1220 for IPv6. Subtract option bytes beyond the base headers from that peer allowance and intersect it with the configured local IP MTU minus actual IP/TCP header lengths. Reject setup if no positive payload remains. Publish the resulting mps before application output. This initialization requires no active MTU probe. For a plugin send, reject zero or UINT32_MAX mps through the generation-bound disconnect policy. A kernel TCP connection with UINT32_MAX uses configured builtin packet capacity and kernel stream segmentation.

Packet producers pass `cxn->info().mps` as the third argument to `allocBuf(owner, length, mps)`. Snapshot the originating connection and mps on the owner and retain that association across dispatch. Use the default UINT32_MAX for record-sized heap allocations. Ztls passes mps to each TxTCP packet reservation before encrypting the record. This resolves IR-4's missing connection-to-allocation interface.

The third mps argument caps payload capacity. The registered adapter computes ps = min(capacity(), mps) and overall size_ = ps + headRoom + tailRoom. Initial length must fit ps and skip remains headRoom. Pass connection mps directly. A provider with capacity 1460 and headRoom 54 returns a 1514-byte overall view for mps 1460. For mps 1000 it returns an overall view of 1054 with 1000 writable payload bytes. Headroom and tailroom remain outside the payload cap. Provider slot geometry/count stays fixed across connection caps.

The builtin implementation now advertises capped ps in its inline branch and allocates the full size_ in its grown branch. Retain those fixes as supplied prerequisites. Exercise payload caps below framing-reservation size, zero-tailroom kernel buffers, nonzero plugin headroom/tailroom, shared-provider connection independence and growth above builtin Size. If a later path reduction invalidates retained original packets, use the adopted connection-failure policy.

Ordinary AF_XDP bind without forced copy/zero-copy remains selected. The single-buffer path omits XDP_USE_SG, so it does not obstruct a driver's available single-buffer zero-copy mode. Report actual XDP_OPTIONS_ZEROCOPY; veth remains a software/copy-mode functional peer. The earlier SG driver investigation remains historical evidence, not a dependency of this layout.

### DP-6 — Registered Rx stubs and heap framing (adopted)

Zi already creates a registered, backingless RxTCP/RxUDP stub for allocBuf(owner) with size and length zero and skip equal to allocator headRoom. A nonzero initial length is rejected. Preserve its owner and allocator and attach a real backing and valid view before publishing received bytes.

Use the network allocator for receive contexts and a builtin App allocator for ZiRx framing. ZiRx allocates trailing bytes with allocBuf(owner, nextLen) and copies them into the returned data span. The framing allocator therefore must accept nonzero lengths. The separate Ztls receive prerequisite uses socket RxTCP chunks and private RxTLS record storage; it does not use this generic framing path. Ztcp delivers stream bytes through its Rx context and RxStream. Verify any framed consumer's allocator selection before connecting it to the plugin.

Rx growth calls allocator alloc(size) for VHeap storage, returns old registered backing through free(ptr, size, registered) and clears Registered. Leave generic alloc, ensure, realloc and prepend behavior unchanged. Zutcp packet writers respect fixed capacity and validate registered backing and packet geometry before submission; a violated transport invariant is a fatal internal error, not a reason to change generic Zi growth. Treat current stub construction, provider retention, geometry propagation and heap routing as prerequisites already supplied by Zi.

### DP-7 — Tuple lookup, packet attachment and current receive context (adopted)

Wire ingress demultiplexes the live endpoint tuple (including interface/routing
scope) to the existing Zutcp connection on Rx. Its endpoint index is for packets
arriving without a connection pointer; it is not a Zi/Zutcp association table.
After demultiplexing, reach Zi directly through `cxn->mxCxn`. In the other
direction, connection-directed `ZiMxPlugin` callbacks already receive the
`ZiConnection *` and use its `plugin()` pointer directly. Neither callback
direction performs a hash/tree lookup. Establish both pointers before publishing
the connection; fence ingress and queued work before clearing them and retiring
the owner. Closed-tuple entries retain only their separate minimal state.
Intermediate packet identifiers may still route native wire traffic before TCP
conversion; they do not participate in plugin callback association.

ZiMxPlugin::recv(cxn) informs Zutcp that the receive context/stub has changed. Execute on mx Rx, inspect cxn->rxContext() immediately and resume any already queued in-order data if its callback is armed and storage/view permits delivery. Do not cache an old stub across callbacks. A reentrant notification during delivery records pending work and returns; process it after the current callback exits rather than recursively invoking it. A context with no callback is not ready, and a fresh empty stub is not readable data.

Zpkt receives the actual Ethernet packet into UMEM before it has a connection association. Zutcp parses headers, verifies actual integrity, finds the live connection, handles ACK/control/sequence admission and retains out-of-order data where necessary. Only data eligible for ordered application delivery is attached to that connection's current stub; unrelated, duplicate and control-only packets do not populate it. Install backing and the actual readable payload view before calling the existing receive callback. Capture the callback result/state and re-read rxContext afterward: Ztcp/Ztls may hand the filled object to their Rx owner and replace it with another stub. Other framed consumers may install a heap-backed framing buffer.

For an exclusively owned admitted packet, transfer its backing into the destination stub while preserving the stub's derived type, application owner and allocator contract. Remove backing ownership from the temporary packet holder before releasing that holder; exactly one final registered free returns the frame. Route that free by canonical arena/region identity to the physical pool that supplied the frame, even if the stub's upper-layer allocator is a different Rx provider of the same instance. The Zi adapter owns VHeap allocation and release. Do not return an attached frame to a different logical pool merely because the connection was provisioned by another allocator.

Set the attached buffer's size from the actual backing extent. Keep data_() at the backing origin and set skip to the actual TCP payload offset. Expose only TCP stream bytes in length. If backing cannot be transferred exclusively, use the existing transport admission/copy contract. Generic framed consumers may use the existing heap framing path; partial TLS records retain only serial decrypt/parser state and their private RxTLS destination.

Ztls consumes the direct incremental receive prerequisite in [incremental Rx execution](../../review_context/ztls-rx-execution.md). Preserve original RxTCP backing/ranges through owner dispatch, decrypt serial spans into one stable unregistered RxTLS record allocation, and publish only after authentication. Test split/coalesced records, fixed input capacity, context replacement, stale-generation rejection and exactly-once ingress return. Dependency sink/backend tests establish authentication gating and absence of ciphertext gathering separately from the working pair.

Phase-2 TLS fixtures use the implemented record-sized unregistered TxTLS plaintext and MTU-capped registered TxTCP output. The recorded incremental Rx migration supplies direct serial RxTCP-to-private-RxTLS decryption. Verify handshake/control/application output preserves allocator skip and packet capacity. Zutcp consumes that completed prerequisite; it does not retain the old registered record-sized Ztls requirement.

### DP-8 — Phase-1 packet service and phase-2 connection integration

Create and register the Zutcp::Stack shell in phase 1 before native allocator creation. Implement allocator/start/stop/rx/wake and inherited observation hooks, plus the required recv entry (no ZiConnection delivery until phase 2), servicing Zpkt and Zutcp directly on the corresponding mx Rx/Tx owners. Do not add independent Zutcp workers or packet-I/O-to-protocol handoffs. Mx retains scheduler wakeFn ownership.

Phase 1 uses the copied native Hub/listen/connect interfaces. ZiMxPlugin listen/connect/send connection mapping is not a second public connection mode in that slice: implement those required virtual entries with explicit unsupported-operation failure until their phase-2 mapping is present, with no dummy kernel sockets and no successful callback for unimplemented work. The intermediate transport uses IP protocol TCP and its base-header ports/checksum directly through Zpkt, retaining the agreed Initial/ACK payload until conversion. Remove the copied UDP endpoint and UDP envelope; do not call ZiMxPlugin::udp or retain kernel UDP as a fallback. Native endpoint telemetry and pool/queue observation remain real in phase 1.

In phase 2, extend the same adapter files with full ZiConnection association, callbacks, send/disconnect/close and observability. Protocol work already runs on mx I/O owners; this phase does not move it between threads. Register before application allocator requests. Keep native and plugin fixtures on the same intermediate protocol and retain each working-pair gate.

### DP-9 — Packet-sized kernel-valid arena layout

Zpkt privately registers one mapping with separate Rx and Tx arena regions.
Tx pool count/size determines region allocation; Rx has a dedicated pool. Kernel
chunk/headroom, receive alignment padding, page rounding and descriptor bounds
are backend concerns, not Zi provider metadata. Padding creates no extra caller
packets. Each complete packet fits one descriptor/chunk; unsupported MTU geometry
fails setup instead of enabling scatter/gather or creating large record backing.

The creation parameters supply the interface, optional mask, intrusive Tx pools,
Rx pool and raw callbacks, with configurable Rx spinning/waiting owned by Zpkt.
There is no mx, selected-queue argument, transport-control-credit parameter or
separate arena/open phase in that API.
Raw pool sizes/counts are explicit; only Zutcp derives their framework defaults.
Kernel ring capacity and multi-queue shared registration remain private. Preserve
all-or-nothing readiness and safe partial-setup rollback.

### DP-10 — Raw kernel retirement and detached buffer lifetime

Zpkt acquires a kernel lease before descriptor publication and releases it on CQ
or proven kernel retirement. Send refusal acquires no lease. Pool allocation
supplies the independent caller lease; explicit pool return releases that lease
on any thread, before or after CQ. Only the final lease release recycles backing.
`pollTx()` reports retired descriptor count without a packet callback, object
association, packet search or per-packet heap allocation.

Zutcp detaches accepted Zi metadata. Generic fire-and-forget output returns its
caller lease immediately; transport recovery records must retain raw allocation
ownership until ACK/recovery retirement, including partial ACK/SACK and sequential
immutable resubmission. Do not rewrite in-flight headers, recycle on TX-consumer
progress or allow a late completion to address a reused slot.
With the caller lease held, the Tx owner may query the pool's existing slot
lease state through `writable(packet)` before rewriting headers for resubmission.
The query adds no completion callback, object association or packet search.
Rx provider release likewise returns backing without requiring the original
connection to survive. No buffer object, adapter or object-reference association
belongs in Zpkt.

### DP-11 — Tunable admission and control reserves (adopted)

Expose the following startup-tunable unsigned values through Zutcp::HubParams using the copied parameter/getter/default/initialization style. These are pragmatic initial defaults to adjust using the selected Clang -pg profiling process; they are not performance acceptance targets. They do not override allocator-request counts or mx.rxQuantum.

| Parameter | Default | Unit and operation |
| --- | --- | --- |
| rxRetainFrames | 1024 | Maximum distinct physical ingress frames retained outside active kernel reception/service across the instance, including out-of-order and delivered application-held UMEM backing. Effective capacity also respects R - rxReserveFrames, where R is the actual physical ingress frame count. |
| rxRetainFramesPerCxn | 256 | Maximum distinct physical ingress frames retained for one connection, further bounded by the shared effective limit. Count backing once even when several slices reference it. |
| rxReserveFrames | 64 | Physical ingress frames protected from ordinary retained-data admission for continuing receive service, gap filling and incoming control. This is headroom within the physical Rx reserve, not an additional application allocator or a promise of separate NIC steering. |
| controlBufCount | 256 | Count passed to the separate transport control allocator before instance start. It supplies protocol-sized ACK/window/probe/close backing and does not borrow application payload slots. |
| txControlCredits | 64 | Zutcp-owned complete-packet admission budget reserved for control. It is not a Zpkt creation/send parameter or a request to inspect private ring cursors. |

All values are configurable before start and can be changed while stopped for the next start using the existing serialized configuration lifecycle. Changes requiring a different arena or ring capacity follow the registration/restart lifetime rules; no live arena/ring resizing is implied. Do not add cross-shard mutation or a second configuration service. If a later runtime logical-limit update is added, it must dispatch to the relevant Rx/Tx owner and cannot resize physical capacity or revoke existing live references.

Require positive retention limits, rxReserveFrames and controlBufCount. Require R > rxReserveFrames and a positive effective retained capacity. Reject invalid small-pool configurations with the actual R/reserve values rather than silently increasing application-requested counts. The effective instance retention cap is min(rxRetainFrames, R - rxReserveFrames); the connection cap is min(rxRetainFramesPerCxn, effectiveInstanceCap). Both are admission bounds, never instructions to discard already acknowledged data or invalidate application-held references. Reducing a configured cap on a later start does not authorize early retirement of old backing.

Use the existing copied reassembly and byte-credit logic with these frame admission bounds. Before committing receive/ACK evidence for new retained data, check distinct backing demand against both caps and preserve the receive-service allowance. Refuse/recycle excess new out-of-order input before acknowledgment. A gap-filling packet may use the service allowance to retire/deliver an already retained contiguous run; if the application cannot consume it, apply the existing bounded window/backpressure behavior without exhausting the protected service capacity. Parse control independently of payload retention. Application consumption or Rx ensure replacement returns physical backing through its normal provider callback and restores admission capacity; heap-backed record storage no longer consumes a UMEM frame.

The phase-1 admission implementation services contiguous/gap input at a cap by
copying only its novel packet slices through existing Rx ensure heap replacement
before handoff. The parser's original packet reference keeps ingress bytes valid
through control processing, then returns normally; application-held replacement
descriptors pin no UMEM frame. This pressure-only copy uses the existing receive
heap and byte-credit bound, with no new reserve allocator or retry queue.

Zutcp enforces control-first admission and its reserved logical packet budget
using accepted-submission/completion accounting and the configured physical pool
counts. Validate the budget against provisioned Tx capacity, bound aggregate
outstanding submissions, and release charges only on raw completion. Sequential
resubmissions consume separate charges; one descriptor may be outstanding per
slot. Raw send refusal remains backpressure;
no control-priority flag or descriptor-credit policy is added to Zpkt. Verify
control progress under saturated application traffic with the actual backend
before accepting the adapter.

Report configured/effective caps, distinct retained physical frames, admission refusals, free control buffers, accepted outstanding packets, reserved logical credits and control stalls through existing diagnostics/telemetry. Frame admission counters and descriptor credits are resource accounting, not a substitute for ZiIOBuf atomic lifetime counting. Verify default and nondefault values, validation failures, independent application pools, TLS records spanning multiple packet buffers, tiny messages, retained Rx data, heap replacement, control submission under application saturation and restored capacity after release. Carry this coverage through the native pair from phase 1 and ZiConnection/Ztls fixtures from phase 2.

### DP-12 — Lifecycle resolutions (adopted; capacity-bounded tuple history)

The three lifetimes are distinct: application/transport allocation leases retain
backing, including after Tx metadata detachment; AF_XDP registration and descriptors
permit kernel access to an arena; TCP state protects an endpoint tuple against
late packets. Application disconnection does not necessarily end the other two
lifetimes. The raw slot lease counter and existing Rx metadata references preserve
these boundaries without new application packet objects or additional workers.

**DP-12.1 — Stop and restart with retained buffers.** Stop quiesces ingress and submissions, runs the framework's Rx-then-Tx asynchronous drain, cancels/drains protocol work and retires kernel DMA access. Stop may finish while application-held data buffers remain, provided their callbacks/providers and backing remain valid and cannot reference destroyed connection state. A retained buffer keeps its existing object/refcount; it does not keep a link alive through a new owner reference. As required by framework owner lifetime, drain any callback using a raw link back-pointer before link destruction.

Caller-owned providers and pools preserve the old mapping through final
application returns after backend close. The current raw creation API requires
unused pools; it does not re-register a retained live arena. Before recreating
an instance, require all old raw packets to return, including for unchanged
geometry. If references remain, report retained-buffers/busy and leave backing
valid. Do not reset live slists, allocate an unbounded chain of replacement
arenas or add a restart/arena-extension API to Zpkt. This replaces the earlier
same-layout restart-with-held-buffers promise.

**DP-12.2 — Registration and mapping retirement.** Zutcp quiesces protocol work
through Rx then Tx, then drives raw close until complete. A pending close retains
the handle and every unretired DMA hold. Kernel retirement, descriptor release
and application backing lifetime are separate. Close may retire registration
while application-only packets remain; their pools keep the mapping valid.
On error preserve the handle for diagnosis/retry, not forced backing release.
Final detach affects only the recorded owned attachment. Frozen dependencies
and unrelated interface users are preserved.

**DP-12.3 — TCP close and tuple reuse.** A TCP tuple is the local IP/port plus remote IP/port within its interface/routing scope. Ordinary connection close does not close the shared Zpkt instance. Graceful Zi disconnect stops new application sends, drains admitted data, sequences FIN after that data and continues receiving/acknowledging until the appropriate FIN/ACK transitions complete. Preserve independent half-close state; local FIN does not discard peer data. Abrupt close cancels application work, sends RST when meaningful and drops transport references only after owner work is safe; already submitted DMA references remain until retirement. Both paths notify the application exactly once through the existing Zi lifecycle contract.

Represent FIN-WAIT-1, FIN-WAIT-2, CLOSE-WAIT, CLOSING, LAST-ACK and TIME-WAIT with explicit Tx-owned sender/close state and owner-directed Rx publications. Peer FIN is sequenced and delivered after preceding receive bytes; its ACK and notification cannot race ahead of missing data. Bound graceful close with a configurable closeDrainTimeout, default 30 seconds, and orphaned FIN-WAIT-2 with finWaitTimeout, default 60 seconds; expiry aborts protocol work rather than freeing live DMA/application backing. These protocol defaults are configurable, not performance targets.

After application teardown, retain only the minimal closed-tuple state in a fixed-capacity ring owned by Rx. Add HubParams::closedTupleRingSize, default 4096 records, configurable while stopped; validate a positive capacity. Each inline ring record contains the tuple, the sequence/ACK/timestamp information required for late-packet responses and reuse decisions, and any ring/index identity needed to reject stale queued work. It contains no application payload and no raw pointer to a destroyed connection. Keep lookup bounded through an intrusive index over the fixed ring slots; remove the old slot's index entry before overwrite and insert the replacement without per-close heap allocation. This is user-mode transport state, not per-flow BPF state.

Insert records in closure order. When the ring is full, evict the oldest record to admit the next closed tuple. A late packet can update the relevant protocol evidence in its existing record, but does not refresh FIFO insertion order. Expiration is capacity-based: no per-record eviction timer, timeWait duration, expiry scan or elapsed-time removal. This author decision replaces the proposed 60-second TIME-WAIT retention and abort-guard duration. It bounds memory and retained history by record count; it does not promise a minimum wall-clock retention interval.

Rx owns ring/index mutation and late-packet classification. Tx generates responses using bounded immutable snapshots posted by Rx, not pointers into ring slots that can be overwritten. Preserve the ring and its closure order across same-instance stop/start before publishing endpoints. If its configured size changes while stopped, retain the newest min(oldCount, newCapacity) records in order; resizing is an explicit configuration operation, not time-based eviction. Final instance destruction releases the ring; full process restart does not restore connection history. Keep the configured mask selection while the backend drains; final owned detach ends that selection.

While a tuple record is present, use its sequence/timestamp history to reject stale segments, acknowledge applicable repeated FINs and distinguish eligible new incarnations. Once timestamps/PAWS are ported, apply RFC 6191's SYN reuse checks where applicable. Without sufficient new-incarnation evidence, prefer another available client tuple and report configured port-range exhaustion rather than silently discarding a still-retained matching record merely to retry it. Once capacity eviction removes a record, no history-based guard for that tuple remains; ordinary new-connection initial-sequence and receive-window rules apply. After an abort, insert the same minimal ring record rather than retaining payload or creating a timed quarantine. Owner-generation guards remain necessary for queued work but cannot identify delayed wire packets, which carry no local generation token. Sources for the underlying late-packet/sequence behavior: [TCP close](https://www.rfc-editor.org/rfc/rfc9293.html#section-3.6.1), [timestamp-qualified reuse](https://www.rfc-editor.org/rfc/rfc6191.html). The ring's capacity-based retention is the selected implementation posture, not a claim of timed TIME-WAIT conformance.


**Verification.** Cover stop with application-held UMEM and heap-grown Rx buffers, same-layout and changed-layout start returning busy while old packets remain held, then succeeding after final return, failure rollback and final release after stop. Prove no FILL reuse of live slots and no stale CQ lookup after restart. Cover active/passive/simultaneous close, data before FIN, half-close, lost FIN/ACK, RST with DMA still live, close timeouts, duplicate close callbacks, listener survival, late packets for a closed tuple and same-tuple reconnect with/without eligible timestamps. Independent kernel-peer scenarios exercise the final TCP behavior; earlier slices test their intermediate lifecycle equivalents. Verify ring-full FIFO eviction, wrap, lookup removal before slot reuse, late-packet responses after overwrite, unchanged closure order under duplicate FINs, retained history across restart and newest-record preservation when resizing. No elapsed-time advancement alone may evict a record.

### DP-13 — Connection limits, initial sequences and timer mappings (adopted)

**DP-13.1 — Connection admission.** Replace maxStreamsDuplex/maxStreamsSimplex with maxCxns, default 1024, scoped to the Zutcp instance across listeners and active opens. Add maxPendingCxns, default 128, as a subset cap on handshakes in progress rather than an extra connection allowance. Require positive values and maxPendingCxns <= maxCxns. Configure using HubParams while stopped, following the adopted initialization pattern; do not advertise these local limits on the wire. These are pragmatic tunable defaults, not derived from CPU targets or the obsolete simplex/duplex sum.

Rx owns admission and slot accounting. Reserve one slot before constructing a native active-open or passive-open connection; active and passive handshakes both consume pending capacity and total capacity. Establishment releases only the pending charge. Established, half-closed and closing full connection records remain charged to maxCxns. Release the total charge after owner-directed shutdown has removed the full connection, drained its queued work/timers and transferred any minimal history to the fixed closed-tuple ring. Ring records use closedTupleRingSize, not live connection slots; remaining application/DMA references retain their backing independently and do not retain a full connection just to hold memory. Admission failures and setup timeouts release exactly the charges they acquired.

At capacity, fail an application active-open request once through its existing fail callback; refuse a new passive open without allocating a connection or claiming acceptance. Drop excess new SYN/intermediate Initial traffic so a peer can retry, while continuing to process existing connections, ACKs and close/control traffic. Do not evict an established connection or closed-history record to conceal live admission exhaustion. Report pending/live/closing counts, limits and refusals through existing telemetry. An application allocator's buffer count is not multiplied automatically by maxCxns and does not promise one retained buffer for every admitted connection.

**DP-13.2 — Initial sequence policy.** Use a TCP-specific initial sequence number generator with the RFC 6528 structure ISN = M + F(localIP, localPort, remoteIP, remotePort, secret), modulo 2^32. Let M advance in 4-microsecond units from the instance's existing Zm::now() clock and retained origin, as clarified by the author; use the existing mx timer API without changing the frozen scheduler or introducing a clock backend. Use a keyed PRF over an unambiguous fixed-width encoding of address family/addresses/ports and instance scope; use HMAC-SHA256 truncated to 32 bits, with a 256-bit secret obtained from the operating system's secure random source at initialization. No per-packet hashing or entropy syscall is required. This preserves a small crypto primitive for sequence/cookie integrity; deleting TLS and packet encryption does not require replacing it with a predictable noncryptographic hash. Source: [RFC 6528](https://www.rfc-editor.org/rfc/rfc6528.html#section-3).

Generate/retain the secret and clock origin for the instance lifetime, including same-instance stop/start; do not reseed on every connect or silently fall back to time/process ID if secure initialization fails. Retransmitted SYNs reuse the same chosen ISN. SYN and FIN each consume one sequence position independently of application payload. Deterministic tests may inject a secret/clock through a test fixture; production configuration does not expose a fixed ISN or secret in diagnostics. Use the existing modulo comparisons and wide internal byte ranges, including across wrap. Closed-tuple history and timestamp-qualified reuse rules still apply: a fresh-looking ISN alone does not authorize every incoming SYN or replace PAWS/window checks.

**Timestamp-free operating rule.** Timestamp negotiation remains optional under OQ-4.B. If timestamps are absent, process data/ACKs with ordinary TCP sequence/window checks and wide local stream accounting; use Karn-style RTT sample exclusion for retransmissions. Do not invent an epoch field on the wire, quiet-time wrap delay, automatic connection rotation or throughput limiter. A delayed segment whose sequence aliases the current receive window after a complete 32-bit cycle cannot be distinguished using those headers alone. The timestamp-free profile therefore relies on the ordinary TCP operating assumption that old segments do not survive until their sequence space is reused; it does not claim PAWS protection against that unsupported delayed-duplicate condition. Negotiated timestamps provide the selected PAWS protection for rapid sequence reuse. ISNs and closed-tuple history address connection incarnation, not a hidden same-connection sequence epoch. Reference: [PAWS and sequence reuse](https://www.rfc-editor.org/rfc/rfc7323.html#section-5).

Test ordered stream wrap and outside-window old-segment rejection without timestamps; test PAWS rejection of an older timestamp after full sequence reuse when timestamps are negotiated. Include a controlled sequence-comparison test showing that an exact full-cycle in-window alias without timestamps remains indistinguishable and follows ordinary acceptance checks; do not report that case as protected by internal wide counters. This records the optional-extension profile's actual limitation without adding conformance-only waits or an impossible full-epoch inference requirement.

Place generation/encoding in dedicated ZutcpISN files and retain only the needed existing crypto dependency for this primitive and TFO cookies. Do not copy back Zquic TLS/AEAD/key-schedule code. Use HMAC explicitly to reuse an established implementation rather than writing a new keyed hash. The intermediate first milestone keeps its copied packet-number bootstrap; apply ISNs when connection establishment/byte sequence semantics are ported, not as a prerequisite to the stripped working pair.

**Always-immediate sending and minimal timed behavior.** Hardcode the TCP_NODELAY behavior in Zutcp: delete Nagle's algorithm rather than keeping it behind a default-on/off option. An application send is eligible as soon as its bytes are available, subject to the actual send window, congestion/pacing allowance and backend resources. Do not wait for an outstanding short packet to be acknowledged, an MSS-sized payload, another application message or an aggregation timeout. The ZiMxPlugin path performs no kernel TCP_NODELAY setsockopt; this is the user-mode transport's fixed policy. This Nagle policy needs no Ztcp/Ztls/kernel-backend edits. Ztls packet output is already implemented.

Batch descriptors and coalesce control state only from work already available in the current servicing turn; do not introduce a timer or wait for more work to improve batch size. Use immediate local ACK scheduling without a delayed-ACK timer. Preserve only time-based mechanisms needed by the selected transport behavior: RTT/send-time evidence, loss recovery, congestion pacing, zero-window probes and explicit connect/user/close policy deadlines. Optional idle/heartbeat behavior stays disabled unless configured. Closed-tuple eviction and memory reclamation remain event/capacity based. This posture removes artificial waits without disabling the already adopted RACK-TLP, PAWS or essential transport timers.

**DP-13.3 — Timer/algorithm mapping.** Retain the copied RTT estimator's first-sample initialization, smoothed RTT weight 1/8 and variation weight 1/4. Remove QUIC peer ACK-delay subtraction because TCP ACKs do not supply that delay. Use unambiguous samples: without timestamp evidence, do not measure RTT from retransmitted bytes. Keep per-segment send times on the inherited framework clock, separate timer purposes and existing owner-generation/cancellation/drain mechanics. The adopted TCP defaults below are HubParams values unless the row specifies an algorithm; timer deadlines remain on mx Tx, with Rx publishing ACK/window/receive activity.

| Parameter/mechanism | Adopted default or mapping | Behavior |
| --- | --- | --- |
| initialRto | 1 second | SYN/data fallback before an RTT sample; replaces the implicit approximately 1-second PTO obtained from Zquic's 333 ms initial RTT/variance. |
| minRto / maxRto | 200 ms / 60 seconds | Bound adaptive RTO = SRTT + max(G, 4*RTTVAR); the lower bound is a practical deployment default rather than RFC 6298's recommended 1-second floor. Make it tunable for measured environments. |
| rtoGranularity | 1 ms | Preserve the copied estimator's variance-term granularity; it is not a floor on RACK, TLP, packet processing or scheduler precision. |
| RTO backoff | Double on expiry, capped at maxRto | Retransmit oldest unacknowledged packet range; retain backoff until qualifying ACK progress/new measurement. Do not treat NIC completion as progress. |
| connectTimeout | 30 seconds | Bound active/passive establishment independently of the RTO backoff. A SYN/response retransmission preserves its connection/ISN and does not acquire another pending slot. |
| userTimeout | 120 seconds; zero disables | Bound a continuously outstanding data/FIN episode without cumulative acknowledgment progress, including zero-window stalls. Partial cumulative progress restarts the interval; SACK-only evidence, duplicate ACKs and NIC completion do not. This configurable application policy aborts the connection without freeing live backing. |
| ACK scheduling | Immediate; no delayed-ACK timer | Queue an ACK for new receive data/FIN as appropriate without waiting for another packet or a timer. Coalesce/piggyback only ACK state already pending on Tx; never ACK a pure ACK merely because it arrived. Do not expose a local delayed-ACK timeout or add a positive-delay path. |
| RACK | RFC 8985 send-time ordering and adaptive reordering window | Start nonzero reordering allowance at minRTT/4 where applicable; adapt using DSACK evidence, bounded by SRTT. Do not retain QUIC's 9/8 RTT packet-loss threshold as TCP RACK logic. |
| TLP | RFC 8985 calculation | With an RTT estimate, use 2*SRTT plus the peer-delay allowance for a one-segment flight; without one, initialRto. Cap at the pending RTO and send the specified bounded probe rather than a QUIC PTO probe flight. |
| tlpPeerAckDelay | 200 ms | Conservative estimate of the peer's delayed-ACK allowance for a one-segment flight; distinct from our immediate local ACK policy. Tunable; do not assume the kernel peer immediately ACKs. |
| Persist | Initial max(currentRto, 1 second), double to 60 seconds | Separate zero-window probe schedule; a responsive zero window is not loss evidence or reason to reduce cwnd. userTimeout remains an explicit independently configured bound. Probe immediately pending data when a usable window update arrives rather than waiting for the next persist deadline. |
| closeDrainTimeout / finWaitTimeout | Already adopted 30 seconds / 60 seconds | Keep the distinct close deadlines from DP-12. Repeated control traffic does not silently extend an absolute close deadline. |
| Closed-tuple retention | No eviction timer | Keep the adopted fixed-capacity FIFO ring; none of these mappings reinstates timed TIME-WAIT eviction. |
| maxIdleTimeout / heartBeat | Disabled by default, as in Zquic | Preserve explicitly configured idle/heartbeat policy with TCP-appropriate probe behavior; do not send QUIC PING on the TCP wire or introduce kernel-style keepalive delays as mandatory defaults. |

Validate duration ordering/representation before start: 0 < minRto <= initialRto <= maxRto, positive RTO granularity/connect/close/FIN timeouts, nonnegative peer ACK-delay allowance and a positive userTimeout or its explicit disabled value. The 1 ms variance granularity does not impose 1 ms precision on per-segment loss detection; use the framework's actual clock/timer resolution and record effective settings.

**Linux comparison and tuning.** The 1-second initial RTO and 200-ms minimum align with Linux defaults; our 60-second maximum is below Linux's 120-second default. Connect/user/close deadlines are explicit application policies rather than claims of identical kernel failure behavior. Keep fallback values conservative initially and tune minRto together with tlpPeerAckDelay using measured RTT variation, loss/reordering and scheduler behavior on the actual direct-Ethernet topology. The single-segment TLP peer-delay allowance can dominate recovery, so a measured immediate-ACK Zutcp peer can use a smaller configured allowance; do not assume this for a kernel peer or infer its policy from our own ACK behavior. Preserve peer compatibility and record effective settings with the selected Clang -pg profiles. Reference: [Linux RTO controls](https://docs.kernel.org/networking/ip-sysctl.html#tcp-rto-min-us-integer).

Port these mechanisms in the existing slices: cumulative RTO/sequence ownership in phase 3, establishment/window/persist/FIN deadlines in phase 4, timestamp sample disambiguation in phase 5, RACK/TLP in phase 6 and TFO cookie/ISN reuse in phase 7. Earlier intermediate wire revisions remain working while those algorithms change; final wire/option validation and kernel interoperability finish in phase 8. Sources: [RTO calculation](https://www.rfc-editor.org/rfc/rfc6298.html), [RACK/TLP and peer ACK-delay distinction](https://www.rfc-editor.org/rfc/rfc8985.html), [Linux practical RTO floor](https://raw.githubusercontent.com/torvalds/linux/v6.12/include/net/tcp.h).

Test connection-slot exhaustion/recovery across both open directions and close/failure paths; ISN tuple separation, restart continuity, deterministic SYN retransmission and wrap; RTT sample ambiguity, RTO backoff, peer-delayed ACKs, immediate ACK coalescing, SACK/no-SACK recovery, short-send progress with prior data unacknowledged and no fill/batch timer, persist without congestion response and independent timeout cancellation. Use controlled clocks for algorithm tests and real veth/kernel peers for end-to-end behavior. These are adopted tunable defaults, not measured performance claims.

### DP-14 — Fast Open cookie contract

Port the already selected application-owned, default-off early-data eligibility; this cookie contract does not make a FIX transaction safe to replay. Server cookies are exactly 16 opaque bytes: the first 16 bytes of HMAC-SHA256(cookieKey, domain || family || clientIP || serverIP || serverPort). Use the fixed domain Zutcp.TFO.v1 and canonical network-order fixed-width addresses/port with an explicit family byte. Exclude the client ephemeral port so a subsequent connection can reuse its cookie; bind it to the selected server endpoint and client IP. No TLS ticket or QUIC address-token encoding is placed on the TCP wire. Other cookie lengths/invalid MACs are treated as unusable cookies and take ordinary-handshake fallback, not a conformance-only connection failure.

Generate a separate 256-bit server cookie key with the same OS secure initialization primitive as ISNs. It remains instance-owned across stop/start; new instance creation creates a new key and invalidates previous cookies. No timer rotation, cookie age field or expiry scan is introduced. Compare authenticators without content-dependent early exit using the established crypto facility. A valid cookie permits considering early data, but the copied allowEarlyStream/application authorization gate remains decisive. Cookie-less/invalid-cookie SYN payload follows the selected fallback/retransmission rules and is not delivered early as if authenticated.

Keep a client cookie cache on Rx as a fixed-capacity FIFO ring with an intrusive lookup and HubParams::tfoCookieCacheSize default 1024, positive and configurable while stopped. Key entries by address family, selected local/client IP, server IP and server port; store the opaque peer cookie up to TCP's supported cookie length, not our server's chosen format only. Update an existing entry in place; evict the oldest new-entry insertion when full. No time-based eviction or per-connection heap allocation is needed. When starting a connection, Rx copies any cached cookie into the bounded handshake snapshot posted to Tx; Tx does not mutate/read the Rx cache directly. SYN-ACK reception updates the cache on Rx. Preserve it across same-instance stop/start; if the server rejects an old cookie, replace/discard the entry according to received evidence and continue normal fallback, without losing queued bytes.

Implement the contract in ZutcpTFO.hh/.cc in phase 7 and its isolated test; reuse the inventoried option encoder/parser for TCP option space limits. Cover deterministic issue/validation, client-IP/server-endpoint separation, reuse across client ephemeral ports, server same-instance restart versus new-key invalidation, wrong MAC/length, opaque cookies from a kernel peer, cache eviction/update/wrap, and eligibility denial despite a valid cookie. Carry cookie rejection/loss/duplicate/fallback tests through the working native pair and independent kernel peer. Source reference for the wire cookie semantics: [TCP Fast Open](https://www.rfc-editor.org/rfc/rfc7413.html).

### DP-15 — Optional mask classifier and exclusive interface ownership

Create the mask classifier/XSK map with direct BPF syscalls and guarded rtnetlink
attachment. Empty mask selects all traffic; a configured destination CIDR selects
matching IP traffic and passes unmatched traffic to Linux. Connection tuples,
listener/client ports, transport state and admission belong in Zutcp. There is
no endpoint map, join/leave membership, global interface registry or per-flow
BPF lifecycle in the raw backend.

One instance owns its interface attachment and binds all Rx queues. Refuse an
unrelated existing program, including another instance on that interface; use
separate interfaces for independent instances. Retain native/generic capability
handling, verifier diagnostics, no-replace attach and expected-FD detach. Never
replace or detach a foreign program after an ownership race. Remove destinations
and prove kernel retirement before final backing release; detach only the owned
program. This supersedes the former shared-interface registry design.

Tests verify mask/all-traffic behavior, queue coverage, occupied-program refusal,
rollback and guarded cleanup. Zutcp coexistence tests place kernel-service
traffic outside the captured mask, not on an unselected port within it.

### DP-16 — Updated Zi prerequisites and exhausted-pool behavior

Consume the role-based allocator factory, fixed provider geometry, existing Rx stub construction and Zi-owned heap allocation. ZiConnection::recv_ initializes the context, skips completed contexts and delegates active ones to the plugin before the kernel receive path. Re-read the context after each delivery callback.

Z's slow-receiver backpressure policy allows the Tx queue to grow to its configured limit. When the queue rejects further output at that limit, disconnect the originating connection. Resume service through the existing reconnect and recovery path.

Before phase 2, verify socket stub provisioning, App trailing-record framing through allocBuf(owner, nextLen), attached Rx growth and exactly-once frame return. Exercise the current Ztcp stream geometry and Ztls's packet-input/private-plaintext allocator split. Use ZiTx's maxQueueLen() limit (default 1024 buffers). Callers writing with ZiTxStream operator<< check failed() after the final flush and disconnect on failure. Implementers of sendBuf_ that submit through ZiTx implement sent(buf, ok) and disconnect the originating connection when ok is false, including queue rejection. Schedule teardown on the appropriate owner and guard deferred failures against connection replacement. Verify queue rejection and synchronous stream failure in the phase-2 fixtures. TLS packet-reservation failure follows the same disconnect policy. Ztls uses ZiTx per-packet sent callbacks and disconnects the originating generation on failure in its implemented output path. Establish mps and pass it to packet allocations under DP-5.

### DP-17 — Zutcp-owned physical Rx pool and count source

Zutcp creates one physical Rx pool and passes it as `Params::rxPool`; metadata-only
application Rx stubs add no UMEM regions. Zutcp selects physical count R from its
configured backend policy (`mx->rxBufSize()` when nonzero, otherwise the current
Zi default count), and derives packet size from MTU/framing. Document that unit
at the Zutcp configuration boundary. Raw Zpkt takes explicit count/size only and
has no Zi default or mx dependency. Require enough slots for all interface Rx
queues and the adopted retention/service reserve; never silently inflate counts.

Zutcp maps received addresses directly with `rxPool.slot(packet)` and attaches
backing through its own provider. Rx packet length is independent of internal
kernel headroom/alignment padding. Tx/control and application Rx metadata cannot
supply physical FILL frames. Off-owner final return goes to the original Rx pool.

### DP-18 — Bounded receive servicing

Delegate the plugin Rx entry to `Zpkt::rx()` on mx Rx. The backend validates
complete single-frame bounds, spins for its configured count before blocking in
epoll, processes packets, and returns when woken; Zutcp validates Ethernet/IP/transport
integrity, tuple lookup and retention admission before ACK commitment. Track all
consumed work, including rejected packets. Request `Zpkt::wake()` when mx work
requires yielding, and re-enter through mx. Verify prompt return during continuous
traffic and preserve mx.rxQuantum fairness without moving the wait loop into Zutcp.

Attach eligible backing to the current empty Rx context and re-read it after
callbacks. Incremental TLS consumes packet chunks directly into its private
record buffer. Test malformed/short/full packets, pool pressure, fairness, stub
replacement and stop with retained input in the Zutcp working pair.

### DP-19 — Zutcp frame-admission accounting and off-owner returns

The retained-frame limits in DP-11 are Zutcp protocol policy. Keep bounded,
preallocated accounting indexed directly by Rx pool slot and stable connection
account identity/generation. A retired account may survive a connection while
application-held frames remain, without keeping the connection alive. Count each
physical backing once regardless of buffer aliases; reuse existing object
references for lifetime, not another backing reference count.

All reconciliation and connection-credit mutation belongs to mx Rx. Zutcp's
provider final-free path supplies the required owner-directed notification and
returns backing to the raw pool; it must never dereference a retired connection.
Arrange service after off-owner return even without new packet readiness. Use
existing framework handoffs and bounded preallocated state, with direct slot
identity and stale-generation protection.

The former design assumed a backend callback before FILL republication. That
callback is absent from the agreed interface and must not be added. Resolve and
verify return-notification/admission reconciliation entirely in the Zutcp adapter
before accepting phase-1 pressure/lifecycle coverage. Validate prompt charge
retirement, frame reuse, alias release, heap replacement and close-before-return;
do not infer correctness from the raw free list alone or add periodic scans.

### Stack, pool and application startup sequence (adopted)

1. Configure Zutcp::Stack with the interface and optional mask, then register it
   as the mx plugin before application allocator creation.
2. Create stable Zutcp Zi providers and their caller-owned physical Tx/control
   pools. Publish provider geometry; retain the intrusive pool list and one
   dedicated Rx pool while stopped. Zpkt receives nothing yet.
3. At plugin start call `Zpkt::Instance::create` with named interface/mask/pools
   and a raw Rx callback. Validate readiness and actual running MTU
   against published geometry before completing plugin startup.
4. Zutcp delegates plugin `rx()`/`wake()` to the raw receive/wake pair on mx Rx
   and schedules Tx completion service on mx Tx, then permits native or
   plugin listen/connect. Derive each connection's mps from actual IP/transport
   headers and peer MSS before notifying applications.
5. Applications construct output through the existing Zi allocator/layer contract.
   Zutcp builds complete wire packets in that backing and submits raw addresses/
   lengths. Accepted output detaches Zi metadata. Keep any transport recovery
   allocation lease in the transport record independently of the kernel lease.
6. Zutcp owns asynchronous owner drain and repeated raw close. Providers/pools
   survive application-held packets after close. Recreate only after old backing
   returns, as specified in DP-12.

The running backend exposes link MTU/MAC and raw pool/service operations. It does
not expose a separate Nif, arena registration phase, endpoint-selection API,
packet-object adapter or scheduler runtime. Query/control-plane framing work in
Zutcp must not become another AF_XDP implementation.

### Zpkt packet-I/O API used by Zutcp (adopted)

| Operation | Current public contract | Zutcp responsibility |
| --- | --- | --- |
| Create | `Instance::create(Params, error)`; named `interface`, optional `netmask`, `txPools`, `rxPool`, `rx`, `spin` | Own/configure intrusive pool objects, publish Zi provider geometry, validate readiness and handle rollback. |
| Allocate | `BufPool::alloc()` returns raw backing or null | Provide Zi backing and construct complete Ethernet packets in place. |
| Return | `BufPool::free(packet)` returns to its original Rx/Tx pool | Release the caller allocation lease when application/recovery ownership ends; kernel use independently delays recycling. Notify the Rx owner for protocol accounting. |
| Send | `Instance::send(packet, length)` reports acceptance | Detach accepted backing from Zi metadata; preserve any raw transport recovery lease independently. Refusal preserves ownership and acts as backpressure. |
| Receive | `rx(rawPacket, length)` callback | Parse, demultiplex, account and attach backing to Zutcp-owned Zi objects; return unretained input. |
| Tx retirement | `pollTx()` returns retired descriptor count and releases kernel leases | Drive service on Tx; no packet callback or metadata hold. |
| Rx service/wake | `rx()` spins for `Params::spin` rounds before blocking in epoll, processes packets and returns when `wake()` is called | Delegate plugin `rx()`/`wake()`; retain mx scheduler ownership and protocol callbacks. Wait descriptors remain private. |
| Other service/lifecycle | Tx completion service, link properties and `close(error)` | Tx owner scheduling, completion pumping, asynchronous drain and explicit retry. |

The authored `zpkt` sources, tests and documentation must contain no Zi buffer or
provider types. All Zi composition and mx scheduler integration stays in `zutcp`; the internal receive spin/epoll/wake mechanism stays in `zpkt`. Zpkt
preallocates all packet storage/bookkeeping; packet operations perform no heap
allocation, payload staging or packet/buffer search. Kernel descriptors, mapping
offsets, BPF maps and driver wakeups remain internal.

### Integration rules

Use only the raw boundary above. RX/FILL and protocol Rx execute on mx Rx;
TX/COMPLETION, recovery, pacing and timers execute on mx Tx. Zutcp owns provider
composition, completion-object association and return notifications. Capture
fixed ACK/window/ECN evidence by value across owners and preserve original buffer
lifetime without granting cross-owner mutation. Pools remain independent and
fixed while active; no hot-path list mutation, search, heap fallback or staging.

Use a 32-bit wire sequence type with wide internal retained ranges. Unwrap values relative to current send/receive edges and compare only within the active window below half the sequence space; test wrap, SYN and FIN consumption. Rx owns receive-next/out-of-order/FIN/advertised-window state. Tx owns send-unacknowledged/send-next, peer window, send times, retained data and congestion/recovery. SACK evidence does not release bytes still needed for reneging. Application consumption follows the existing byte-credit path; physical-frame charges retire through DP-19's Zutcp-owned reconciliation, including heap replacement and off-thread release.

Apply the current IP/peer MSS budget and actual option lengths to every emitted packet; Ethernet padding is not sequence data. Compute IP/TCP integrity over the contiguous wire packet. Use DP-5 for allocator/MSS bounds and invalidating path changes, DP-18 for bounded packet ingress, DP-13 for TCP timers and DP-14 for TFO cookies. Keep once-only accept/connected/close publication and owner-generation guards throughout the intermediate revisions. Telemetry observes state without executing mutable protocol work from a watching thread.

Use direct AF_XDP/BPF calls and ordinary zero-copy-first bind without XDP_COPY or forced XDP_ZEROCOPY. Driver capability/fallback remains the kernel's decision. Keep need-wakeup handling distinct from scheduler wake: invoke driver progress only when the flags require it. Follow DP-15 exclusive attachment ownership and DP-12 asynchronous teardown before releasing kernel-held references/maps. Report effective mode and pool/ring/admission state through the existing telemetry contract, without imposing a hardware certification gate.

#### Independent TCP peer execution

Use zutcp/util/zutcpkernelpeer with ordinary kernel sockets and zutcp/util/zutcppair with the Zutcp plugin/native endpoint, running each in both client and server roles. Launch through the shared namespace/veth fixture and drive actual application operations; do not translate scripted packetdrill socket calls or inject a substitute TCP peer state machine. Driver/control work can wait on a test thread, while mx Rx/Tx continue processing on their configured owners.

The TAP driver selects scenarios and peer capabilities, records actual backend identity/options, verifies complete ordered payloads and close results, and captures packets on the peer side. Configure faults and kernel peer options in fixture-owned resources. Reuse the same framing/checks across native and independent-peer tests while preserving their different evidence: native pairs validate the current intermediate implementation; Linux peer pairs establish actual TCP interoperability. No external packetdrill checkout, revision patch or operation bridge is required.

### Unified implementation sequence and file inventory

Use the following inventory as the single implementation list. Preparatory work and the eight slices refer to these exact paths. Files listed as copied are first copied verbatim from the working source snapshot and case-preservingly renamed, before any selective modification or deletion. Generated build products, dependency files and configure-generated include symlinks are not source inputs. Record all source files present at the snapshot, including intentional uncommitted author changes; do not substitute HEAD archive contents for the working source bytes.

#### Existing repository files

| Path | Action | Change and rationale |
| --- | --- | --- |
| `Makefile.am` | Modify | Add Linux-only zpkt then zutcp traversal in dependency order and distribution entries. Preserve Zhttp/QIR targets and all existing modules. |
| `configure.ac` | Modify | Register both modules' include-link setup and every new Makefile listed below; check required Linux AF_XDP/BPF UAPI definitions without adding libxdp/libbpf; retain the required established MAC implementation for the adopted ISN/TFO primitives, without TLS/AEAD integration. Keep Windows builds from compiling AF_XDP modules. |
| `docs/CODEBASE.md` | Modify | Add the packet-I/O/transport modules and their Zi/crypto dependency boundaries. |
| `docs/DEPENDENCIES.md` | Modify | Document Linux kernel/UAPI prerequisites and independent kernel-peer test requirements; no packetdrill or other conformance-harness dependency. |
| `docs/TESTING.md` | Modify | Register module self-test, integration, independent kernel-peer interoperability and profiling entry points and required network privileges. |

Zi and Ztcp are frozen implementation inputs, with no source or test edits in this plan. The current Zi baseline supplies role-based allocation, fixed provider geometry, Rx stubs, mux dispatch and the rxCall/txCall telemetry hooks. Current Ztcp supplies runtime Tx stream geometry. Use the implemented Ztls packet-output path and complete the separate direct incremental Rx migration in the recorded incremental Rx execution evidence before phase 2. Ztls then supplies packet-sized socket RxTCP input, private record-sized RxTLS plaintext and packet TxTCP output. Use current Zi tests and examples as allocator factory call-site references.

#### Existing Zpkt files — corrected independent prerequisite

| Paths | Current role |
| --- | --- |
| `zpkt/src/Zpkt.hh`, `Zpkt.cc` | Raw named-parameter instance, bounded service, submission/completion and lifecycle. |
| `zpkt/src/ZpktAlloc.hh`, `ZpktAlloc.cc` | Caller-owned intrusive pool configuration and fixed payload-overlay recycling. |
| `zpkt/src/ZpktUMem.hh`, `ZpktUMem.cc` | Private checked arena layout, registration and kernel socket/ring mappings. |
| `zpkt/src/ZpktRing.hh` | Four private SWSR ring views with queried offsets and acquire/release publication. |
| `zpkt/src/ZpktBPF.hh`, `ZpktBPF.cc` | Optional network-mask classifier, XSK map and guarded owned attachment. |
| `zpkt/src/ZpktRetire.hh`, `ZpktRetire.cc` | Private proof of kernel queue retirement before pending backing release. |
| `zpkt/src/ZpktLib.hh`, `ZpktLib.cc`, module Makefiles | Library/build/export wiring; raw library dependencies are Zu/Zm/Zt. |
| `zpkt/test/ZpktRingTest.cc`, `ZpktPoolTest.cc`, `ZpktInstanceTest.cc`, `ZpktClassifierTest.cc` | Current four isolated raw-backend tests. |
| `zpkt/itest/zpktpackettest.cc`, `zpktfiltertest.cc`, `zpktlooptest.cc` | Current kernel packet/classifier and independent-process tests. |
| `zpkt/util/zpktpacket.cc`, `zpktfixture.sh` | Independent raw endpoint utility and scoped namespace fixture. |
| `zpkt/README.md`, `GUIDELINES.md`, `INTERFACE.md`, `AUDIT.md` | Boundary, use, policy and audit record. Historical audit text needs reconciliation before closure. |

The removed adapter, Nif, physical-ingress object allocator, endpoint registry and
scheduler-runtime files/tests are not deliverables to recreate. Provider/object
composition and mx service belong in the additional Zutcp files below.

#### Complete copy/rename inventory for Zutcp

The following table enumerates every currently tracked Zquic source/input/document path under its renamed destination. Reconcile it against the working-source snapshot immediately before copying; any newly added source must also be recorded. All rows begin with the mandatory mechanical copy/rename checkpoint. Moved/deleted files remain in the inventory so their intermediate existence is explicit.

| Destination | Action | Subsequent work and rationale |
| --- | --- | --- |
| `zutcp/GUIDELINES.md` | Copy then adapt/delete as stated | Replace QUIC-specific exclusions with Zutcp ownership, fixed backing, control/Rx progress and Clang/debug/ASan development/acceptance rules. |
| `zutcp/Makefile.am` | Copy then adapt/delete as stated | Copy/rename first; then register the directory's retained/new targets, remove TLS/AEAD dependencies while retaining the MAC dependency in DP-13/14, and maintain required build/test ordering. |
| `zutcp/README.md` | Copy then adapt/delete as stated | Replace copied module/fixture guidance with current protocol stage, API, setup, build and test entry points. |
| `zutcp/example/Makefile.am` | Copy then adapt/delete as stated | Copy/rename first; then register the directory's retained/new targets, remove TLS/AEAD dependencies while retaining the MAC dependency in DP-13/14, and maintain required build/test ordering. |
| `zutcp/example/zutcpclient.cc` | Copy then adapt/delete as stated | Copy/rename before editing; demonstrate native client exchange over Zpkt with phase-appropriate thread configuration and ordinary addresses. |
| `zutcp/example/zutcpserver.cc` | Copy then adapt/delete as stated | Copy/rename before editing; demonstrate accepted-connection byte exchange over Zpkt. |
| `zutcp/itest/Makefile.am` | Copy then adapt/delete as stated | Copy/rename first; register retained/new targets and remove copied QUIC transport TLS/AEAD dependencies. Link libZtls only into fixtures exercising the TLS application path; keep that test dependency out of libZutcp. Preserve MAC linkage and build ordering. |
| `zutcp/itest/README.md` | Copy then adapt/delete as stated | Replace copied module/fixture guidance with current protocol stage, API, setup, build and test entry points. |
| `zutcp/itest/zutcptxqueuetest.cc` | Copy then adapt/delete as stated | Port the copied application Tx admission fixture to the working Zpkt pair, retained buffers and graceful teardown. |
| `zutcp/src/Makefile.am` | Copy then adapt/delete as stated | Copy/rename first; then register the directory's retained/new targets, remove TLS/AEAD dependencies while retaining the MAC dependency in DP-13/14, and maintain required build/test ordering. |
| `zutcp/src/Zutcp.cc` | Copy then adapt/delete as stated | Adapt Hub/client/server runtime, endpoint setup, connection registry and establishment; preserve owner-directed dispatch. |
| `zutcp/src/Zutcp.hh` | Copy then adapt/delete as stated | Port public Hub/Connection interfaces and params; remove the separate stream API, including DP-11 tunable default limits/reserves; remove copied independent protocol-thread selectors during phase-1 adaptation; replace stream-count settings with connection admission. |
| `zutcp/src/ZutcpBuf.hh` | Copy then adapt/delete as stated | Replace copied kernel pktRxAllocator reception with the instance's single physical Ingress provider; use Zi stub/heap framing adapters for application Rx and registered adapters for Tx, preserving references and layered geometry. |
| `zutcp/src/ZutcpCliCxn.hh` | Role/header renamed; extend mapping | Declare CliCxn over consolidated Connection; port active establishment, send/receive routing, callback ordering and early-data gating; associate the connected ZiConnection through mxCxn and plugin(cxn). Remove TLS/migration calls and old role aliases. |
| `zutcp/src/ZutcpCrypto.cc` | Copy then adapt/delete as stated | Delete in phase 1 after removing callers; no transport encryption or TLS implementation remains. |
| `zutcp/src/ZutcpCrypto.hh` | Copy then adapt/delete as stated | Delete in phase 1; move surviving non-crypto protocol state into the existing link/types files. |
| `zutcp/src/ZutcpDiag.cc` | Copy then adapt/delete as stated | Adapt snapshots to intermediate then TCP state without kernel-socket queries. |
| `zutcp/src/ZutcpDiag.hh` | Copy then adapt/delete as stated | Retain owner-separated counters; add pool exhaustion, control/recovery progress and TCP option/recovery counters. |
| `zutcp/src/ZutcpFrame.cc` | Copy then adapt/delete as stated | Keep surviving intermediate frame/parameter encoding in phase 1; port byte evidence in phase 3; delete wire-frame codec in phase 8. |
| `zutcp/src/ZutcpFrame.hh` | Copy then adapt/delete as stated | Keep intermediate frame declarations; remove CRYPTO/multiple-stream facilities in phase 1 and delete remaining wire frames in phase 8. |
| `zutcp/src/ZutcpLib.cc` | Copy then adapt/delete as stated | Remove Ztls/TLS-handshake and AEAD initialization/warmup in phase 1; retain the established MAC facility needed by DP-13/14 when those slices are introduced. |
| `zutcp/src/ZutcpLib.hh` | Copy then adapt/delete as stated | Rename export/version declarations and public library identity; retain the established library skeleton. |
| `zutcp/src/ZutcpConnection.cc` | Copy then adapt/delete as stated | Retain shared implementation location; remove encryption/migration dependencies and instantiate the converted transport as needed. |
| `zutcp/src/ZutcpConnection.hh` | Copy then adapt/delete as stated | Consolidate Link and the copied Stream state and behavior into Connection during phase 1, preserving Rx/Tx ownership. In phase 2 add ZiConnection *mxCxn and use the reciprocal plugin(cxn) pointer directly for callbacks, without association lookup. Port establishment, ACK processing, reassembly, recovery, flow/lifecycle and early-data policy across phases 1–8; remove stream dispatch, lookup, factories and callbacks. |
| `zutcp/src/ZutcpLog.cc` | Copy then adapt/delete as stated | Adapt retained debug event output to the evolving protocol and existing release gating; remove deleted-feature event construction. |
| `zutcp/src/ZutcpLog.hh` | Copy then adapt/delete as stated | Retain explicit debug logging gates; replace packet-number/TLS-only event fields as their mechanisms disappear. |
| `zutcp/src/ZutcpOpenSSL.hh` | Copy then adapt/delete as stated | Delete in phase 1 after crypto callers are removed. |
| `zutcp/src/ZutcpPQueue.hh` | Copy then adapt/delete as stated | Keep intrusive retained-packet/range queues; adapt sequence keys and byte/packet accounting without copying payload. |
| `zutcp/src/ZutcpPacket.cc` | Copy then adapt/delete as stated | Retain intermediate Initial/ACK parsing/building while establishing TCP base-header/ports/checksum carriage in phase 1; complete TCP semantics/options and remove intermediate packet forms by phase 8. |
| `zutcp/src/ZutcpPacket.hh` | Copy then adapt/delete as stated | Describe current packet envelope and retained send metadata; final form exposes TCP segments rather than QUIC packet-number spaces. |
| `zutcp/src/ZutcpPath.hh` | Copy then adapt/delete as stated | Remove migration/CID/path-validation machinery while preserving applicable MTU, ECN and send-budget behavior; port TCP signaling. |
| `zutcp/src/ZutcpRecovery.hh` | Copy then adapt/delete as stated | Port ACK ranges and send history to byte ACK/SACK, keep RTT/NewReno/pacing structures where applicable, and implement TCP RTO/RACK-TLP/persist accounting. |
| `zutcp/src/ZutcpSched.hh` | Copy then adapt/delete as stated | Retain Tx-owned scheduling/pacing; schedule connection output directly and service control traffic under normalized packet-submission pressure. |
| `zutcp/src/ZutcpSock.cc` | Copy then adapt/delete as stated | Replace kernel UDP operations with Zpkt endpoint submission/completion and kernel-configured route/static-neighbor lookup. |
| `zutcp/src/ZutcpSock.hh` | Copy then adapt/delete as stated | Retain normalized endpoint responsibilities and diagnostics while removing socket-specific data-path operations. |
| `zutcp/src/ZutcpSrvCxn.hh` | Role/header renamed; extend mapping | Declare SrvCxn over consolidated Connection; port passive establishment and acceptance, associate the accepted ZiConnection through mxCxn and plugin(cxn), and preserve explicit early-data receive authorization. Remove old role aliases. |
| `zutcp/src/ZutcpStream.hh` | Copy then adapt/delete as stated | Consolidate receive queue/reassembly/credit retirement and transmit retention into Connection in phase 1, on their existing Rx/Tx owners; enforce fixed frame admission. Delete Stream/CliStream/SrvStream and this header after moving surviving behavior; retain no alias or wrapper. |
| `zutcp/src/ZutcpStreamUtil.hh` | Copy then adapt/delete as stated | Move surviving credit, sequence/range and receive-state helpers into connection facilities during phase 1 and remove the Stream-named header; adapt them to TCP byte/window/lifecycle semantics in later slices. |
| `zutcp/src/ZutcpTransport.cc` | Copy then adapt/delete as stated | Retain surviving plaintext Initial transport-parameter codec through the intermediate slices; delete in phase 8 when TCP options replace it. |
| `zutcp/src/ZutcpTransport.hh` | Copy then adapt/delete as stated | Remove TLS extension declarations in phase 1; retain intermediate parameter declarations until their phase-8 deletion. |
| `zutcp/src/ZutcpTypes.cc` | Copy then adapt/delete as stated | Update enum matchers with each port and remove matchers for deleted features. |
| `zutcp/src/ZutcpTypes.hh` | Copy then adapt/delete as stated | Keep fixed protocol values/enums; remove stream identifiers and TLS/migration enums in phase 1; replace remaining PN spaces with TCP state/flags/sequence types as their later ports complete. |
| `zutcp/src/Zutcp_.hh` | Copy then adapt/delete as stated | Preserve internal include/declaration structure and owner-directed helpers; remove deleted dependencies. |
| `zutcp/test/Makefile.am` | Copy then adapt/delete as stated | Copy/rename first; then register the directory's retained/new targets, remove TLS/AEAD dependencies while retaining the MAC dependency in DP-13/14, and maintain required build/test ordering. |
| `zutcp/test/ZutcpAPITest.cc` | Copy then adapt/delete as stated | Copy, then move to zutcp/itest/ZutcpAPITest.cc in phase 1 because it includes endpoint/network workflows; port API/thread/configuration assertions. |
| `zutcp/test/ZutcpBufferTest.cc` | Copy then adapt/delete as stated | Port zero-copy Tx backing identity, partial ACK retention, contiguous packet resend/header stability, backingless Rx stubs, packet attachment and Rx ensure/Registered-flag transitions. |
| `zutcp/test/ZutcpCIDTest.cc` | Copy then adapt/delete as stated | Retain bootstrap/routing self-tests for intermediate slices; delete in phase 8 after connection-ID routing is removed. |
| `zutcp/test/ZutcpCodecTest.cc` | Copy then adapt/delete as stated | Port surviving intermediate codecs and integrity checks; final tests cover TCP header/sequence/checksum representation. |
| `zutcp/test/ZutcpCongestionTest.cc` | Copy then adapt/delete as stated | Keep applicable NewReno/pacing tests and adapt byte/ECN accounting. |
| `zutcp/test/ZutcpCryptoTest.cc` | Copy then adapt/delete as stated | Delete in phase 1 after copying; TLS/AEAD tests are excluded. ISN/TFO MAC tests are inventoried separately. |
| `zutcp/test/ZutcpFlowTest.cc` | Copy then adapt/delete as stated | Port existing credit retirement to bounded Rx frames and TCP byte windows, including shared-pool pressure. |
| `zutcp/test/ZutcpHandshakeTest.cc` | Ported; extend through working pair | Plaintext Initial/response/ACK codec/bootstrap transcript, bounded borrowed spans, exact packet vector and retained packet retirement. Native setup loss/duplicate and mapped callback regressions pass; port TCP state transitions and policy deadlines in Phase 4. |
| `zutcp/test/ZutcpInteropTest.hh` | Copy then adapt/delete as stated | Retain isolated test support only; put external peer/tool integrations in interop. |
| `zutcp/test/ZutcpLogTest.cc` | Copy then adapt/delete as stated | Keep diagnostic/event output and release-gating coverage after removed events are stripped. |
| `zutcp/test/ZutcpLoopTest.cc` | Copy then adapt/delete as stated | Retain isolated protocol/recovery simulation tests and update them for the current intermediate protocol. |
| `zutcp/test/ZutcpPMTUDTest.cc` | Copy then adapt/delete as stated | Replace migration/socket-specific cases with MTU/MSS, layered allocator limits and path-budget reductions with queued/retained packets, including deterministic connection failure and release. |
| `zutcp/test/ZutcpPQueueTest.cc` | Copy then adapt/delete as stated | Keep intrusive range ordering/overlap and retirement coverage with TCP sequence keys. |
| `zutcp/test/ZutcpPacketProtectionTest.cc` | Copy then adapt/delete as stated | Delete in phase 1 after copying; packet protection is excluded. |
| `zutcp/test/ZutcpRecoveryTest.cc` | Copy then adapt/delete as stated | Port packet ACK/loss references to TCP byte ACK/SACK, retain covering packets for retransmission and verify short sends never wait for Nagle or batch/delayed-ACK timers. |
| `zutcp/test/ZutcpRttLossTest.cc` | Copy then adapt/delete as stated | Port RTT ambiguity, retransmission timing and RACK/TLP/RTO/persist tests. |
| `zutcp/test/ZutcpRuntimeTest.cc` | Copy then adapt/delete as stated | Copy, then move to zutcp/itest/ZutcpRuntimeTest.cc in phase 1; replace TLS setup with the working intermediate pair and carry runtime regressions forward. |
| `zutcp/test/ZutcpSockTest.cc` | Copy then adapt/delete as stated | Copy, then move to zutcp/itest/ZutcpSockTest.cc in phase 1; replace kernel UDP/rebind scenarios with backend endpoint ownership/coexistence checks. |
| `zutcp/test/ZutcpStreamStateTest.cc` | Copy then adapt/delete as stated | Port per-direction lifecycle to TCP FIN/reset/half-close and sequence-space effects. |
| `zutcp/test/ZutcpStreamTest.cc` | Copy then adapt/delete as stated | Port reassembly, partial delivery, Tx retention and early-data authorization/default-denial tests to Connection; remove stream-creation, ID lookup and separate stream lifecycle tests. |
| `zutcp/test/ZutcpTestPorts.hh` | Copy then adapt/delete as stated | Rename test-owned endpoint constants and retain collision-free fixture allocation. |
| `zutcp/test/ZutcpTimerTest.cc` | Copy then adapt/delete as stated | Port loss/probe/lifecycle timer scheduling and late-callback drain tests. |
| `zutcp/test/ZutcpVersionTest.cc` | Copy then adapt/delete as stated | Retain only intermediate version/bootstrap checks while needed; delete in phase 8 with QUIC version machinery. |

#### Additional Zutcp files

| Path | Action | Change and rationale |
| --- | --- | --- |
| `zutcp/src/ZutcpAlloc.hh` | Created; extend in phase 1 | Zutcp::Allocator deriving directly from Zi::IOBufPlugin, with embedded intrusive pending linkage, TCP/IP/intermediate geometry and composition over the assigned Zpkt::BufPool. |
| `zutcp/src/ZutcpAlloc.cc` | Created; extend in phase 1 | Compute lower-stack budgets, construct stable providers in Stack's intrusive pending list, supply embedded caller-owned pools at raw instance creation and implement Zi::IOBufPlugin allocation/free by delegation to the pool, without copying or duplicate recycling state. |
| `zutcp/itest/zutcppooltest.cc` | Created in phase 1 | Kernel-backed raw pool/provider geometry, exhaustion/control isolation, detachment before CQ, deferred recycling, retained raw allocation/resubmission and late application return. Stack/working-pair coverage remains separate. |
| `zutcp/src/ZutcpMx.hh` | Create in phase 1; extend in phase 2 | Declare Zutcp::Stack deriving from ZiMxPlugin, initially a packet-service/allocator/lifecycle shell, then full connection integration, including explicit interface and optional mask configuration, single-interface listen/connect scope, recv/send/disconnect/close, direct Connection::mxCxn / ZiConnection::plugin() pointer association, packet endpoint registry and all inherited Ztc::Mx methods; consume the verified DP-1 boundary. |
| `zutcp/src/ZutcpMx.cc` | Create in phase 1; extend in phase 2 | Minimal native packet-service shell first, then full connection integration. Rx tuple map, DP-19 slot/account tokens and return reconciliation, stub/context notification and packet-backing attachment, owned raw Zpkt instance, running MTU to connection mps derivation, intrusive caller-owned Tx pools and dedicated Rx pool, Zutcp provider composition and direct completion association, establishment-time TCP/UDP mps population before callbacks, packet allocation caps and forwarding start/stop, native consolidated Connection mapping, direct mx I/O execution, lifecycle completion, callbacks, enumeration/watch and telemetry. |
| `zutcp/src/ZutcpIP.hh` | Created; extend in phase 1 | Ethernet/IP/carriage geometry, endpoint tuples and checksum helpers shared by packet construction and receive parsing. |
| `zutcp/src/ZutcpIP.cc` | Created; extend in phase 1 | Query kernel address/route/static-neighbor state constrained to the configured interface for source/next-hop selection, and implement IP/carriage encoding. No userspace ARP/ND, routing-table replica or interface selection by destination. Keep Zpkt independent of IP/TCP state. |
| `zutcp/src/ZutcpTFO.hh` | Create in phase 7 | Server cookie contract and separate key, Rx-owned bounded client-cookie ring/index and handshake snapshot definitions. |
| `zutcp/src/ZutcpTFO.cc` | Create in phase 7 | Cookie issue/validation, same-instance key/cache continuity, FIFO cache update/eviction and ordinary fallback integration with existing eligibility hooks. |
| `zutcp/test/ZutcpTFOTest.cc` | Create in phase 7 | Cookie authentication/binding, key restart rules, opaque peer cookies, cache limits/eviction and authorized/denied early-data/fallback behavior. |
| `zutcp/src/ZutcpISN.hh` | Create in phase 4 | TCP initial sequence generator declarations, instance secret/clock state and tuple encoding contract; no TLS/encryption state. |
| `zutcp/src/ZutcpISN.cc` | Create in phase 4 | Secure initialization and established keyed-PRF ISN calculation, same-instance continuity and retransmitted-SYN identity. |
| `zutcp/test/ZutcpISNTest.cc` | Create in phase 4 | Injected clock/secret cases for tuple encoding, wrap, retransmission identity, restart continuity and initialization failure. |
| `zutcp/src/ZutcpClosed.hh` | Create in phase 4 | Fixed-capacity inline closed-tuple ring and intrusive lookup, Rx-owned mutation, minimal record/snapshot definitions and tunable capacity. |
| `zutcp/src/ZutcpClosed.cc` | Create in phase 4 | FIFO overwrite/index removal, late-packet classification, snapshot dispatch, same-instance history preservation and stopped resizing; no timed eviction or per-close allocation. |
| `zutcp/test/ZutcpClosedTest.cc` | Create in phase 4 | Ring capacity/wrap/FIFO eviction, duplicate traffic without refresh, slot identity, lookup replacement, restart/resize history and absence of time-based eviction. |
| `zutcp/src/ZutcpSeq.hh` | Create in phase 3 | TCP modulo sequence comparisons and conversion between wire sequence values and retained byte ranges. |
| `zutcp/src/ZutcpOptions.hh` | Create in phase 5 | Option negotiation/state declarations for MSS, scaling, timestamps, SACK/DSACK, ECN and Fast Open. |
| `zutcp/src/ZutcpOptions.cc` | Create in phase 5 | Bounded option parsing/packing and negotiation-absent behavior; final encoding fits TCP option space. |
| `zutcp/test/ZutcpSeqTest.cc` | Create | Sequence wrap, timestamp-free full-cycle comparison ambiguity, PAWS profile distinction, partial acknowledgment and covering-packet retransmission self-tests. |
| `zutcp/test/ZutcpOptionsTest.cc` | Create | Negotiated/absent options, timestamp/PAWS boundaries, SACK/DSACK and cookie encoding. |
| `zutcp/test/ZutcpRxAccountingTest.cc` | Created in phase 1; expand with admission integration | DP-19 slot/account token lifetime, alias charges, off-owner heap replacement/final release, return after connection teardown, free-list reconciliation and same-layout restart. Primitive tests and native provider lifetime checks pass; connection admission remains open. |
| `zutcp/test/ZutcpRxAdmissionTest.cc` | Created in phase 1; expand acceptance | Existing byte-credit/reassembly admission extended to DP-11 default/nondefault frame caps, reserve validation, gap/control allowances, heap replacement and cross-connection pressure. Unit refusal/ACK/service cases and native Stack pressure coverage are implemented; broader fairness/load coverage remains open. |
| `zutcp/test/ZutcpCxnLimitTest.cc` | Create | Connection admission counts, failed establishment retirement and capacity reuse. |
| `zutcp/test/ZutcpPluginTest.cc` | Create | Phase-1 packet service with required unsupported connection failures, then isolated native-to-Zi callback/context mapping, Tx-owned graceful/abrupt close dispatch, once-only completion, plugin-owned state through graceful/abrupt/peer shutdown, discarded trailing sends, repeated close, half-close and traffic counters read through both plugin connection and unchanged Ztcp/Ztls link telemetry. |
| `zutcp/util/Makefile.am` | Create | Build standalone endpoint/peer tools and distribute network fixture helper. |
| `zutcp/util/zutcppair.cc` | Create | Deterministic native or plugin-backed client/server endpoint, payload checks, requested pool geometry/counts and ZiMxParams thread configuration. |
| `zutcp/util/zutcpkernelpeer.cc` | Create | Ordinary kernel-socket endpoint with the same application framing for both interoperability directions. |
| `zutcp/util/zutcpfixture.sh` | Create | Reuse Zpkt fixture operations with transport ports, packet-loss/reordering controls and bounded test residue; never modify unrelated networking. |
| `zutcp/itest/ZutcpAPITest.cc` | Move/adapt copied file | Destination of the copied API/network workflows; preserve corresponding phase-specific regressions. |
| `zutcp/itest/ZutcpRuntimeTest.cc` | Move/adapt copied file | Destination of copied complete-runtime endpoint tests. |
| `zutcp/itest/ZutcpSockTest.cc` | Move/adapt copied file | Destination of copied network endpoint/coexistence tests. |
| `zutcp/itest/zutcppairtest.cc` | Create | Persistent per-slice veth working-pair smoke, duplicate/loss setup, ordered payload and close. |
| `zutcp/itest/zutcpplugintest.cc` | Create | Ztcp/Ztls-facing endpoint fixtures using existing send setup and implemented TLS packet output, plus the incremental receive prerequisite through builtin and stub-backed buffers on the same Ztls path. |
| `zutcp/itest/zutcppooltest.cc` | Extend in phase 1 | Application/control/Rx pool pressure, aligned TLS records fragmented/coalesced across packets, Rx UMEM-to-heap growth, descriptor progress and reference retirement in a real pair. |
| `zutcp/itest/zutcpfeaturetest.cc` | Create | Option combinations, loss/reordering, windows, FIN/reset/half-close, close timeouts and late-packet tuple reuse and bounded closed-history FIFO eviction, early-data authorization/fallback and replay boundary as the slices support them. |
| `zutcp/itest/zutcpthreadtest.cc` | Create | Direct mx Rx/Tx ownership in every phase, no independent Zutcp thread settings, owner-directed handoffs, timer callbacks, observers and drain ordering. |
| `zutcp/interop/Makefile.am` | Create | Build/run independent TCP-peer interoperability drivers and their TAP cases, following BUILD.md; no scripted-protocol harness or adapter targets. |
| `zutcp/interop/README.md` | Create | Document independent Linux peer setup/versions/options, both roles, supported scenarios, feature gaps and captured artifacts; no tool revision patching. |
| `zutcp/interop/zutcpkerneltest.cc` | Create | Zutcp client/kernel server and kernel client/Zutcp server over veth; assert the intended backend actually handled traffic. |
| `zutcp/bench/Makefile.am` | Create | Build measurement harness independently of correctness test targets. |
| `zutcp/bench/README.md` | Create | Reproducible Clang release/-pg workflow and measured configuration/artifact interpretation. |
| `zutcp/bench/zutcpbench.cc` | Create | Matched kernel/Zutcp short-message request/response and stream workloads with recorded effective settings. |
| `zutcp/bench/run-profile.sh` | Create | Configure existing Clang release profiling mode, collect -pg artifacts, record revisions/settings and run comparable before/after measurements. |

#### Preparatory execution and independent Zpkt gate

The source snapshot, independent historical gate and mechanical copy/rename have
already executed. Preserve their artifacts; the current checkpoint distinguishes
those results from the corrected raw API. The utility compile repair
and current-source ASan prerequisite refresh are complete. Continue the recorded
phase-1 provider/Stack work, not another copy or backend rewrite.

Then adapt only Zutcp: stable Zi providers over caller-owned pools, direct
original-object completion association, raw Rx attachment, mx readiness/return
notification, control/admission policy and owner-driven lifecycle. Keep AF_XDP
setup and mask compilation in Zpkt. Use the ordered resume point above and the
same working application pair through each following slice.

#### Per-slice execution details

| Slice | Implementation work using the inventoried files | Working-pair exit gate |
| --- | --- | --- |
| 1 | Strip TLS/crypto/migration/multiple streams from the renamed copy; retain Initial/response/ACK, connection IDs, ACK/loss machinery; consolidate Stream into Connection and remove all separate stream types, objects, IDs, registries, APIs and callbacks. Bind copied Rx/Tx roles directly to mx I/O owners and remove independent Zutcp thread selectors. Replace copied UDP I/O with direct IP over Zpkt during this initial stripping. The live protocol must use Zpkt with TCP's IP protocol number and base header/ports/checksum, retaining the agreed Initial/ACK payload; no UDP envelope, kernel socket mode or fallback is accepted. Directly construct payload/headers in registered backing. Use the DP-8 minimal mx plugin shell to service Zpkt with direct Zutcp execution on mx Rx/Tx. Add the separate control pool and fixed-frame Rx admission before acknowledgment commitment. | Native client/server exchanges framed application bytes over veth/Zpkt using TCP-aligned IP carriage, before porting complete TCP sequence/state behavior. Verify the Stream concept is absent and connection-level reassembly/retention works, direct mx Rx/Tx ownership, bootstrap duplicates/loss, bidirectional recovery, exact bytes, control/Rx progress under pool pressure and three-phase shutdown. |
| 2 | Use the verified DP-1 hooks and extend the existing Zutcp::Stack packet-service shell with full connection integration; register it before allocator factory calls. Preserve existing mx I/O execution while extending native/plugin connection mapping. Map callbacks, send results, Rx stub replacement notifications/packet attachment, lifecycle and telemetry through Zi. | Native and existing Ztcp/Ztls-facing fixtures exchange the same intermediate protocol; count/geometry requests reach independent pools, no fake kernel FD is needed, and every lifecycle path works through start/stop and final backing retirement. |
| 3 | Port retained byte offsets, receive ordering and ACK evidence to TCP sequence ownership while retaining the intermediate envelope. Keep explicit wire-width/modulo comparisons separate from internal retained-range ordering. Send covering original packets for unaligned missing ranges; do not mutate in-flight headers. Preserve RTT/NewReno/pacing and provide cumulative-ACK/RTO operation. | Existing pair works under partial ACKs, duplicate/reordered packets and loss with bounded retained backing; packet records retain original ranges, with one packet per registered backing allocation. |
| 4 | Port credit to advertised receive/send windows, zero-window persist and capacity reopening. Port establishment and FIN/reset/half-close to byte-sequence lifecycle. Retire native routes/timers on owners; preserve minimal closed-tuple history in the configured capacity-bounded ring and apply sequence-based reuse decisions. | Pair stalls/resumes under receiver pressure, fills a missing segment without exhausting ingress backing, closes both directions and reconnects without stale callbacks/state. |
| 5 | Port ACK ranges to bounded TCP SACK blocks, DSACK semantics and reneging retention. Implement scaling, timestamp exchange/PAWS and timestamp-free ambiguity/lifetime behavior. Preserve option-absent fallback and every earlier owner/backing invariant. | Pair exercises negotiated/absent options, small packets, SACK holes/duplicates, scaled windows and timestamp boundaries with exact application delivery. |
| 6 | Adapt existing send-time/loss/probe machinery to RACK-TLP and existing ECN marking/accounting to TCP feedback and NewReno response. Keep RTO/persist and cumulative-ACK fallback. | Pair makes progress through tail/multiple loss and reordering, cancels timers safely, and responds to marking while retaining non-ECN operation. |
| 7 | Port default-off application early-data hooks; implement TCP cookie/setup-data semantics and ordinary fallback. Preserve queued data on denial/rejection and distinguish per-attempt duplicate handling from cross-connection replay policy. | Pair demonstrates explicit authorization, disabled/ineligible early data, cookie reuse/rejection, loss/fallback and correct early/connected callback ordering without transport transaction deduplication. |
| 8 | Finish standard TCP header/options/checksum/MSS/IP representation and Zutcp protocol demultiplexing; delete intermediate frame/parameter/CID/version machinery. Keep both endpoint applications unchanged at the selected interfaces. Run the independent kernel TCP peer in both roles against actual Zpkt packet I/O, with recorded peer configuration and network-fault scenarios. | Zutcp↔Zutcp over veth/physical hosts; Zutcp client↔kernel server and kernel client↔Zutcp server over veth; independent-peer scenarios pass with explicit capability gaps recorded. Capture standard TCP packets and prove no intermediate envelope remains. |

The eight slices are cumulative revisions, not maintained protocol compatibility modes. Use the same endpoint/test framing throughout. Expand an individual slice into smaller working-pair commits where necessary; do not replace its end-to-end gate with isolated codec or recovery tests.

#### Review and execution disposition

The earlier design/readiness reports are historical. They establish neither
acceptance of the corrected raw API nor completion of any Zutcp transport slice.
The current boundary, implementation checkpoint and author corrections in this
plan take precedence over their expanded backend contracts.

Zi/Ztcp remain frozen inputs. Use their current allocation, payload-mps,
connection context and lifecycle hooks. Ztls packet output and the separately
recorded incremental receive input require integration verification in phase 2.
No independent backend worker, endpoint registry, scheduler runtime or Zi adapter
is to be reintroduced into Zpkt during that work.

#### Verification commands and artifacts

Configure changed Autotools inputs through z.config with reconfiguration, then build dependencies from the top level. Use the current checkpoint for already executed results; the commands below define the continuing verification gates under the retained ASan configuration.

| Check | Entry point | Evidence |
| --- | --- | --- |
| Full configured build | `make -j8` in the reused Clang/ZDEBUG/ASan tree; when configuration inputs require regeneration, preserve `z.config -L -D` and the existing options | New include/export/build wiring works without changing existing module builds. Use the actual deployment dependency flags already selected for the workspace. |
| Zpkt self-tests | `make -C zpkt/test -j8`, then `make -C zpkt/test test` | Ring/pool/lifetime checks emit TAP and pass without network fixtures. |
| Independent packet integration | Build zpkt/util and zpkt/itest, then `make -C zpkt/itest test` in the configured privileged fixture | Raw packet pair, wake/fairness/coexistence and teardown results; preserve failure residue. |
| Zutcp self-tests | Build zutcp/src then zutcp/test; `make -C zutcp/test test` | Current-slice codec/state/flow/recovery/buffer assertions pass. |
| Working-pair regression | Build zutcp/util and zutcp/itest; `make -C zutcp/itest test` | Current intermediate/native/plugin pair and pressure/lifecycle evidence for each slice. |
| TCP interoperability | Build zutcp/util and zutcp/interop; `make -C zutcp/interop test` | Independent TCP-peer scenario results in both roles, with explicit backend identity and packet captures. |
| Development/correctness acceptance | Reuse Clang/ZDEBUG/ASan for every slice; `ASAN_OPTIONS=detect_leaks=1:abort_on_error=1` on applicable tests | Current-source sanitizer and leak results; no repeated switch to release for acceptance. |
| Dependent rebuilds | Apply REBUILD.md phase order/freeze/reuse/batching with ASan overriding its plain-debug mode | Consistent instrumented dependency closure, shared eight-job budget, affected test gates and top-level build consistency. |
| Memory debugging | Run ASan/LSan in the active tree; use a separate compatible non-ASan build for any needed Memcheck | Preserve sanitizer development mode and record the exact source/build scope of each result. |
| Profiling/tuning | `./z.config -L -p <prefix>`, clean top-level build, then the recorded bench invocation | -pg profiles, compiler/source/runtime settings, author/agent analysis and comparable before/after measurements; no numerical acceptance gates or compiler-PGO mode. |

Tests must never silently pass because privileged setup, a required independent peer was unavailable. Report a visible skip for a deliberately unavailable environment and retain that coverage gap in results; final slice acceptance needs actual configured runs. Setup/cleanup records only fixture-owned resources, preserves existing reservations/XDP users, and does not make veth a claim about NIC hardware zero-copy.

*Drafted with EGM*

The historical review reports above predate the incremental receive migration in
the incremental Rx execution record. Its parser/backend, storage, kernel-pair and stub-backed verification
evidence must be recorded separately; those reports do not validate the new Rx path.

Author build-scope correction (2026-11-14): focus on completing Zutcp.
Do not rebuild beyond Ztls or rebuild unrelated downstream consumers. The owned
top-level make was stopped (not a source failure); its closed log is preserved
in isn-integration-current/closed-data-repair/root-build-stopped.log. No compiler
remained before applying the reviewed DATA-history and synthetic-origin fixes.
Build only Zutcp: source first, then its module/tests/examples using -j8.
Zutcp does not depend on Ztls. The optional TLS application fixture may link the
existing stable Ztls build; do not rebuild Ztls or its consumers. This overrides
the generic top-level build convention for this task.

Author test-scope correction (2026-11-14): Ztls-over-Zutcp is a Phase-8
acceptance test, after Zutcp implements complete TCP. Do not build or test it
in Phase 4. Zutcp does not depend on Ztls; Zutcp is an optional dependency of
Ztls. Use the six current non-TLS Zutcp itest programs plus existing Zpkt
packet checks (10 programs / 105 parent cases), and preserve the 44 wire-evidence
sets including the new SYN/SYNACK loss markers. Earlier restored-TLS runs are
historical evidence, not current gates. Do not fix or rebuild external TLS
dependencies for Phase 4. The in-flight normal-module build was already started;
subsequent module builds explicitly select src/test/example and six itest targets.

## Accepted native SYN/ISN and close recovery — 2026-11-14

`review_context/zutcp-execution/isn-integration-current/results.json` records
24 unit programs/243 cases and10 packet programs/105 cases PASS ASan/LSan,
no skips;44 completed wire-evidence sets archived/hash-verified. Zutcp source
and scoped test/example/six-itest builds pass without warnings. All518 frozen
core files match. No TLS or unrelated dependent build is part of this gate.
Actual SYN/SYNACK sequence origins, stable retransmissions, final ACK validation,
wire wrap, pending reset/failure, and retired DATA-before-FIN cumulative ACK
recovery are integrated and verified. Earlier failure logs/captures and narrow
fixture/parser corrections remain preserved. Phase4 stays active for the
explicit sequence-qualified retained-tuple reuse requirement; phases5–8 remain.

Apply the author's final "STOP ... potential Zutcp DEPENDENTS" scope to both
Ztcp and Ztls application adapter fixtures: defer them to Phase8. Subsequent
Phase4 builds explicitly select five transport itests (pair,pool,stack,ip,mx),
plus src/test/example. Cumulative packet runs select those five plus the four
existing Zpkt checks (9programs/101cases,44wire sets). The previous10/105 run
remains historical exact evidence; no further application-dependent fixture
build/test is needed before the final interoperability phase.

## Phase 4 exit accepted; Phase 5 active — 2026-11-14

Sequence-reuse checkpoint `review_context/zutcp-execution/sequence-reuse-current/`
contains results.json and phase4-exit-audit.md. Final24unit programs/247cases and
9transport/Zpkt programs/101cases PASS ASan/LSan, no skips;44 completed wire sets
archived. Both actual passive probes pass. Source/test/example/five-itest builds
pass warning-free;518 frozen core files match. Same-tuple eligible sequence reuse,
current-history route revalidation, tuple exclusivity, old DATA/FIN isolation and
uncommitted failure protection are implemented and verified. Rejected factory
raw-task lifetime was concretely reproduced and narrowly repaired/tested.

Phases1–4 are complete under their cumulative intermediate-wire milestones.
Phase5 now executes SACK/DSACK and reneging retention, scaling, timestamps/PAWS,
optional-extension fallback and timestamp-free/full-cycle ambiguity evidence.
RACK/TLP/ECN remain Phase6; TFO Phase7; final interoperable TCP and Ztcp/Ztls
application-dependent integration Phase8. No broader root/dependent rebuild.
