# zquic performance improvement plan

Status: finalized plan, updated with the second TCP tuning transcript.
Implementation and QUIC validation remain pending. Based on
[`zutcp_perf_transcript.md`](../../zutcp/000_userspace_tcp/zutcp_perf_transcript.md),
[`zutcp_perf_transcript2.md`](zutcp_perf_transcript2.md), and source inspection.
The first assessment used `fec7a2c4f` plus uncommitted changes; this follow-up
uses TCP milestone `76fdf49bb` plus the existing uncommitted QUIC edits.
This assessment did not change transport code or run performance benchmarks.
Source findings below are
distinguished from measured results in the TCP transcript. The recorded review
resolutions and subsequent user decisions are incorporated below; see the
[resolution record](goldfish_review_report.md). That record describes the first
finalization; the transcript-2 additions below have not undergone another EGM review.

## Direction and scope

Apply the same optimization strategy to both transports. `zutcp` exchanges
packets with `zpkt`; `zquic` exchanges packets with `ZiMultiplex`. Above that
boundary, both have packet processing, ordered stream delivery, retained Tx
ranges, ACK processing, recovery, owner handoffs, and buffer reclamation.
The backend difference changes where an optimization belongs, not whether
ordinary transport processing should have a short path.

The target is lower small-message latency and less work per delivered message,
with sustained throughput and bounded resource use. Prioritize:

1. A short established, current-key, in-order Rx path.
2. Immediate submission of eligible Tx packets, with nonessential bookkeeping
   following submission in the same owner turn.
3. A hub-level congestion-control flag whose disabled path is a plain,
   non-atomic load and predicted fall-through; benchmark with it disabled.
4. Cache-line isolation of shared state and independently owned Rx/Tx data.
5. Independent atomic publications that eliminate routine Rx/Tx protocol-state
   copy posts, while preserving incoming peer ACK handoff to Tx recovery.
6. Fewer unnecessary dispatches, timer updates, and empty service jobs.
7. Every QUIC queue/ring implements `Ztc::Queue` and registers with `Ztc::HubMgr`,
   with complete queue CSVs and existing queue-ID conventions.
8. Reuse eligible timer reservations and tune named heaps/hashes from measured
   demand; verify scheduler overflow, fallback allocation and memory cost.

Work includes `zquic` and directly justified changes in `zi`, `zm`, and `ztc`.
It does not require adding AF_XDP to QUIC. Use the existing packet allocator
factory and UDP backend. Do not add a private sender thread or completion pump
to `zquic` to imitate the `zpkt` implementation.

Publish an eligible packet immediately. Packetizing frames already available
and draining an existing queue are useful bounded work; waiting for future
messages to form a batch is outside this plan. Keep recovery and urgent protocol
work progressing under bulk application traffic. Zero-copy and fewer syscalls
are optimization objectives, not conditions that block other improvements.

Repository rules remain applicable: [engineering](docs/GUIDELINES.md),
[I/O ownership](docs/IO.md), [audit](../../zfix/000_session_repair/audit.md),
[framework storage and sharding](docs/FRAMEWORK.md), and
[zquic guidance](zquic/GUIDELINES.md). Use Z allocators, intrusive structures,
`ZmAtomic` where synchronization is necessary, and `Zm::CacheLineSize` rather
than a literal cache-line size.

## What the TCP work establishes

The first transcript is an experiment history, not a list of proven speedups.
Its final combined Rx/Tx changes, congestion-control option and replacement
sender loop had not completed combined validation or benchmarks at that point.
The second transcript subsequently validates a TCP milestone and adds further
tuning; distinguish its measured outcomes from intermediate failed candidates.
Neither source presence nor the TCP milestone establishes QUIC acceptance.

| TCP finding or candidate | Application to QUIC |
| --- | --- |
| Repeated packet checks and general reassembly work remain on ordinary traffic; final candidates 1–5 appear around transcript lines 262337–262393. | Organize the established current-key branch and specialize contiguous STREAM admission. Defer cached validation tokens and repeated CID-lookup removal pending profiling and design. |
| Tx recovery bookkeeping precedes publication; immediate output was explicitly requested around lines 270092–270496. | Keep essential recovery ownership and packet-number accounting before submission; move nonessential diagnostics and timer selection after submission in the same owner turn. |
| Serial empty CQ checks represented roughly 51–72% of native Tx scheduler entries in the service census. | Count QUIC/backend service amplification. Reuse completion delivery already supplied by `ZiMultiplex`; do not import a self-reposting poller. |
| LL0 wake-during-spin and LL1 overflow-progress defects were repaired; LL1 helped serial latency but hurt some loaded cases. | Inherit the shared repairs, verify their build identity, retain LL0 as the initial benchmark setting, and assess actual CPU topology before changing spin policy. |
| Coalesced active/parked notifications reduced kernel entries. | Measure backend service amplification; defer wake-protocol redesign until profiling and a separate race-safe transition design justify it. |
| Holding ACKs reduced pure ACK traffic; avoiding needless ACK timer churn reduced wakeups. | Use independent atomic ACK publications and an Rx-owned ACK deadline; preserve per-space ranges, generations and current callback/piggyback ordering. |
| Smaller captures, merged publications, larger scheduler rings, FILL batching, and single-pass timestamps repeatedly failed retention gates. | Treat reduced counts as mechanism evidence, not a latency result. Avoid another long sequence of unmotivated micro-tuning experiments. |
| Pool exhaustion and held-message overtaking caused real high-scale failures. | Exercise bounded stream/packet pressure, producer resumption, ordering, and teardown before interpreting high-load timing. |
| `-pg` dominated one profile; instrumented results differed from normal timing. | Use optimized, uninstrumented binaries for acceptance and separate diagnostic runs for counters/tracing. |

The quantitative TCP observations above are historical and workload-specific.
They are not estimates of QUIC overhead or promised QUIC gains. The most relevant
later transcript checkpoints are the scheduler result near line 258636, the
combined-work authorization near line 270027, and the incomplete-validation
checkpoint near line 279890.

### Follow-up TCP evidence and QUIC decisions

The second transcript ends with committed milestone `76fdf49bb`, documented in
[zutcp/bench/MILESTONE.md](zutcp/bench/MILESTONE.md) and its
[results record](zutcp/bench/results/2026-11-15-milestone.json).
Its final 48-run comparison verified 4,256,000 replies, 96 endpoint drains and
480 telemetry CSVs. Timer reservation reuse and advancing-peer-ACK coalescing
were measured together: at 128 connections, native throughput rose 20–21% and
p99 fell 32–41% relative to the retained tuned TCP build. Relative to kernel TCP,
serial throughput was 51–55% higher and median RTT 37–40% lower. These are
different comparisons, with one observation per configuration, CC disabled only
on native TCP, and no isolated attribution to either latest optimization.
Serial outliers and some tails worsened; overall callback/context-switch counts
did not fall. These results motivate QUIC experiments, not projected QUIC gains
or a relaxation of this plan's repeated-run acceptance gates.

| Transcript-2 evidence (line ranges) | Decision for QUIC |
| --- | --- |
| Actual layouts exposed inherited links, timer nodes and adjacent packet-slot sharing; allocation alignment also needed repair (3432–12696). | Extend §1 to scheduler-owned timer nodes, provider return metadata and changed telemetry bases; verify actual allocations and strides after each change. Do not copy TCP's padding sizes. |
| Normal ring posts execute captures in place; allocation stacks implicated overflow fallback. A fallback backlog sends later posts to the heap without another full encounter (21267–23524, 55197–56183). | Keep `full`, fallback entries and `Scheduler.Fn` backing allocations distinct. Trace allocation stacks; fix excess work before changing fixed ring sizes (§6/§8). |
| Named cache/hash tuning removed targeted backing allocations and native hash resizing; a wrong request-hash configuration key survived until readback (34468–36976). | Add cold, measured QUIC heap/hash tuning and configuration readback (§9), including the mx request hash. Retain an untuned control and report footprint. |
| Publishing sent state after send acceptance still races an immediate peer. The final repair publishes before AF_XDP visibility and removes deferred ACK-validation packets (40160–47466). | Keep QUIC sent-record installation and PN advancement before `sendPkt()` (§4). ACK validation already belongs on Tx; introduce no Rx validation packet queue or Rx→Tx→Rx validation loop. No XDP commit hook is needed for this selected QUIC path. |
| Fresh passive links missed initialization that reset-heavy fixtures supplied; early application input also outran Tx readiness (26368–31167, 47865–54022). | Test constructor-only client/server startup and 0-RTT response readiness, not just reset-created links. Reuse existing delivery storage and setup checkpoints if a gap is demonstrated; no steady-state readiness post. |
| Reuse earlier timer wakes for later logical deadlines; test callbacks already handed off by the scheduler and null-time sentinels (53902–57937). | Select owner-local reservation reuse for PTO, loss and idle timers, with token/generation checks and hard teardown cancellation (§5). |
| Advancing TCP ACKs share a latest scalar snapshot and one pending notification; exceptions preserve SACK/window/lifecycle evidence (58202–62884). | Evaluate coalescing peer-ACK notifications separately from outgoing ACK publications. QUIC ACK ranges, delay, ECN and recovery effects need preservation; a largest-PN-only overwrite is not selected (§5). |
| Final combined gains coexist with 1,876 scheduler full encounters and 694,753 callback backing allocations (63110–63706). | Keep overflow and serial tails visible even when delivery and throughput pass. A TCP milestone does not waive QUIC queue-pressure gates or prove that total posting fell. |

The TCP plugin's `ZiMxPlugin::allQueues()` discovery is specific to its backend.
Keep the recorded QUIC decision to register actual queues with `Ztc::HubMgr`;
mx enumeration remains the source for scheduler/plugin queues. Normalize queue
telemetry naturally, leave unsupported fields unset, and always count bounded
queue/ring overflow. Do not add hot counters merely to fill every CSV column.

## Current QUIC path and existing improvements

Source entry points are mapped in [zquic/README.md](zquic/README.md).

| Area | Current implementation and implication |
| --- | --- |
| UDP ingress | `EndpointCxn::recv_1()` in [Zquic_.hh](zquic/src/Zquic_.hh) transfers the original `io.buf` and address/ECN metadata. Preserve this ownership transfer. |
| Dispatch | `Server::endpointDatagram()` in [Zquic.hh](zquic/src/Zquic.hh) always calls `rxRun`; `CliLink::endpointDatagram()` already uses `rxInvoke`. Default hub Rx/Tx owners are the corresponding mx owners. The server has a concrete same-owner dispatch candidate. |
| Packet receive | `receiveDatagram_()`, `rxProtShortPkt()`, and `consumeProtFrames()` in [ZquicLink.hh](zquic/src/ZquicLink.hh) handle routing/path accounting, protection, duplicates, frame dispatch, and ACK publication. |
| Stream receive | `Stream::receiveFrame_()` in [ZquicStream.hh](zquic/src/ZquicStream.hh) constructs scratch spans, calculates novel ranges, totals bytes, and queues retained packet slices even for contiguous input. |
| Tx construction | `notifyTx_()` already calls the link's flush directly on Tx. `flushCtlStreamsTx()` gathers available ACK/control/STREAM frames; `sendProtShortPkt()` encrypts into final provider backing. |
| Tx recording | `sendProtShortPkt()` calls `recordProtPktTx()` before `sendPkt()`. Recording allocates/indexes sent-packet metadata, retains frame ranges, updates NewReno, and schedules recovery timers. |
| ACK generation | `AckManager` already has an implicit contiguous packet-number head, sparse ranges, a two-packet threshold, and a first deadline. `AckPost` already coalesces updates, using a shared `ZmPLock`. |
| ACK completion | `ackSentTx_()` clears the Tx snapshot and posts a generation back to Rx. Incoming peer ACKs separately post `processAckFrameTx_()`. These are different obligations. |
| UDP output | Each physical endpoint already uses intrinsic `TxPkt` nodes and `ZiTx`, with a 4096-datagram limit including the active head. The common completion turn advances successors; the former per-packet completion scheduler pump is already gone. |
| Recovery timers | PTO, loss, and idle scheduling already skip certain unchanged armed deadlines. `recordTxPkt()` and `recordProtPktTx()` both reach PTO scheduling; measure redundant selection work before altering it. |
| Pacing | `Pacer` exists in [ZquicSched.hh](zquic/src/ZquicSched.hh), but the inspected runtime has no `Pacer` member/use. Do not claim that a live pacer is the current bottleneck or claim savings from disabling an unused helper. |

The existing uncommitted `ZquicLink.hh` edits restrict ACK-delay timer operations
to Application Data, cancel that timer after sending an Application Data ACK,
ignore empty expiry, and generation-check queued stream opening. Preserve them
in the baseline; timer changes below must explicitly supersede their behavior
with equivalent lifetime and packet-space guarantees.

## 1. Audit and repair ownership layout

The declaration audit found 19 explicit `ZmAtomic` members in `zquic/src`,
plus ACK-mailbox and logger locks. The audit must also cover inherited atomic
reference counts, intrusive nodes, allocator returns and application-derived
tails. Read/write ownership, not the presence of the word `atomic`, determines
the required cache-line boundary.

Use `alignas(Zm::CacheLineSize)` on complete storage aggregates. An aligned
aggregate's size must be a multiple of that alignment; check its placement and
stride in concrete allocations. A leading aligned scalar alone is insufficient.
Keep immutable configuration first, shared coordination next, then independently
isolated Rx and Tx groups. Use existing Z heaps and intrusive structures.

Select these member treatments for the first implementation:

| Storage | Selected treatment |
| --- | --- |
| `Link::m_disconnecting`, `m_publicLinkState`, `m_publicCloseError` | Retain all three atomics and their current publication semantics. Put them together in an aligned shared aggregate, separate from preceding bases/immutable fields and the ACK mailboxes. Public state is also queried by application APIs; do not remove its synchronization as a telemetry-only change. |
| `LinkRxDiag::{datagramsRx,bytesRx}`, `LinkTxDiag::{packetsTx,bytesTx}` | Convert these four counters to ordinary `uint64_t`; they have one owner writer and approximate external telemetry readers. Update `.load_()`/`.store_()` call sites. Keep the Tx packet count present in release because flush progress uses it. Place the complete live Rx and Tx diagnostics in separate aligned aggregates. Keep returned `LinkDiag` snapshots compact. |
| `Stream::m_txQueueCount` | Retain atomic producer admission. Place it in its own aligned shared aggregate. Keep `m_txQueueMax` and published callback configuration outside that write-shared line. Do not transfer admission to Tx or add a new public stream admission API. |
| `EndpointCxn::m_closing` | Retain its atomic close arbitration in an aligned shared aggregate, separated from the `ZiConnection` and `ZiTx` base tails. |
| `CliLink::m_udpReadyCount`, `m_udpReady` | Retain both atomics in one aligned readiness aggregate, separated from all preceding bases and the client Rx/Tx groups. |
| `SrvLink::m_handshakeDoneSent` | Retain atomic protocol publication in its own aligned aggregate. |
| `AckPost` | Retain its lock and all existing fields. Align the entire type so every array element has an aligned extent/stride; move the array from the Rx section to the shared section. Keep this mailbox only for exceptional range/epoch/pressure handoffs; ordinary publications use §5. |
| `Endpoint_::m_rxDiag`, `m_txDiag` | Put each live aggregate in a separate aligned owner block. Put Rx-written physical identity/status in the Rx block, outside Tx diagnostics; retain existing cross-owner identity publication semantics. Keep returned `EndpointDiag` compact. |
| `ZquicLogger` | Retain all seven atomics and both existing locking mechanisms. Separate queue coordination, producer statistics (`recordsEnqueued`, `recordsDropped`, `ringBackPressure`), writer statistics (`recordsWritten`, `writerFailures`, `bytesWritten`), and writer formatting state into aligned groups. Retaining atomic writer statistics also covers initialization/finalization paths; this change does not invent a per-producer registry. |

For `Link`, `Stream`, `CliLink`, `SrvLink` and `Endpoint_`, turn each existing
Rx/Tx member section into a complete aligned owner aggregate, preserving field
membership except for the explicitly moved shared/diagnostic fields above. This
defines both boundaries and protects the final group's extent against derived
members. Use ordinary structs with unprefixed fields and owner accessors where
needed, following `docs/STYLE.md`; do not add synchronization to owner-local data.

Inherited state requires a separate, mandatory layout checkpoint before editing
those types. `StreamQueue::Node` contains Tx links and a shared reference-counted
base; `ZmPQRx` is Rx-owned. Member grouping cannot prove their separation.
Stage A produces `zquic/bench/layout.md`: for every concrete test/benchmark
client/server link, stream and endpoint, record base/member offsets, byte extents,
writer/readers, cache-line intervals, `sizeof`, `alignof`, allocator type/ID and
actual allocated addresses. Include debug/release logger, array strides and
application members immediately following transport bases. Classify every overlap
as necessary sharing, false sharing, immutable sharing or unproven ownership.

The chosen repair rule is local owner/base storage separation, preserving
intrusive links and atomic reference counting. Do not globally pad `ZmObject`,
`ZmPolymorph` or `ZmPQRx`. If a shared base embeds independently written storage
that cannot be separated within the manifest below, Stage B is blocked for that
type: append its exact local declaration change and dependent paths to
`layout.md` for design review before implementation. This is an explicit remaining
layout-design checkpoint, not permission to choose an inheritance refactor while
coding. Report all such cases; do not mark the cache-line audit complete with
unresolved false sharing. Padding only named members is not an acceptable result.

Check the disabled named-heap path too: `ZmNHeap<T>` currently passes `alignof(T)`
to enabled recycling heaps, but its disabled-ID path calls ordinary global
allocation. In `zm/src/ZmHeap.hh`, select matching global aligned new/delete when
`alignof(T)` exceeds the default new alignment; preserve the existing ordinary
and placement-new paths otherwise. Test named, disabled-ID and `Enabled=false`
concrete types in `ZmNHeapTest.cc`, including adjacent allocations. Do not add a
module-local allocation wrapper.

`ZquicLayoutTest` checks owner-block boundaries, mailbox stride, actual heap
alignment and concrete derived tails. Use compiler record layouts for private
base fields rather than invalid `offsetof` assertions on non-standard-layout
classes. Report object/memory cost at 1, 16 and 128 connections. Cache-to-cache
profiling is optional supporting evidence; source alignment alone is not a
measured contention result. Keep the hub CC flag in immutable-after-init storage.

Include `ZmScheduler::Timer` nodes in shared storage: the scheduler control
thread changes their intrusive links even when callbacks run on QUIC Tx/Rx.
Isolate nodes from owner-local logical deadlines/reservations and packet state.
Audit packet-provider return/free-list metadata, inherited notification flags,
adjacent slots and allocator bases at the Zi boundary; include external provider
layouts in the evidence rather than assuming every packet uses builtin backing.
Retain kernel-defined layouts and necessary shared atomics. Any provider repair
outside the manifest requires its concrete layout and dependent paths first.

Re-run compiled layout checks after queue inheritance, timer fields or ACK
notification state changes. Verify the initialization/reset writers as well as
steady-state writers: padding does not repair an off-owner write. Report the
cost of any per-slot isolation across the entire configured pool and all heaps,
not just `sizeof(Link)`. TCP's 48-byte slot padding and 128-byte connection growth
are historical observations, not QUIC sizing constants.

## 2. Hub-level congestion-control switch

Add `HubParams::congestionControl(bool)` and inline
`Hub::congestionControl() const` in `zquic/src/Zquic.hh`. Store one plain `bool`
in hub configuration, copied during stopped-state initialization and never
mutated while running. Keep the library default enabled. Every primary benchmark
explicitly sets false on both hubs and records that setting in its output.

Every congestion-only hot operation has this shape:

```cpp
if (ZuUnlikely(app()->congestionControl())) {
  // All congestion-controller work for this operation.
}
```

Disabled is the fall-through path: one non-atomic boolean load, no policy object,
lock, environment read or virtual lookup. Do not emulate it with a huge cwnd.
Group related enabled work behind one check per operation.

Apply the following function-level rules in `ZquicLink.hh`:

- `sendBudget_()`: initialize congestion allowance to active packet capacity;
  only inside the guard clamp it to NewReno allowance. Preserve PMTU and
  anti-amplification limits. PMTUD probe gating uses the same guarded controller
  check after path/size checks.
- `congestionAllowance_()`: return the existing unsigned maximum as unrestricted
  allowance by default; read `cwnd` and controller bytes-in-flight only inside
  the guard. Packet construction still clamps to path capacity; this return is
  not a synthetic controller window.
- Sent/discarded packets, ACK growth staging/commit, loss/persistent congestion,
  ECN controller response and packet-space discard: guard controller operations
  together, including controller-only diagnostic reads. Preserve `PktTxSpace`
  accounting, retained references, loss/ACK retirement, RTT, PTO and backoff.
- ACK completion: retain bounded recovery before fresh-stream flushing. Track
  `retiredData` independently of `congestionOpened`, OR-ing it across bounded
  ACK continuations. Flush on retired data or nonzero allowance; pending loss
  remains serviced even with no controller credit event.
- The ACK scan's recovery-window boundary defaults to zero; only the enabled
  branch reads `m_congestion.recoveryStartTime()`. Growth/epoch handling is
  controller-only, not a condition for retiring acknowledged frames.
- Disabled diagnostic cwnd/ssthresh are zero, explicitly meaning disabled;
  transport bytes-in-flight is the sum from packet spaces, not stale NewReno.
  Qlog-only work stays inside `ZquicLOG`.

Separate transmit ECN policy from receive feedback:

| CC | Existing `ecn` option | Local marking and validation | Feedback about received ECT/CE |
| --- | --- | --- | --- |
| Off | Off or On | Always Not-ECT; no local ECN probe/validation or controller CE response | Maintain packet-space counters and send ACK_ECN whenever the received snapshot has nonzero counters |
| On | Off | Not-ECT; no local ECN probing | Same receive feedback |
| On | On | Existing path probing/marking/validation and CE response | Same receive feedback |

`ecn` controls local marking, not whether the peer receives its feedback.
Initialize every active/candidate/reset path with marking disabled by default;
inside the CC guard apply `app()->ecn()`. In `appendPendingAck()`, select ACK_ECN
from `ack.ecn.any()`, independently of `m_path.ecnDisabled()`. Keep receive
counters and `noteRxECN()` active. Initialize packet marking to Not-ECT; call
`m_path.txECN()` only inside the enabled guard. Apply this to every packet space
and migration/reset entry, preserving existing rules that restrict ECT marking.
Skip local ACK_ECN validation/CE reaction when no locally marked packets exist;
ordinary ACK range validation still runs.

CC-off is an explicit controlled-network policy, outside ordinary
congestion-controlled QUIC behavior ([RFC 9002 §7](https://www.rfc-editor.org/rfc/rfc9002.html#section-7)).
Verify send/ACK/loss assembly for a plain load/test, unlikely branch and no
NewReno helper execution on the disabled path. Test both modes for send beyond
initial cwnd, receiver-credit exhaustion, loss/PTO, PMTUD, key discard, reset and
teardown. For all four CC/ECN combinations, a mixed-mode peer must observe exact
ECT/CE counters in ACK_ECN, not merely local telemetry.

## 3. Shorten ordinary receive processing

### Same-owner ingress

Change `Server::endpointDatagram()` to the existing client-style owner-aware
`rxInvoke` dispatch. Colocated mx/QUIC Rx processes directly; different owners
transfer the original packet once. Preserve its address/ECN metadata. SIDs are
fixed for the hub lifetime, so one physical source cannot switch between direct
and deferred delivery while old posts remain queued. Test both topologies,
multi-endpoint delivery and close/reentry. Do not promise total ordering across
independent sockets where the existing API provides none.

### Established packet path

Keep current packet authentication, header protection, key trials, CID/path
checks, duplicate tracking and frame parser. Structure the existing successful
current-key branch as the likely fall-through; keep old/next-key and error paths
out of it without removing a protocol check. ACK+STREAM remains ordinary input.
There is no new cached validation token or routed-CID API in this implementation.
Deleting repeated lookup/parsing is a later profile-driven design, not an
instruction to guess which checks are redundant.

Do not move ACK commitment or application callbacks. Acceptance follows successful
processing of every frame, including a potentially invalid tail
([RFC 9000 §13.1](https://www.rfc-editor.org/rfc/rfc9000.html#section-13.1)).
Keep existing receive/send/timer timestamps; timestamp propagation is deferred
until a profile identifies the repeated calls and their semantic boundary.

### Contiguous STREAM admission

In `Stream::receiveFrame_()`, keep existing type/id/length/overflow,
`m_rxState.validate()` and FIN/pending-range validation first. After those checks,
select the fast branch with `ZuLikely` when all are true:

```text
frame.length > 0
!frame.fin
frame.offset == m_rxDelivered
m_rxQueue.count_() == 0
packet != nullptr
```

Use `m_rxDelivered`, the transport contiguous-delivery frontier, regardless of
unconsumed input already held in `m_rx`. Do not use application-retired bytes or
packet number. FIN-only, FIN-with-data, zero-length, overlap, duplicates and gaps
use the existing general path. Do not inspect or modify `ZmPQRx`'s internal flags:
the fast path still calls `Rx::rcvd()`, preserving queuing/dequeuing semantics.

The fast branch sets `newBytes = frame.length`, performs the same `ReceiveFlow`
and connection/stream credit checks/updates in the same order as the general
path, constructs one original-backed `StreamRxPQueue::Node`, and passes it to
`Rx::rcvd()`. Then perform the existing `m_rxState.receive()` and
`m_rxAdmitted += newBytes`. Preserve the current `processFrame()` notification
boundary. Factor the single-slice construction into `queueRxSlice()` used by
both branches; do not allocate scratch spans or loop over one span in the fast
branch. Allocation through a named Z heap uses its fatal-allocation contract;
do not add recoverable-null checks to that allocation.

Test-only explicit fast/general selection drives the same frames through both
implementations. Compare delivered bytes, admitted/retired/credit state, retained
packet lifetimes and final errors for held input, pending dequeue, gaps,
overlap/duplicates, multi-stream packets, reset, FIN and credit limits. No runtime
production flag is added for this differential test.

## 4. Submit before nonessential Tx bookkeeping

The first change keeps essential recovery ownership and PN reservation before
submission, and moves only timers and diagnostics after it. It does not introduce
a provisional packet/index transaction or defer potentially failing allocation
until after output. `PktTxSpace::add()`, retained frame references, stream
unacknowledged indexes, path accounting and enabled controller accounting remain
pre-submit. Keep current source range, flow-credit, FIN and shared admission
updates; producer callbacks remain deferred to a later Tx turn.

In `ZquicLink.hh`, split protected-send bookkeeping into:

- `prepareProtPktTx(...)`: the existing record/install work and PN advancement,
  with sent time captured immediately before installing the record. For the
  selected short-header path, omit timer scheduling and packet diagnostics.
- `finishProtPktTx(...)`: packet diagnostics and qlog, `noteAckElicitTx()` where
  applicable, then exactly one PTO selection and one loss-timer selection.
  This routine performs no ownership allocation or packet-index insertion.

Keep `recordTxPkt()` and `recordProtPktTx()` behavior for other packet types by
factoring their common implementation with a compile-time immediate/deferred
finish choice. Only `sendProtShortPkt()` selects deferred finish initially.
Do not add a per-packet virtual policy, runtime allocation strategy or public
API compatibility shim.

The short-header sequence is:

1. Build/protect into the final provider buffer; source/flow/FIN mutation follows
   current packetizer semantics. Retained refs remain available to the caller's
   existing requeue-on-failure path.
2. Capture Tx runtime generation; install the record and essential ownership;
   consume PN once. The PN is not rolled back after submission or refusal.
3. Submit through the existing endpoint. Same-owner false means direct refusal;
   cross-owner true means posted admission and may later become a local drop.
4. On same-generation true, finish diagnostics/timers and perform existing
   `ackSentTx_()` processing using §5’s atomic completion publication, without an Rx post. On false, discard that packet record/controller
   charge, leave ACK obligation pending, and let the caller requeue its refs;
   do not refund flow credit or reinsert the original stream ranges a second time.
   Re-select PTO/loss timers from surviving records after discard.
5. If synchronous reset changed the runtime generation, do not finish or discard
   into the new generation. Reset already owns old record retirement. Return the
   endpoint acceptance result; the caller must generation-check before any
   requeue or control-sent bookkeeping.

No queued peer ACK can interleave within the owner turn. Endpoint `sent()` only
updates local output diagnostics. Test hooks that request nested packetization
must queue that work until the current short-send finish returns: use a Tx-owned
send-depth counter with a coalesced deferred-flush bit, no atomic. Reset does not
zero the active stack-depth counter; stack unwind decrements it. A stale-generation
deferred request is discarded. Wrap only the short-send operation; do not hold
this guard across scheduler turns or introduce a lock.

EAGAIN retains the identical protected packet in `ZiTx`; protocol retransmission
uses a new PN/nonce ([RFC 9001 §5.3](https://www.rfc-editor.org/rfc/rfc9001.html#section-5.3)).
Late drops of accepted cross-owner posts retain ordinary QUIC recovery records.
Do not rewrite sent time at kernel completion or add per-packet owner references.

Tests cover direct refusal, accepted post/late drop, same-buffer EAGAIN,
allocation pressure, inline completion, nested send, reset before/after submit,
PN uniqueness, partial range/FIN and exact producer notification counts. Compare
admission-to-submission timing separately from RTT. Moving recovery indexes after
submission, and changing `consumeTxRange()`'s tree algorithm, are deferred designs;
they are not included in the claimed savings of this first implementation.

### Visibility and exact commit metadata

The TCP follow-up strengthens the pre-submit invariant: peer-visible output
must never precede the state needed to validate its response. QUIC already
posts incoming ACK metadata to Tx and validates it in `ackFrameValidTx()` against
`m_txPN`; it does not need TCP's new cumulative byte frontier on Rx. Keep record
installation, retained ownership and PN advancement before either inline UDP
submission or publication of a cross-owner endpoint callback. Never repair a
visibility race by retaining received packets for later validation. PN gaps and
packet-number spaces also prohibit importing TCP byte-sequence validation rules.

Capture the outgoing ACK's space/generation with the snapshot actually encoded
in the protected packet. `ackSentTx_()` must consume that immutable identity,
not re-read a newer `m_txAck` after `sendPkt()` returns. Keep its success-only
completion publication: QUIC Rx uses it to retire an ACK obligation, not to
validate a peer ACK. A peer responding before that publication may leave a
redundant notification, which must recheck current obligations when executed;
it cannot authorize clearing newer ACK work. No advance on direct refusal.
Moving this completion ahead of UDP admission would need a non-failing commit
contract and is not part of this change. Existing posted-admission/late-drop
semantics remain explicit.

Add a controlled send fixture that pauses inside submission after possible wire
visibility, injects immediate peer responses, and resumes the original call.
Assert that recovery ownership/PN state was installed before entry, Tx processes
peer ACKs after the current owner turn, refused sends do not acknowledge outgoing
ACK obligations, and the encoded generation survives a newer Rx publication.
Exercise fresh passive links without reset, Initial/Handshake/0-RTT, inline and
split owners, reset/rebind and the last isolated ACK. Audit response-producing
early-data callbacks against Tx writer/key/flow readiness; if repair is needed,
use the existing stream input and setup completion with generation checks.
Do not add a retained packet replay queue or a per-message setup handoff.

## 5. Publish ordinary protocol state without scheduler callbacks

The normal in-sequence Rx path must not post a callback merely to update Tx
protocol state. The normal Tx path must not post a callback merely to update Rx
protocol state. In particular, eliminate routine `postAckSnapshot()` delivery,
`ackSentRx_()` posts, ACK-of-ACK trim posts, and MAX_DATA/MAX_STREAM_DATA state-copy
posts on the selected established fast path. Keep incoming peer ACK frames posted
to Tx recovery: processing those ACK ranges is actual owner work, not a redundant
copy of locally derived state. Keep application-data handoffs between different
owners, necessary wire-send notifications, and exceptional lifecycle transitions.

### Independent publications and cache lines

Use `ZmAtomic<uint64_t>` single-writer publications, with release stores and
acquire loads through the framework's ordered assignment/conversion operations.
Do not use relaxed `.store_()`/`.load_()` where metadata ownership depends on the
publication. No atomic increment, CAS loop, seqlock or multi-field lock is needed
for the ordinary frontier updates; advance a local owner counter and store it.

| Publication | Writer → reader | Meaning |
| --- | --- | --- |
| `rxAckFrontier` | Rx → Tx | Highest accepted contiguous PN plus one; zero means none |
| `ackPubSeq` | Rx → Tx | Completed immutable ACK metadata slot sequence |
| `ackFastEpoch` | Rx → Tx | Nonzero established fast-mode epoch; zero disables new fast reads |
| `ackReadSeq` | Tx → Rx | Metadata slots copied into Tx-owned state and reusable by Rx |
| `ackSentGen` | Tx → Rx | Highest Rx ACK obligation generation successfully submitted |
| `ackRetireFrontier[space]` | Tx → Rx | Highest peer-confirmed ACK coverage plus one, for ACK-of-ACK retirement |
| `rxMaxData` | Rx → Tx | Monotonic absolute connection receive-credit limit |
| `rxMaxStreamData` per stream | Rx → Tx | Monotonic absolute stream receive-credit limit |

Do not pack the ACK and receive-credit frontiers into a transaction. Tx may use
older credit limits; MAX_DATA/MAX_STREAM_DATA are absolute nondecreasing limits,
so a stale value advertises less credit rather than granting nonexistent memory.
Tx retains its last transmitted values and never emits a decrease. Use published
limits, not direct reads of Rx-owned `FlowCredit` or stream state, for Tx control
validation. Stream creation/close still establishes and retires the corresponding
Tx registry entry through its existing lifecycle protocol.

Place Rx-written publications and Tx-written publications in different complete
aligned aggregates, outside each owner's private hot fields. Each metadata slot
has aligned extent/stride. Per-stream credit publications are isolated from its
Tx admission atomic and Tx-private range indexes. Add every new atomic and slot
to the layout inventory; 19 is the count in the original source, not a target
count after these changes.

### QUIC ACK metadata without a shared mutable snapshot

A cumulative PN alone cannot supply QUIC's ACK delay, received ECN counters,
range lower bound and key/path context. Do not read those fields from a concurrently
overwritten ordinary struct or combine a newer PN with an unrelated timestamp.
Use a preallocated SPSC metadata array with 64 slots (`AckPubSlots`, matching the
existing ACK range scale as an initial bounded capacity). Report its per-link
memory cost and pressure rate; it is not an unbounded queue or a heap allocation
per packet.

Each immutable slot contains sequence, ACK generation, first/largest PN, largest
PN receive time, three ECN counters, and the current fast-mode epoch. Key generation
and target path are established as Tx-owned immutable epoch context by the
existing handshake/path control handoff. Fast eligibility requires established
Application Data, current keys/path, an accepted in-sequence PN, exactly one
retained ACK range, and an available publication slot. A slot always describes
only packets fully accepted by Rx.

Rx writes slot `nextSeq % AckPubSlots` only when
`nextSeq - acquire(ackReadSeq) <= AckPubSlots`; sequences start at one and never
wrap within a running link. It writes the complete slot, release-stores
`ackPubSeq = nextSeq`, and independently publishes `rxAckFrontier`. No scheduler
callback follows merely because this state changed.

Before building an ACK, Tx acquire-loads `ackPubSeq` once. If newer than its cached
sequence, it copies that slot into Tx-owned ACK state and release-stores
`ackReadSeq = sequence` after the copy. Older slots can then be reclaimed; Tx
never keeps references into the array. Skipping intermediate cumulative snapshots
is allowed. The producer cannot wrap onto the slot being copied until that
release is observed. Tx uses the copied slot's PN, timestamp and ECN counters
together; the independently read frontier is a progress hint, never permission
to acknowledge packets beyond the coherent slot. No read retry loop is needed.

Keep `AckTracker` and its sparse ranges Rx-owned. A gap, key/path transition,
packet-space discard or full publication array enters the existing bounded
exceptional snapshot handoff; it must not overwrite an occupied slot. That
transition release-stores zero to `ackFastEpoch` before publishing the full snapshot. Include
epoch and sequence in both paths; Tx ignores an older snapshot after consuming
a newer one. An already copied old ACK remains valid for its accepted range and
old valid path until that path's owner transition retires it. Resume fast mode
only through a drained Rx/Tx epoch handoff after single-range eligibility returns;
never reset slot indices while a reader can access them. Tx acquire-loads the
active epoch before selecting a slot and accepts only a matching slot/context;
an epoch mismatch uses its existing Tx-owned fallback state without retrying.
The epoch handoff waits for in-progress slot reads and published fallback work
to drain before reclaiming/resetting any slot sequence. Record every fallback
reason separately. Normal serial/in-sequence benchmark rows must demonstrate the
publication path rather than silently spending their time in fallback.

Keep callback ordering during frame parsing for this first change. Publish only
after the whole packet is accepted. A response that runs earlier may carry an
older ACK, which is safe; an ACK-due send handles the remainder. This removes
routine state-copy callbacks without claiming that every response piggybacks its
own request's ACK. Packet-level callback deferral remains a separate design.

### Tx-to-Rx completion and ACK-of-ACK

On successful endpoint submission of an ACK, Tx stores the exact copied snapshot
generation into `ackSentGen`, taking the maximum with its Tx-local last value.
It clears only the Tx-owned obligation represented by that snapshot. Direct
refusal does not advance the publication. Posted output retains the existing
admission-versus-later-drop semantics. There is no `rxRun(ackSentRx_)` on this path.

At Rx entry and ACK timer service, Rx acquire-loads `ackSentGen`; it clears its
pending obligation only when that generation covers the current obligation.
For a partially covered obligation, derive the remaining ack-eliciting count
from current generation minus covered generation, saturating only the threshold
test at two; do not count already-covered packets toward every later ACK.
An older completion cannot clear newer receive work. Generations do not reset
until both owners and timers drain. For ACK-of-ACK, `applyAckOfAckTx()` updates
the per-space maximum retirement frontier instead of posting `ackAckdRx_()`;
Rx applies `AckTracker::ackdByPeer()` on its next entry/timer service. The tracker
is already bounded, so delayed local trimming neither leaks unbounded state nor
requires a reverse callback. Teardown clears it on its owner.

### ACK deadlines and necessary sends

Move established Application Data ACK-deadline ownership to Rx. Add an Rx-owned
timer and Rx callback; do not call Tx-only `scheduleCxnTimer()` from Rx. Arm the
absolute first-obligation deadline using the scheduler's Rx SID. Ordinary Tx
does not cancel/rearm that timer across owners: the timer reconciles `ackSentGen`
and expires harmlessly if already covered. A newer obligation has its own first
deadline; never substitute an old expiry for its later deadline.

Preserve the existing two-ack-eliciting-packet/immediate rules. When those rules
or the deadline require an actual ACK and no eligible outgoing packet has covered
it, request Tx output with a metadata-free owner notification. Tx reads the
publication on execution; the notification does not carry a copied ACK struct.
Do not delay an otherwise ready application packet to wait for an ACK. A final
isolated receive must trigger its deadline send without subsequent traffic.
Duplicate output notifications may find no work, but must not clear a newer
obligation. Measure these wire-send notifications separately from eliminated
state-copy posts. Initial/Handshake timing and exceptional multi-range handoffs
retain their immediate behavior; AppData fallback delegates its deadline to the
same Rx timer rather than also arming the old Tx ACK timer.

Cancel/drain the Rx ACK timer in the Rx phase of close before the Tx drain. Keep
the existing Tx timer lifecycle for PTO/loss and non-AppData mechanisms. Test old
expiry versus new obligation, send refusal, reset, key/path epoch transition,
slot exhaustion and a peer that never sends another packet.

### Receive-credit publication and liveness

`maybeExtendMaxData()` and `maybeExtendMaxStreamData()` keep Rx-owned credit
accounting and publish their absolute limits instead of posting `FlowUpdate`
copies. Tx refreshes connection and selected-stream limits during packetization;
it queues the existing retained MAX_* control representation only for a value
above its last transmitted limit. These updates are independent of the ACK
frontier and do not require a multi-field lock or retry.

For unidirectional/idle output, a threshold-crossing credit extension requests
an actual control-send turn, without copying the frontier in the callback.
That turn visits Tx-registered streams in bounded batches of 64 using an
owner-local continuation cursor, refreshes published limits, and emits needed
controls. It scans only for control service, never on every data packet and never
as garbage collection. Multiple extensions may share a turn; no extension is
lost merely because its stream is not currently producing data. Retain MAX_STREAMS,
FIN/RESET and stream creation/retirement handoffs as exceptional lifecycle work.
Incoming DATA_BLOCKED/STREAM_DATA_BLOCKED processing also refreshes the matching
published frontier before deciding whether a response is needed.

Keep the duplicate PTO/loss-selection reduction from §4. Do not broadly change
deferred `txDequeued_()`, recovery continuations or application handoffs into
inline calls. Verify with counters and assembly that ordinary publication does
not allocate, acquire `AckPost::lock`, post state-copy callbacks, or execute
locked RMW instructions. Differential/race tests must cover coherent PN/time/ECN
snapshots, stale credit, slot wrap/reclamation, generation transitions, failed
send, ACK-of-ACK retirement, retained application input and exact final progress.

### Reuse timer reservations without delaying protocol deadlines

Select a separate timer change for Tx-owned PTO, loss and idle timers in
`scheduleCxnTimer()`, their scheduling/cancellation wrappers and `cxnTimer()`.
Current equality checks avoid identical re-arms but still update the scheduler
when deadlines move later. Preserve the existing computation of the logical
deadline, selected PTO space, backoff and loss eligibility. Initial/Handshake
PTO selection remains unchanged; a space transition invalidates the old
reservation. ACK-delay ownership follows the Rx design above. Close, key discard,
PMTUD, path validation and heartbeat are outside this reservation experiment.

For each selected timer, keep owner-local logical deadline, reserved wake time
and registration serial, separate from the shared scheduler node. Capture the
serial and runtime generation in the callback. A reservation means either an
armed node or a callback already handed to the owner, not just `bool(timer)`.

- On an equal/later deadline, update only logical state if an existing valid
  reservation is no later than that deadline. Never postpone its wake in the
  scheduler merely to mirror the new deadline.
- On an earlier deadline or absent reservation, increment the serial and arm
  using the existing scheduler API. An old callback cannot clear that new
  reservation or act on its behalf.
- On callback entry, reject stale generation/serial, consume that reservation,
  and read current logical state. If inactive, return. If the deadline is still
  in the future, reserve that deadline and return without running recovery or
  closing the link. Otherwise dispatch the existing expiry action exactly once.
- Ordinary suppression, such as all data becoming acknowledged, clears the
  logical deadline but may leave one harmless reserved wake. A new send may
  reuse it. Reset, packet-space retirement, close and teardown hard-cancel,
  invalidate callback identity and clear both times before owner drain/free.
  They must not rely on a future harmless wake to release object lifetime.

Use the framework's set/null test for `ZuTime` (`*time` in existing code).
Explicit zero and `ZuTime{}` are different; a generic nonzero conversion must
not suppress the first registration. No new clock read or shared atomic is
needed just to decide that an earlier reservation can be reused.

Tests take callbacks from actual scheduler timer nodes and hold their handoff;
calling `cxnTimer()` directly is insufficient. Cover later/earlier rearm, callback
already dequeued, full ACK followed by new send, stale callback after rearm/reset,
idle activity extending a deadline, expired PTO/loss work, space discard, unset
versus zero time, and final teardown. Assert logical deadline behavior and
registration counts, not that every soft cancellation physically removed a node.
Measure registration/update/cancel counts, timer callback allocations and early
harmless wakes separately; fewer registrations must produce a useful result.

### Incoming peer ACKs: coalescing candidate and design gate

The implementation uses 64 immutable ordinary publication slots and one active
Tx ACK retirement work item. Complete that item's bounded 256-packet turns
before processing another peer ACK. Exceptional posted snapshots wait in a
Tx-owned intrusive FIFO, registered as `peer-ack:deferred`; this transfers their
existing scheduler backlog into explicit protocol ownership, with no extra
ordinary-path allocation. The FIFO has no fixed admission capacity (telemetry
size zero), matching the existing exceptional posted-snapshot backlog. Each
snapshot retains its bounded ranges, receive time, delay, ECN and runtime epoch.
Service at most 64 snapshots per turn. Reset and disconnect discard deferred
metadata on Tx. An active retirement must complete before its sequence is
released, so later ordinary or exceptional ACKs cannot run loss detection ahead
of earlier acknowledged ranges.

The TCP result justifies investigating `processAckFrame()`'s per-frame Tx posts.
It does not change the requirement that peer ACK processing runs on Tx. Distinguish
that work from the post-free publications of our own receive/credit state above.
Until the following gate closes, retain the current complete `AckSnapshot` handoff
and bounded `TxAckWork` retirement; no peer-ACK reduction is credited to Stage D.

First measure snapshots, capture bytes, fallback entries, range counts and Tx
retirement turns by space. Prefer coalescing notifications while preserving
the ordered ACK evidence over discarding intermediate snapshots. A latest-value
optimization needs a concrete eligibility/subsumption proof: even a later QUIC
ACK with a higher largest PN can omit earlier ranges. Preserve delay/receive-time
pairing, ECN progression, newly acknowledged bytes, RTT sampling, packet/time
threshold loss detection, retransmission ordering and enabled CC behavior.
CC-off still requires RTT and loss recovery. Do not union ranges and attach an
unrelated delay, or treat a stale summarized update as a fresh duplicate ACK.

Before implementation, add the exact bounded storage, admission/fallback order,
generation rules, owner service budget and notification state machine to this
plan and its manifest. A metadata mailbox/ring is distinct from the removed TCP
ACK-validation packet queue: it must never retain/replay datagrams to wait for
sent-state validation. Any such queue derives from `Ztc::Queue`, registers with
HubMgr and counts full encounters. Do not silently drop range evidence on full.

The notification design must clear pending work before its coherent read/drain
and guarantee that a concurrent publisher supplies a subsequent wake; no busy
retry or self-post loop when the writer is paused. Prove publication before/after
clear, overlapping read, publication during bounded Tx retirement, exceptional
ACK overtaking, pressure and final solitary ACK. Generation-tagged notification
arbitration may require an atomic RMW; isolate it from single-writer publications
and measure it. The no-RMW ordinary frontier requirement above still applies.
Include gap/range loss, ECN, CC on/off, space/key retirement, stream FIN/reset,
stale callbacks and constructor-only startup. Benchmark a completed candidate
separately from timer reuse, then together; the TCP combined result provides no
per-mechanism attribution.

## 6. ZiMultiplex service-loop evaluation

The native epoll path queues an `rx()` continuation before signaling; the common
`ZiEventLoop` similarly queues `run_()`. Plugin wake routing and IOCP differ.
The XDP pulse/parking algorithm cannot be transplanted as a boolean write gate
without specifying who consumes each pending continuation.

For this implementation, retain these wake protocols and per-datagram `sendmsg`.
Add no private QUIC sender, completion pump, permanent service callback or batching
delay. Existing `ZiTx` completion already advances queued output in the common
turn. Benchmark all active mx/QUIC threads so moving work cannot appear as savings.

Wake suppression remains an explicitly deferred backend experiment. Its entry
evidence is a diagnostic census of wake syscalls, queued/consumed continuations,
empty turns and p99 cost, with backend identity. Its required design artifact is
a publication/parking/recheck/consume state machine with atomic orderings,
late-write and last-work proof, descriptor failure, EOF/stop/restart, and explicit
plugin/Windows scope. Deterministic barriers must cover every transition before
any `zi` wake code changes. This plan does not authorize that redesign or count
its prospective savings in the candidate.

Keep the existing shared scheduler fixes in the baseline and record dependency
hashes. Do not register `ZmScheduler::serviceFn()` for ordinary UDP. A backend
that actually needs polling service requires a separate lifecycle design.

Freeze scheduler ring sizes across comparisons (use the TCP campaign's 64 KiB
as the initial fixture setting, explicitly recorded). Diagnose excess posting
before resizing. A successful normal ring post places its capture in the ring
and executes there; neither a lambda nor a sampled heap function proves that
posting allocated. Collect call stacks and named heap counts for overflow and
timer callback ownership separately. Count callbacks/bytes per verified exchange
by owner and purpose; OS context switches and wake syscalls are different metrics.

Once scheduler overflow backlog exists, later posts may join it to preserve
ordering without another ring-space attempt. Therefore `QueueTelemetry::full`,
fallback enqueue/dequeue totals and `Scheduler.Fn` allocations are not equal and
must all be reported. Use existing scheduler telemetry/diagnostics for fallback
counts; do not overload normalized `full` with fallback entries or packet drops.
The goal for normal acceptance traffic is zero scheduler full encounters and
zero overflow fallback. Nonzero observations require a diagnosed unresolved
pressure finding; a completed delivery run cannot silently pass that work gate.
Keep overload fixtures separate and verify bounded, ordered recovery/drain there.

## 7. Bound pressure and resume on capacity return

Retained decrypted STREAM slices avoid copying received STREAM payloads;
source-to-destination protection avoids intermediate ciphertext staging. Preserve
provider headroom/tailroom and distinct STREAM/CRYPTO/ciphertext storage.

Use the existing asynchronous `Zi::IOBufWait` protocol for packet-provider
exhaustion. Add one waiter and at most one granted packet buffer per live link,
owned by QUIC Tx. Expose the endpoint's selected Tx allocator and request geometry
through narrow internal methods in `Zquic_.hh`; do not assume a builtin allocator.
The client adapter uses its endpoint; the server adapter selects the same physical
endpoint as ordinary output. The callback carries the link runtime generation
and endpoint identity/generation. Owner drain protects its raw link pointer.

On null allocation, the existing caller retains/requeues its plaintext work and
the link registers exactly one `waitBuf()` request. Do not loop or self-repost.
On `Ready`, store the granted buffer and schedule one bounded recovery-before-new
data turn. The next packet allocation consumes that buffer first, once, with its
original geometry. On stale generation or no remaining work, release it. On
`Cancelled`, do not resume. On `Failed`, report a terminal local resource failure
and close the affected link through the existing failure path: the default
allocator retries once and does not promise a future finite-provider grant.
Do not manufacture an infinite retry for an unsupported provider.

Endpoint queue capacity needs a separate internal subscription. Define
`EndpointTxWait` in `Zquic_.hh`, one embedded request per link, with an intrusive
mx-Tx FIFO node and separately aligned QUIC-Tx callback/cancellation state. No
per-failure allocation and no per-packet owner reference. Give it
`waitTx(wait, sid, generation, callback)` and `cancelTx(wait, done)` methods,
modeled on the buffer wait's posted grant/cancellation-drain contract.

The endpoint owns FIFO membership, a reservation count and physical-generation
tokens. Register and recheck available capacity on mx Tx in the same operation.
Available slots are `4096 - queue_count - reservations`, including the active
head. Grant at most one slot per waiter in FIFO order and increment reservations
before posting the immutable token to the caller SID. All ordinary admission
checks include reservations, so new senders cannot steal a granted slot.
The request count is bounded by live links, with one active wait per link.

Add an internal optional reservation token to endpoint send. On mx Tx, validate
physical identity/generation and request generation, consume the reservation
once, then admit that datagram. A stale token cannot affect a replacement endpoint.
Releasing an unused token and queue retirement both service the FIFO. Limit each
grant-service turn to 64 requests and post a continuation only while more slots
and waiters exist. This budget bounds mixed-workload starvation; it is not a batch
delay for ordinary output.

On direct queue refusal the existing caller requeues plaintext and registers
this wait; it does not keep another protected-packet queue. The grant triggers
one bounded retry and passes its token to the first eligible datagram. If there
is no eligible output, release the token. If packet allocation fails during that
retry, release the slot and use the buffer wait first. Recovery of an accepted
cross-owner post later dropped remains the existing packet-loss/PTO path, not
a second completion/ACK protocol. A retry receiving a later direct refusal
registers again at the FIFO tail; it does not spin.

Before close/reset/rebind retirement, increment the generation, suppress resume,
cancel active buffer and endpoint waits, release granted buffers/tokens, then
wait asynchronously for both cancellation acknowledgments on QUIC Tx. Those
acknowledgments drain older grants. Only then may owner teardown release the link
or physical endpoint state. A physical endpoint close cancels its entire FIFO
and outstanding reservations through the same acknowledgment protocol. Stream
reset removes its pending work but leaves another stream on the link eligible.

`ZquicPressureTest` uses a finite TxUDP test provider implementing real wait/grant/
cancel, not a timer-based fake. Test one final stalled STREAM with no future
application or peer traffic, return one buffer/slot, and assert exact-once resume.
Also test register-versus-return, grant-versus-cancel, stale rebind, slow consumer,
two producers competing for one slot, queue saturation including the active head,
and unsupported-provider `Failed`. Use explicit barriers and owner drains.

Never stop shared server ingress because one stream is slow. Bound retained
bytes through stream/connection credit and finite providers. Retire memory on
ACK, reset, key-space discard and close. Metadata pooling changes beyond the
existing tunable heaps are deferred until allocation frequency is measured.

## 8. Register every queue and ring with Ztc::HubMgr

All concrete queues/rings used by `zquic` must derive from `Ztc::Queue`, implement
`telKey()`/`telemetry()`, and register with `Ztc::HubMgr` for their active lifetime.
This includes queues implemented as lists, arrays or circular scheduling links,
not just types named Queue. A hash/tree used solely as an index is not another
queue; document its relationship to the queue it indexes. Do not count the same
retained payload twice by presenting its secondary index as separate queued work.
Unused queue aliases must also name telemetry-capable types before new instances
are introduced. No separate per-packet telemetry object or allocation is allowed.

This uses HubMgr registration, not an invented `QueueMgr::add()` or mx registry.
Currently `QueueMgr` only declares `allQueues()`. HubMgr registers hubs and sends
queue notifications through link/pool lifecycle enumeration; it does not yet
expose direct dynamic-queue registration. `Zquic::Link::allQueues()` currently
returns two temporary aggregate views. Those are insufficient for actual queue
occupancy, dynamic stream lifetime or complete queue CSVs.

### Queue coverage

Create `zquic/bench/queues.md` as the exhaustive instance/type inventory and naming
table. The minimum coverage is:

| Owner | Actual queues/rings to expose |
| --- | --- |
| Physical endpoint | Intrinsic UDP `ZiTx` queue, including its active head; disconnect callback queue; new endpoint-capacity wait FIFO |
| Server routing | `CxnRouter::m_tombstones`; routing hashes themselves remain hash telemetry |
| Link | Writable stream queue, path responses, NEW_CONNECTION_ID controls; any instantiated round-robin `StreamScheduler` control/data queues |
| Packet-number space | Sent-packet queue, retained-lost-PN queue, retransmit-frame queue and recovery-service list; identify shared packet references without summing them as additional payload |
| Stream | Application input queue (`RxStream` backing), receive reassembly queue, unsent Tx ranges and retained unacknowledged ranges; expose alternate inline/indexed representations as one logical retained-range queue |
| Crypto epoch | CRYPTO receive reassembly and pending transmit ranges, plus any separately instantiated retained-plaintext queue |
| ACK state | Bounded outgoing and incoming ACK publication rings, per-space one-entry exceptional outgoing ACK mailboxes, and the Tx deferred peer-ACK FIFO; ACK range sets are protocol indexes, not FIFO backlogs |
| Qlog | Process-wide producer ring and fallback queue when compiled/enabled; report them once under their explicit owning logging hub |
| New work | Every new deferred-work queue introduced by this plan; per-link buffer waiters are entries in the provider's existing wait queue, not fictitious per-link queues |

Derive the owning concrete container from its framework container and `Ztc::Queue`
while preserving existing intrusion/node types. For the inherited endpoint queue,
add a defaulted queue-type parameter to `ZiTx`, then instantiate the QUIC endpoint
with a telemetry-capable derived `ZiTxQueue`; other `ZiTx` users retain the default.
`ZiRxStream` already accepts its queue type. Replace QUIC queue aliases with
concrete derived types where needed; do not replace their algorithms or introduce
new extrinsic node wrappers merely to obtain telemetry.

### HubMgr registration and lifetime

Add explicit `HubMgr::add(Hub *, Queue *)` and `HubMgr::del(Queue *)` overloads,
plus `captureQueues(Hub *, CaptureQueuesFn)` returning copied `QueueTelemetry`
rows for that hub (null selects all). Preserve existing hub add/del APIs and
`QueueMgr::allQueues()` enumeration. Implement the queue registry in the existing
HubMgr implementation with intrinsic lifetime membership and its existing watch
lock. An optional cold registration record on `Ztc::Queue` distinguishes directly
registered persistent objects from legacy temporary enumeration views; it is
untouched by enqueue/dequeue operations and isolated from hot writer counters.

Register only after the concrete queue, immutable key and owner are initialized,
before it becomes externally visible. Unregister after its owner work drains and
before its storage or key is destroyed. Hub destruction asserts that its queue
registry is empty; it does not own/delete the queue objects. Rebind removes the
old physical endpoint's queues and registers new generation identities. Dynamic
stream creation/retirement generates its own queue add/delete notifications,
without pretending that the link itself was deleted/re-added.

Deliver add/delete events through the existing HubMgr queue watcher path exactly
once. Link/pool lifecycle enumeration must skip duplicate notification for queues
already directly registered. `Link::allQueues()` enumerates its actual registered
queues, not two temporary packet-total proxies. All registration, deregistration
and snapshots are cold/lifecycle operations; no registry locking on packet paths.

For capture, hold the HubMgr read lock while copying queue keys and scalar
telemetry into bounded-by-live-queue storage, then unlock before invoking the CSV
consumer. `del()` excludes concurrent capture and completes while the object is
still valid. Do not traverse mutable protocol nodes from the telemetry thread;
read existing scalar counts or owner-updated gauges. Approximate live samples
are acceptable under repository policy; owner-drained samples supply exact checks.
Capture visitors must not synchronously shut down the objects they are visiting:
registration locks or retained enumeration owners can make shutdown wait on the
visitor itself. Copy scalar rows, release capture/observer ownership, then request
asynchronous close. Test disconnect during observation and completion of teardown
after the observer returns; do not weaken lifetime protection to pass that test.

Update `Ztc::App` discovery and capture for directly registered queues. Its current
`hubQueueAdded()` assumes the first two queue key fields equal a link/pool key;
that cannot identify multiple subqueues of one type. Keep legacy link/pool lookup
for legacy views, and index directly registered queues by their full key using
the HubMgr registry's guarded capture path. Do not infer an owner by parsing a
suffix, retain a pointer after deregistration, or silently ignore subqueues.
Cold initial discovery and live add/delete watching must find the same set.

### IDs and telemetry semantics

Preserve the existing key schema `(ownerID, id, QueueType)`, with `ownerID` equal
to the owning hub's telemetry ID. Use `ZuID` and existing human-readable `quic:`
link identity conventions, adding a stable queue-role suffix and stream/packet-
space discriminator. Examples: `<link-id>:stream:<sid>:reasm` with type Rx,
`<link-id>:pkt:<space>:sent` with type Tx, and
`quic:endpoint:<ordinal>:<generation>:udp` with type Tx. Use existing packet-space
names and `QueueType::Rx`/`Tx`; a local cross-owner ring is not IPC merely because
two threads use it. Scheduler thread queues retain type Thread and their existing
mx owner/thread names.

IDs are formed once at registration, never formatted per operation. `ZuID` holds
60 bytes: detect overflow rather than silently truncating keys. For a long
application link ID, use a stable per-hub link ordinal in the queue ID and record
the full link-ID mapping in `queues.md`/benchmark metadata. Ordinals are allocated
on the hub's lifecycle owner, not by a contended per-packet counter. Same-type
queues need distinct IDs; Rx/Tx may share an ID because type is part of the key.
The singleton logger's owning hub is chosen during its existing once-only init
and must outlive logger drain/unregistration; other hubs do not register duplicates.

`QueueTelemetry` is intentionally normalized. Map available cumulative
`inCount/outCount`, byte totals and current `count` naturally; fixed capacity goes
in `size`, zero for an unbounded queue. Unsupported fields may remain at their
default values: record field availability/units in `queues.md` so the verifier
does not interpret an unavailable zero as measured zero. Counts need not equal
`inCount - outCount` for every representation. Do not invent hot-path accounting
just to make every field exact.

Every bounded queue/ring must maintain capacity-exhaustion encounters in `full`,
including a failed ring admission that succeeds via fallback. Reuse existing
counters, add owner-local counters where needed, and cover each bounded admission
branch, including ACK publication slots and capacity-wait queues. A ring taking
the fallback path because backlog already exists need not increment `full` again;
record fallback separately. Count capacity refusal, not high occupancy or an
unrelated protocol rejection. State whether native counter wrap is possible and
keep finite verification intervals within its range. Define each role's unit in
`queues.md`.
Cancellation/retirement counts as queue removal, not successful wire delivery.
An index deduplication is not queue-full. For byte-oriented rings, keep count/size
units consistent with existing ring telemetry; do not compare byte capacity to
entry occupancy. ACK publication slots consumed by coalescing are retired entries,
not transmitted ACK packets. Report endpoint reservations separately from queued
datagrams, so the active-head-inclusive queue count remains meaningful.

Reuse available queue/ring counters. Add only necessary owner-written primitive
gauges where absent, with producer/consumer counters on separate cache lines.
Retain justified existing multi-producer atomic accounting; do not add a new
contended global telemetry counter or lock merely for CSV accuracy. Verify that
release builds retain queue telemetry independently of qlog compile-out.

### CSVs and verification

In `zi/src/ZtcHub.hh`/`.cc`, add `Ztc::queueCSV(const QueueMgr &)` following
the `hashCSV()`/`heapCSV()` printable helper pattern, plus
`Ztc::hubQueueCSV(Hub * = nullptr)` over HubMgr capture.
Use columns `ownerID,id,type,inBytes,outBytes,inCount,outCount,count,size,full`.
Quote/escape IDs as the existing hash CSV writer does; use `QueueType::name()`
for type. Serialize after capturing rows, outside registry locks.

The benchmark writes `queues-hub-live.csv`, `queues-hub-drained.csv`, and
`queues-mx-drained.csv`. Hub captures include every registered QUIC queue;
mx capture includes scheduler/plugin queues through its existing `allQueues()`.
Do not expect mx enumeration to rediscover HubMgr queues. Live capture is a
separate diagnostic interval, not inside timed acceptance traffic. Drained capture
occurs after work completion but before link/stream/endpoint queue deregistration;
retain final snapshots for any shorter-lived object before its teardown within
the finite benchmark run. Production HubMgr unregisters and releases membership
immediately; it must not accumulate a history of retired queues. Record
capture phase and owner generation so lifetime rows are not mistaken for duplicates.
Write the CSVs with the benchmark's normal output artifacts and fail the report
step on write/close errors or missing required queue coverage.

Tests check direct `Ztc::Queue` inheritance for concrete types, exact registration
coverage, unique keys/overflow, cold versus live discovery, qlog enabled/erased,
two hubs, endpoint rebind, stream churn, concurrent capture versus destruction,
and empty registry after teardown. Drive enqueue, dequeue, refusal, coalescing and
cancellation and compare supported drained counters with known operations;
check `full` for every bounded queue. `verify.py`
joins CSV keys to the inventory, rejects missing/unexpected duplicate queues, and
checks each queue's own accounting contract rather than summing overlapping
recovery indexes as independent payload. Telemetry changes enter the common
baseline before optimization comparisons.

### Heap/hash artifacts and measurement boundaries

Every benchmark endpoint also writes `hash-live.csv` via `Ztc::hashCSV()` and
`heap-live.csv`/`heap-drained.csv` via `Ztc::heapCSV()`. Reuse
`zm/src/ZtcHash.hh` and `zm/src/ZtcHeap.hh`; no second telemetry registry is needed.
Capture live hashes/queues while connections still exist, after both peers finish
their measured traffic and before stream/link retirement. Use a finite control
rendezvous outside the timed interval. Diagnostic in-traffic queue samples remain
separate. Retain final rows for shorter-lived objects within this finite run.
Capture drained heaps after owner/backend work drains; report cached storage
separately from live-object leaks. Missing files or write/close failures fail
artifact verification even when all application records were delivered.

Bracket measurement with resource-usage snapshots before CSV, rendezvous, logout
and drain work. Record exact intervals: measured traffic, setup/warmup, and full
lifecycle totals must not share a denominator without qualification. Heap totals
may include reporting allocations. A diagnostic pre/post snapshot or scoped
counter identifies traffic deltas; do not call lifetime totals per-message traffic
allocations. Context switches are resource counters, not inferred syscall counts.

The verifier flags every hash row with `resized > 0`, and records initial/final
bits, peak occupancy and effective load. Distinguish cache-served allocations,
backing-heap allocations, frees, cross-thread returns and outstanding objects by
heap ID, size, alignment and arena. Per-ID global heap values repeat in arena
rows: count them once, not once per row. Report actual cache bytes by size class,
including alignment and multiplicity. Identify `Scheduler.Fn` separately and join
its counts with scheduler full/fallback evidence without assuming equality.
Do not sum live and drained snapshots as independent queue events. Treat queue
telemetry's field availability as part of the verifier contract.

## 9. Tune named heaps and hashes from measured demand

Add a cold tuning checkpoint after baseline discovery. Inventory existing QUIC
packet/stream buffers, sent-packet/range metadata, recovery indexes, connection
routes, stream hashes and mx request hashes in `zquic/bench/tuning.md`. Record
configuration key, telemetry ID, owner/partition, size/alignment, measured peak,
cache capacity/hash bits, headroom and total retained bytes. No TCP cache count
or object size is a QUIC default. Calibration covers the matrix's maximum live
connections, streams, in-flight ranges and loss/reorder pressure; use one frozen
bounded policy across comparable arms. Preserve fallback and low-capacity tests.

Load explicit `--heap-tune`/`--hash-tune` CSVs once through `ZiHeapTune::init()`
and `ZiHashTune::init()` before constructing the mx/hubs/links and their tables.
Archive those inputs and hashes in benchmark metadata. Use existing named heap
configuration and `ZmHashMgr`; no private cache, per-packet configuration read,
or unlimited retention. Existing tune-CSV helpers may seed the policy, but verify
their values against actual QUIC occupancy, aligned sizes and memory budget.
Prewarm the declared caches during warmup; do not claim elimination of necessary
packet allocation because backing allocation is served by a recycling cache.

Current hard-coded `ZmHashParams` sites include `CxnRouter::init()` in
`Zquic_.hh`, hub/server tables in `Zquic.hh`, and the lazy outstanding-flow,
exact-range and retransmit-deduplication tables in `ZquicRecovery.hh`. Preserve
their local defaults, then apply the matching named configuration with
`ZmHashParams::init(id)` before construction; include stream/scheduler hash
construction in the inventory. Preserve concurrency/load-factor semantics while
sizing; do not make all hashes huge or tune only total connection count.
Resolve the mx request table's key through `ZiMxParams::requestHash()`:
the displayed `ZiMultiplex.Connect` ID is not the `ZiMultiplex.RequestHash`
configuration key. Readback must prove the requested setting reached each table.

Tests cover absent/explicit settings, lazy creation after startup, independent
named tables, both client/server construction paths and zero resizes at declared
fixture occupancy. Validate complete heap/hash/queue readback on both endpoints
before the long timing campaign. Flag nonzero resize or targeted unexpected
backing allocations as tuning findings; retain memory cost and tails when judging
the change. Reducing backing calls alone is not performance acceptance.

Retain A+B0 without tuning and a B2 tuning-only comparison. For later protocol
experiments use the same selected tuning and ring sizes in both arms. Report
configuration savings separately from source changes and common-dependency fixes.
Normal-load scheduler overflow remains a work-reduction problem even if a larger
heap cache makes its allocations cheaper; do not conceal it with cache/ring growth.

## Implementation and validation sequence

Stage A establishes common queue/heap/hash telemetry and executable fixture work.
Its inherited-layout design checkpoint must close before Stage B modifies
affected bases; the whole roadmap
is not yet a zero-decision plan for those undiscovered layouts. The remaining
selected changes below have fixed scope. Deferred callback-order, validation-token,
peer-ACK coalescing and backend-wake experiments require their own reviewed design.
The Rx-owned ACK timer, atomic protocol publications and selected Tx timer
reservations in §5 are selected work, including their owner/drain changes.

| Stage | Deliverable | Gate |
| --- | --- | --- |
| A | Snapshot the current milestone dependency baseline; implement complete HubMgr queue and heap/hash CSVs; add benchmark/verifier and owner/base inventory | Coverage/lifetime tests, fresh-link smoke, exact data and finite drain; exact local base repair declarations reviewed before B |
| B0 | Add only the hub CC flag and its behavior mapping | Both modes pass correctness; CC-off assembly checked; this becomes the CC-disabled performance baseline |
| B1 | Selected layout changes, aligned heap fallback and same-owner server ingress | Concrete allocation/layout assertions pass; no unresolved false-sharing case labeled complete |
| B2 | Evidence-based cold heap/hash policy and named parameter plumbing | Configuration readback, bounded memory, resize/backing-allocation analysis and untuned/tuned paired control |
| C | Contiguous STREAM branch and the selected short-send timer/diagnostic split | Fast/general differential cases, reentry/reset/refusal cases and real UDP smoke pass |
| D | Atomic ACK/credit publications, Rx ACK timer, provider and endpoint capacity resumption | No ordinary state-copy posts; coherent metadata, deadlines, final-work, reservation, cancellation/drain and rebind tests pass |
| D1 | PTO/loss/idle reservation reuse as an isolated checkpoint | Actual scheduler callback-handoff tests, logical deadlines, hard cancellation, layout and timer allocation/registration counts |
| E | Combined CC-disabled paired comparison, with D versus D+D1 attribution | Predeclared per-row latency/CPU/throughput and queue-pressure gates pass; retain all failed rows |

Peer-ACK coalescing is a separately gated experiment after its §5 design is
recorded. If selected later, add its paths/tests to this manifest and compare
without/with coalescing under identical timer/tuning settings, then the combination.
Do not silently include it in the D1 timing result.

### Exact implementation write manifest

Paths below are repository-relative. Modify existing files; Create new files as
marked. No deletion is selected. Generated build outputs follow the build system,
but generated files are not hand-edited. Unexpected dependent source changes
must be added to the manifest with their invariant before editing.

| Stage | Action | Exact paths |
| --- | --- | --- |
| A | Create | `zquic/bench/Makefile.am`, `zquic/bench/README.md`, `zquic/bench/zquicbench.cc`, `zquic/bench/run.py`, `zquic/bench/verify.py`, `zquic/bench/acceptance.json`, `zquic/bench/layout.md`, `zquic/bench/queues.md` |
| B2 | Create | `zquic/bench/tuning.md`, `zquic/bench/heap-tune.csv`, `zquic/bench/hash-tune.csv` |
| B2 | Modify | `zquic/src/Zquic.hh`, `zquic/src/Zquic_.hh`, `zquic/src/ZquicRecovery.hh`, `zquic/src/ZquicStream.hh`, `zquic/src/ZquicSched.hh`, `zquic/test/ZquicAPITest.cc`, `zquic/test/ZquicRecoveryTest.cc`, `zquic/test/ZquicStreamTest.cc`, `zquic/bench/zquicbench.cc`, `zquic/bench/run.py`, `zquic/bench/verify.py` |
| A | Modify | `configure.ac`, `zquic/Makefile.am`, `zquic/README.md`, `zquic/test/Makefile.am` |
| A | Create | `zquic/src/ZquicQueue.hh`, `zquic/test/ZquicQueueTest.cc` |
| A | Modify | `zm/src/ZtcQueue.hh`, `zi/src/ZtcHub.hh`, `zi/src/ZtcHub.cc`, `zi/src/ZiTx.hh`, `ztc/src/ZtcApp.hh`, `ztc/src/ZtcApp.cc`, `ztc/test/ZtcMgrTest.cc`, `ztc/test/ZtcAppTest.cc` |
| A | Modify | `zquic/src/Makefile.am`, `zquic/src/Zquic.hh`, `zquic/src/Zquic_.hh`, `zquic/src/ZquicLink.hh`, `zquic/src/ZquicStream.hh`, `zquic/src/ZquicPQueue.hh`, `zquic/src/ZquicRecovery.hh`, `zquic/src/ZquicSched.hh`, `zquic/src/ZquicCrypto.hh`, `zquic/src/ZquicCrypto.cc`, `zquic/src/ZquicLog.hh`, `zquic/src/ZquicLog.cc`, `zquic/src/ZquicBuf.hh` |
| A/B1 | Create | `zquic/test/ZquicLayoutTest.cc` |
| A/B1 | Modify | `zquic/test/ZquicLogTest.cc`: verify singleton logging-hub queue registration, bounded ring pressure, drain, restart and deregistration |
| A | Modify | `zquic/test/ZquicSockTest.cc`: adapt the standalone physical-endpoint fixture to the queue-owner interface; preserve admission, completion, and close behavior |
| A | Modify | `zi/test/ZiTxTest.cc`: verify bounded admission reports one capacity refusal while retaining the active head and queued successor |
| B0 | Modify | `zquic/src/Zquic.hh`, `zquic/src/ZquicLink.hh`, `zquic/test/ZquicAPITest.cc`, `zquic/test/ZquicCongestionTest.cc`, `zquic/test/ZquicPMTUDTest.cc`, `zquic/test/ZquicRttLossTest.cc`, `zquic/test/ZquicTimerTest.cc` |
| B1 | Modify | `zquic/src/Zquic.hh`, `zquic/src/Zquic_.hh`, `zquic/src/ZquicLink.hh`, `zquic/src/ZquicStream.hh`, `zquic/src/ZquicCliLink.hh`, `zquic/src/ZquicSrvLink.hh`, `zquic/src/ZquicDiag.hh`, `zquic/src/ZquicLog.hh`, `zquic/src/ZquicLog.cc`, `zm/src/ZmHeap.hh`, `zm/test/ZmNHeapTest.cc` |
| B1 | Modify | `configure.ac`: enable standard aligned allocation on Clang so over-aligned `ZmNHeap<T, false>` objects use matching global aligned new/delete; remove `-fno-aligned-allocation` |
| C | Modify | `zquic/src/ZquicLink.hh`, `zquic/src/ZquicStream.hh`, `zquic/test/ZquicStreamTest.cc`, `zquic/test/ZquicRecoveryTest.cc`, `zquic/test/ZquicPacketProtectionTest.cc`, `zquic/test/ZquicRuntimeTest.cc`, `zquic/test/ZquicTimerTest.cc` |
| D | Modify | `zquic/src/Zquic_.hh`, `zquic/src/ZquicLink.hh`, `zquic/src/ZquicStream.hh`, `zquic/src/ZquicRecovery.hh`, `zquic/src/ZquicCliLink.hh`, `zquic/src/ZquicSrvLink.hh`, `zquic/src/Zquic.hh`, `zquic/test/Makefile.am`, `zquic/test/ZquicRecoveryTest.cc`, `zquic/test/ZquicTimerTest.cc`, `zquic/test/ZquicFlowTest.cc`, `zquic/itest/zquictxqueuetest.cc`, `zquic/itest/README.md` |
| D | Create | `zquic/test/ZquicPressureTest.cc`, `zquic/test/ZquicFiniteProvider.hh`, `zquic/test/ZquicAckPublishTest.cc` |
| D1 | Modify | `zquic/src/ZquicLink.hh`, `zquic/test/ZquicTimerTest.cc`, `zquic/test/ZquicRttLossTest.cc`, `zquic/test/ZquicRuntimeTest.cc`, `zquic/test/ZquicLayoutTest.cc`, `zquic/bench/layout.md` |
| E | Create | `zquic/bench/results.md` |
| B–E | Modify | `zquic/bench/README.md`, `zquic/bench/acceptance.json`, `zquic/bench/layout.md`, `zquic/GUIDELINES.md`, `zquic/README.md` |

No wake-protocol changes in `zi/src/ZiMultiplex.*`, `zi/src/ZiEventLoop.*` or
`zm/src/ZmScheduler.*` are selected. Reuse `IOBufWait` without modifying its API.
Keep the committed TCP milestone's shared scheduler/transport fixes and the
existing uncommitted QUIC edits in the baseline; record both identities.

Register the benchmark directory after existing dependencies in the module
traversal and add its generated Makefile to `configure.ac`. Reuse the example's
Client/Server setup and test TLS fixtures, with certificate inputs explicit in
the benchmark CLI. New unit tests use ZuTest/TAP and the existing `make test`
target. The independent verifier is a Python standard-library consumer of output,
not a second C++ implementation sharing the benchmark's validation routine.

Run affected tests per stage and the full zquic suite plus affected Zi, Zm and Ztc tests on
the combined candidate. Use the real `zquictxqueuetest` for endpoint behavior;
it is not an encrypted end-to-end performance benchmark. Follow `docs/BUILD.md`:
`z.config`, dependency-before-consumer builds, `-j8`, and clean/full rebuild after
build-type changes. Release verification needs the prescribed top-level rebuild.
Use Clang optimized without `-pg`/sanitizers for timing; run ASan/LSan and memcheck
in separate correctness builds. Qlog must compile out in release.

Before integration tests, rebuild every invoked example/driver and its dependency
closure. The TCP transcript's stale example binaries produced a false regression
after a library fix; unit-fixture reset also hid a fresh-server initialization bug.
Record source revision plus dirty diff and hashes for the executable/shared-library
closure, compiler flags and tuning inputs. Freeze each checkpoint and verify those
identities before/after a run; retain failed attempts and their exact build IDs.
Do not compare telemetry from incompatible object layouts or change sources while
a frozen build is compiling. Run a real fresh client/server UDP exchange before
the long matrix; unit-only success is not sufficient.

## Benchmark design and acceptance

`zquicbench` has client/server roles using the production Client/Server,
CliLink/SrvLink, STREAM writer/receiver, packet protection and actual UDP endpoint.
CLI options are `--role`, `--address`, `--port`, `--family`, `--cert`, `--key`,
`--trust`, `--cipher`, `--connections`, `--streams`, `--message-bytes`, `--mode`,
`--window`, `--offer-rate`, `--duration`, `--warmup`, `--drain-timeout`, `--cc`,
`--ecn`, `--rx-sid`, `--tx-sid`, `--mx-rx-sid`, `--mx-tx-sid`, `--affinity`,
`--max-samples`, `--heap-tune`, `--hash-tune` and `--output`.
The two tuning paths are optional explicit cold inputs (§9); absent means the
untuned policy, and a supplied unreadable/invalid file fails startup.
Flags `cc`/`ecn` accept `on`/`off`; mode accepts
`serial`, `window`, `scheduled`, `burst`, `oneway`; family accepts `4`/`6`.
Reject missing certificate inputs and unsupported topology rather
than silently substituting mocks. Default CC is explicitly false in the runner.

One ordered request stream owns a monotonically increasing 64-bit sequence.
Wire records are network-byte-order: 32-bit total record length, 32-bit connection
ordinal, 32-bit stream ordinal, 32-bit flags, 64-bit sequence, then deterministic
payload bytes. Payload byte at offset `i` is the low byte of
`sequence + 17 * connection + 31 * stream + i`. The minimum record is 24 bytes.
Flag bit 0 marks warmup; all remaining bits are zero. The server verifies every
byte and echoes the record; one-way mode instead finishes the stream with FIN
after its last record and returns a 24-byte network-order summary containing
64-bit measured record count, payload-byte count and last sequence (all-ones if
empty). That summary is control output, excluded from useful-byte throughput.
The one-way window bounds locally admitted records awaiting the existing
producer-dequeued notification; it is not a window of application replies. Stream reads
support split/coalesced records. Sequence gaps, duplicates, wrong-stream data or
partial final records fail verification; correctness is not sampled.

Timing uses a client-local monotonic clock: `offer` is the fixed scheduled
deadline (or actual request-ready time for serial/window modes); `admit` is when
the STREAM writer accepts the complete record; `reply` is full validated echo
delivery. Admission delay is `admit-offer`, service RTT is `reply-admit`, and
loaded latency is `reply-offer`. One-way mode reports throughput and drain, not
unsynchronized remote latency. UDP-submission timing is diagnostic-only and
reported unavailable in acceptance runs; do not add per-packet timestamps to
production hot paths. Late generators retain original deadlines.

Use 2 seconds warmup, 10 seconds measured offers and a 10-second finite drain
per run. Drain warmup before starting measurement, without restarting the
connection. Keep warmup IDs disjoint from measured IDs and exclude flag-bit-0
records from measured peer totals. Stop issuing offers at the
deadline but retain every offered/admitted/completed count; drain timeout fails.
Bound pending offers to one unapplied offer per stream plus its configured
window; additional scheduled arrivals are counted as missed offers, never
silently shifted into the future. Report generator lateness separately.

Initial required acceptance rows are:

| Mode | Connections | Streams/connection | Record bytes | Window/offered load |
| --- | --- | --- | --- | --- |
| Serial echo | 1 | 1 | 64, 256, 1200, 4096 | One outstanding request |
| Window echo | 1, 4, 16, 128 | 1 | 64, 4096 | 32 outstanding per stream |
| Window echo | 1, 16 | 4 | 64, 4096 | 8 outstanding per stream |
| Scheduled echo | 1, 16 | 1 | 64 | 50%, 80%, 95% of baseline sustainable rate |
| Burst echo | 1, 16 | 1 | 64 | 32-record bursts at 80% baseline sustainable rate |
| One-way | 1, 16 | 1 | 256, 4096 | Window 32; exact final receiver counts |

Run every row for IPv4/IPv6 and baseline/baseline, candidate/baseline,
baseline/candidate, candidate/candidate peers. Primary topology colocates QUIC
Rx with mx Rx and QUIC Tx with mx Tx on isolated slots, LL0. Secondary topology
separates QUIC/mx owners for serial-64 and window-64 at 1 and 16 connections.
Record physical/SMT placement of every process thread, cipher, MTU, offloads,
queue/provider sizes, spin, build hashes and CC/ECN. Tests for loss/reorder,
slow-consumer, finite-provider exhaustion and rebind are correctness rows outside
the timed matrix. No XDP-only slot is started for UDP.

For each scheduled workload, calibrate only the B0 baseline: increase offered
rate geometrically by 25% from 1000 records/s, then bisect the first failing
bracket to 5% relative width. A sustainable row has zero missed offers, complete
drain, exact data, and no growing outstanding backlog over its final five seconds.
Freeze the highest passing rate in `acceptance.json` before candidate measurements.
Do not recalibrate separately for a faster candidate.

Write `meta.json` (schema version 1), `streams.json`, and `samples.csv` to each
peer's output directory after timing. Metadata requires `schema`, `row`, `run`,
`role`, `build`, `peer_build`, `config`, `expected`, `offered`, `missed`, `admitted`,
`completed`, `payload_bytes`, `cpu_ns`, `duration_ns`, `drained`, `exit_status`
and `optional_metrics`. The config contains every CLI value and machine/backend
identity, scheduler ring sizes, tuning-file hashes and readback, and source/ELF
closure hashes. Add `telemetry` metadata listing the required §8 CSVs, capture
phases, field availability, counter intervals and peer rendezvous completion.
`streams.json` contains one row per stream: `connection`, `stream`,
`first_seq`, `last_seq`, `count`, `bytes`, `payload_ok`. Empty streams have null
sequence bounds. `samples.csv` columns are `connection,stream,seq,offer_ns,admit_ns,reply_ns`;
missing admission/reply is an empty field, never zero. The server's sample file
is empty; one-way clients leave reply empty and use final receiver totals.

Allocate owner-local sample arrays before warmup using explicit `--max-samples`,
default 10 million across the process, divided evenly among client streams.
Exhaustion marks the run incomplete and stops offers; never wrap or silently
sample away records. The runner sizes this limit from baseline rate and duration
before campaign freeze and uses the same limit in every arm. Report allocated
sample memory separately from transport memory. `verify.py` joins peer artifacts,
rejects missing/truncated runs, non-monotonic timestamps and schema
mismatches, recomputes all timing quantiles from samples, and reconciles counts
and payload totals. Require `offered = missed + admitted` after drain and
`admitted = completed = receiver measured count`; nonzero missed offers fail a
required acceptance row. Check contiguous per-stream sequence IDs in admitted
samples and matching receiver bounds, and require every `payload_ok` flag.
Never infer success from process exit alone. Diagnostic runs must separately count ACK snapshot/ACK-sent/ACK-of-ACK/flow-state
posts, incoming-peer-ACK posts, application-data handoffs, necessary ACK/control
output notifications, slot-pressure fallbacks and allocations. The ordinary
publication cases must have zero state-copy posts in both directions. Do not
report a reduction by relabeling a copied-state callback as a wake. Optional perf
cycles, syscalls, cache evidence and diagnostic frame attribution have explicit
availability fields; unavailable is not zero.

Before comparing candidates, run five control pairs for each row using that
comparison's baseline (A+B0 for the full/untuned control; the identical selected
B2 policy for later protocol/timer attribution). Retain the B0-calibrated offered
loads across arms. For each
lower-is-better metric (p50/p99/p99.9 loaded latency and CPU time/useful message),
freeze a materiality tolerance equal to the larger of 2% and twice the median
absolute relative paired difference. For useful throughput use the same rule
with 3% minimum. If the resulting tolerance exceeds 10%, fix the fixture or mark
that row inconclusive; do not waive it. Require at least 100,000 completed samples
per arm for a p99.9 decision, extending identical baseline/candidate durations
before campaign freeze if necessary. Report max/outliers without using max as a
stable statistical acceptance threshold.

Run at least five independent alternating baseline/candidate pairs per row,
reversing pair order on successive repetitions. Compute paired relative changes
and a deterministic 10,000-resample percentile 95% interval (seed 1) in the
independent verifier. A required lower-is-better metric passes when its interval's
upper endpoint is within the frozen positive tolerance; throughput passes when
its lower endpoint is above the negative tolerance. Otherwise classify regression
or inconclusive and investigate; never hide a failed row in an aggregate.
Exact delivery, bounded memory and clean owner/backend drain are unconditional.

Use A+B0 (common queue/heap/hash telemetry and fixtures plus only the CC switch)
as the original disabled baseline; label the original enabled build separately. Measure
the telemetry-only checkpoint against the original tree as a separate overhead
control. Do not charge instrumentation exclusively to candidate arms. Keep
B1/B2/C/D/D1 checkpoints and a dependency-only aligned heap checkpoint for
attribution. Isolate B2 sizing from protocol work and D1 timer reuse from D;
hold tuning, ring sizes, binaries outside the changed dependency closure and
workloads fixed in each pair. A retained optimization must show its intended
work reduction in diagnostic runs and a useful latency/CPU/throughput result in
the normal build without a material required-row regression. Correctness fixes
may be retained separately and labeled as such. An inconclusive result is not a
speedup claim. Verify required heap/hash/queue artifacts before claiming a
performance pass: normal-load full/fallback events, hash resizes and unexpected
backing allocations remain explicit findings with their counts and scopes.
Intentional low-capacity/overload tests are separately labeled. Throughput gains
cannot hide a serial p99.9 regression or turn one paired observation into a
repeatability claim. Separate correctness success, measured gains and unmet gates.

Publish `zquic/bench/results.md` with before/after results, raw artifact locations,
all failed/inconclusive rows, concrete layouts, CC branch disassembly, correctness
results and unresolved limits. Include per-owner callback counts and bytes,
full/fallback/heap evidence, timer registrations/wakes, tuning footprint and
configuration readback. Callback reordering, peer-ACK coalescing and backend wake
suppression remain gated and receive no credit unless separately designed,
implemented and measured.
