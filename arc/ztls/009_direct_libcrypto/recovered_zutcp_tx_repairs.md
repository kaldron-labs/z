# Zutcp transmit-path repair plan

## Scope and evidence

This is a proposed plan, not an implementation record. It follows the source
review of the current working tree, including existing uncommitted changes.
No new reproducer, functional run or performance measurement supports this plan
yet. Recheck each source anchor before implementation; preserve unrelated work.

The primary scope is application output through Zi, native Zutcp TCP, Ethernet/IP
encoding, and AF_XDP or DPDK submission and retirement. Include UDP where the
same submission boundary is affected. Review relevant declarations and uses in
`src`, `test`, `util`, `itest`, `example`, `bench` and `interop`; edit only the
components owning demonstrated defects.

Source anchors:

- [Zi producer queue](zi/src/ZiTx.hh): `send()`, `send_()` and completion.
- [Zi dispatch](zi/src/ZiMultiplex.cc): `ZiConnection::send()` and `send_()`.
- [Registered allocation](zi/src/ZiIOBuf.hh): `IOBufPoolAllocator::allocBuf()`.
- [Native connection](zutcp/src/ZutcpCxn.hh): `sendMx()`, `sendAdmitted()`,
  `flushTCP()`, `sendTCP()`, `recordTxPkt()` and `ackTxUnackd()`.
- [Retained source](zutcp/src/ZutcpBuf.hh): `TxBacking`, `TxPacketView`.
- [Range storage](zutcp/src/ZutcpPQueue.hh): `TxStoredRange`, `TxUnackdRanges`.
- [Recovery](zutcp/src/ZutcpRecovery.hh): `PktTxSpace::add()`,
  `OutstandingFrames`, `RetransmitQueue`.
- [Endpoint encoding](zutcp/src/Zutcp_.hh): `Endpoint_::send_()`.
- [Wire construction](zutcp/src/ZutcpIP.cc): `writeTCP()`, `writeIP()`.
- [Device handoff](zutcp/src/Zutcp.cc): `sendPacket()`, `reconcileTx()`.
- [AF_XDP](zxdp/src/Zxdp.cc): `send()`, `serveTx()`, `reapTx()`.
- [DPDK](zxdp/src/ZxdpDpdkInstance.cc): `send()`, `pollTx()`, `reapTx()`;
  [slot leases](zxdp/src/ZxdpDpdkPool.cc).
- [UDP](zutcp/src/ZutcpUDP.cc): `UdpCxn::submit()` and `sent()`.

## Current costs and contracts

Ordinary TCP DATA uses its original registered source slot as final wire backing.
`sendTCP()` constructs a borrowed packet view; the endpoint writes headers ahead
of the existing payload. No payload staging allocation or payload copy is needed
after construction. Software TCP checksum calculation still reads the payload.

A source normally acquires a device-pool slot and a producer `IOBufStub`, then
allocates a retained `TxRanges::Node` and a sent-packet node. Unacknowledged-range
insertion currently allocates another temporary node. Outstanding-range indexes,
recovery queues and scheduler handoffs have additional state-dependent costs.
These are distinct from provisioning UMEM or DPDK pools at setup.

Zi completion reports native queue admission. Source dequeue returns producer
queue credit after packetization. Device completion retires kernel/PMD access.
Cumulative peer ACK retires transport retention. These events are independent;
only the final release of both allocation and device leases permits slot reuse.
SACK evidence alone does not release original backing.

Every repair must preserve:

- Tx ownership of admission, packet construction, recovery, device submission
  and completion bookkeeping; existing Rx-to-Tx state publication and generation
  checks; asynchronous owner drains before destruction.
- Registered backing from the same mx, the original allocator identity, exact
  slot return, and independent caller/device leases through refusal and teardown.
- Direct construction over original TCP backing and stable payload coordinates
  after producer metadata detachment. Do not add a hidden payload-copy fallback.
- Current whole-original send/recovery semantics, including the agreed behavior
  for positive peer windows smaller than an original. Do not introduce splitting,
  resegmentation or coalescing as an incidental repair.
- Raw send's synchronous accepted/refused result, with no commit callback.
  Publish `sentAck` only after acceptance and finish recovery bookkeeping before
  queued peer-ACK work executes. Do not restore an Rx transmitted-frontier gate.
- One outstanding device submission per slot, bounded pending work, control
  reserves, actual-CQ accounting, and progress through stop/restart.
- Zi callback replacement, reentry, signed completion length and offset ownership.
  Native TCP may detach metadata; UDP preserves original producer bytes through
  its completion callback.
- Zxdp owns TCP checksum finalization through `sendTCP()`, selecting device
  offload or its own software fallback. Zutcp owns TCP header/options construction,
  routing and recovery. Keep per-packet owner references, packet searches and
  hot-path heap allocation out of Zxdp.

The current [Zutcp guidance](zutcp/GUIDELINES.md),
[Zxdp interface](zxdp/INTERFACE.md), [Zxdp guidance](zxdp/GUIDELINES.md), and
[I/O policy](docs/IO.md) govern these contracts. Historical QUIC material does
not describe the live TCP wire path. The user's subsequent checksum direction
explicitly extends Zxdp's former raw-only boundary with the `sendTCP()` contract
in R5; update the corresponding interface/guidance during implementation.

## R1. Establish exclusive header access before retransmission writes

**Priority:** first correctness investigation. **Owners:** Zutcp packet builder
and endpoint; Zxdp only if the demonstrated ownership failure belongs there.

The source ordering is confirmed: `Endpoint_::send_()` calls `writeTCP()` before
`Instance::sendPacket()` reaches the backend. AF_XDP rejects `slot.pending` only
inside `send()`; DPDK rejects an existing submission inside `Slot::submit()`.
`sendTCP()` can reuse retained backing for retransmission. Its metadata rollback
does not restore bytes already written into the frame.

Consequently, a retransmission attempted before device retirement appears able
to rewrite headers while the previous submission still owns the slot. Allocation
leases prevent premature reuse but do not themselves establish exclusive write
access. This is a source-level concern, not a reproduced wire-corruption result.

1. Add a deterministic fixture that holds the first submission before device
   consumption/retirement, then attempts recovery over the same backing with a
   changed ACK/window/options snapshot. Snapshot the entire submitted frame,
   including padding, rather than checking payload alone.
2. Prove whether existing owner ordering prevents that attempt. Exercise actual
   `sendTCP()` and endpoint encoding, not just a second raw backend `send()`.
3. If reachable, repair the write/retirement ordering at its owning boundary.
   A refused attempt must leave the outstanding frame unchanged, preserve the
   caller lease and queued recovery work, and eventually retry after safe
   retirement. Prevent mutation before the write, not merely duplicate descriptor
   publication afterward.
4. Preserve the raw accepted/refused interface. Do not introduce a speculative
   writable query, commit callback, unconditional copy, lock, global slot ledger
   or new owner thread. If the existing interface cannot express the required
   ordering, document the minimal necessary contract revision and its hot-path
   cost before implementing an interface change; do not silently bypass the
   current policy.

**Validation:** first send, immediate repeated refusal, recovery after retirement,
ACK-before-CQ and CQ-before-ACK, updated TCP options, both IP families, FIN-bearing
DATA, and stop with a held submission. Check unchanged outstanding bytes,
independent peer checksum/payload acceptance, no extra submission lease on
refusal, and exactly one final slot return. Cover AF_XDP and enabled DPDK; software
fixtures alone do not establish physical-NIC behavior.

**Completion criterion:** either a demonstrated repair with regression coverage,
or evidence proving the suspected overlap unreachable under the actual contract.
Do not report this item fixed solely because duplicate raw sends are refused.

## R2. Remove the temporary unacknowledged-range allocation

**Priority:** first independent performance repair. **Owner:** Zutcp recovery
range insertion.

`recordTxUnackd()` allocates `new TxUnackdQueue::Node{TxUnackdRange{...}}`.
`TxUnackdRanges::add(Node *)` immediately takes ownership, forwards the value to
`add(const TxUnackdRange &)`, and destroys the temporary. The common range store
already has eight inline entries. This allocation does not supply retained
storage or an index hook.

Call the existing value insertion overload directly. Search all repository-owned
callers of the node overload/type; remove that interface if no real owner needs
it, updating affected fixtures together. Retain the indexed fallback and its
actual node allocations when range fragmentation exceeds the inline capacity.
Do not redesign range merging or cumulative ACK semantics in this change.

**Expected improvement:** eliminate one named-heap allocation/free pair per
executed `recordTxUnackd()` insertion, including recovery cases that invoke it.
This is not a claim that all recovery bookkeeping becomes allocation-free.

**Validation:** run existing range insertion/merge, partial ACK, FIN, SACK reneging
and indexed-fallback tests. Confirm the temporary heap allocation disappears
using heap telemetry or focused instrumentation. Do not add a test mirroring
the replacement expression.

## R3. Verify refused-output progress and credit retirement

**Priority:** alongside R1. **Owners:** connection flush/recovery and Instance
completion service. **Status:** contract verification; change code only for a
demonstrated missing continuation or incorrect accounting.

`sendPacket()` can refuse for instance admission, backend ring pressure or an
already-submitted slot. `flushTCP()` stops when a send fails, whereas
`reconcileTx()` only retires device counts. Trace the existing owner continuations
and recovery timers for each refusal; identify which one resumes eligible work.

Use controlled admission and completion gates to establish whether queued DATA,
retransmission and pending ACK/FIN make progress after capacity returns, without
requiring a new application send or an unrelated peer packet. Distinguish the
documented connection-failure policy for exhausted source pools from temporary
submission refusal. Do not turn source exhaustion into waiting/backpressure
propagation to other connections.

If a progress gap is reproduced, connect it to an existing bounded Tx owner
continuation, coalescing repeated enrollment. Preserve recovery priority and
control admission. Do not add per-packet CQ callbacks, timer polling, unbounded
retry lists or a scan of every connection on each completion.

**Validation:** fill the usable DATA capacity while control reserve remains;
release capacity with the producer idle; verify exact byte delivery and eventual
queue retirement. Include refusal after header construction, refused recovery,
stale generations, close during refusal, and final FIN ACK during shutdown.
Reconcile instance pending count, backend submissions and pool slot counts.

## R4. Make the producer completion contract explicit and verify its callers

**Priority:** after the ownership investigation. **Owners:** Zutcp adapter
documentation and any caller shown to violate the contract.

Document admission, source dequeue, device retirement and cumulative ACK as
separate events in the module README. State that accepted native TCP submission
can clear producer metadata before its callback, and admission alone does not
authorize mutation of retained bytes through an alias. Explain the difference
from UDP's preserved producer buffer.

Audit direct Zi users and enabled Ztcp/Ztls consumers for callbacks that access
detached backing, refill the same registered slot, or interpret local completion
as peer delivery. Fix only demonstrated violations at the owning caller; do not
delay every Zi callback until peer ACK or add another backing copy.

Preserve `m_mxTxActive`/`m_mxTxPending` unless their replacement proves the same
reentry contract. Keep callback-controlled offsets and next-buffer installation.

**Validation:** immediate callback installation of another buffer, same-metadata
replacement where supported, nonzero offsets, queue-full resumption, callback
close/reset, and generation reuse. Use existing `zutcpmxtest` and application
fixtures; retain kernel-Zi behavior for any shared caller change.

## R5. Put TCP checksum offload and software fallback in Zxdp

**Priority:** implement after the write-ownership contract is established in R1.
**Owners:** Zxdp's common TCP checksum facility and both device implementations;
Zutcp's wire builder and submission selection. **Status:** user-directed design,
superseding the earlier measurement-only offload investigation.

Zutcp must submit TCP through `Zxdp::Instance::sendTCP()` rather than plain
`send()`. Zxdp must complete the TCP checksum in software when the selected device
or packet layout cannot use hardware offload. Capability selection and fallback
belong behind this API; callers must not duplicate the software checksum or
branch on NIC capabilities.

1. Define `sendTCP()` as synchronous accepted/refused submission with the same
   allocation/device lease, completion, admission and teardown semantics as raw
   `send()`. Supply the frame pointer and wire length plus bounded layout metadata
   sufficient to identify the IP family, TCP start and TCP segment length.
   Exclude Ethernet padding from the TCP checksum. Choose one authoritative
   source for layout; do not carry redundant, independently mutable lengths.
2. Keep Ethernet/IP/TCP header and option construction in Zutcp. Separate TCP
   checksum finalization from `writeTCP()` and route every native TCP output,
   including handshake, ACK, reset, FIN, persist and retransmission, through the
   new device entry point. Keep UDP and generic raw frames on their existing
   paths. IPv4 header checksum can remain finalized in `writeIP()`; TCP checksum
   offload must not implicitly disable it.
3. At backend initialization, discover and enable supported checksum offload.
   Cache usable capabilities, and check packet-specific eligibility at submission.
   Capability absence is ordinary operation, not a reason to reject valid TCP
   output. Support IPv4 and IPv6 with variable TCP option lengths.
4. Implement one common software TCP checksum helper within Zxdp, including
   pseudo-header accumulation, odd payload lengths and byte-order handling.
   Both backends use it when offload is unavailable or unsuitable. It writes
   directly into the existing frame, without copying or allocating payload.
5. On the hardware path, initialize checksum bytes and native submission metadata
   as required by the backend/device contract. Set DPDK mbuf header lengths and
   offload flags explicitly; AF_XDP must use an actually supported metadata path
   or choose software. Clear stale offload state when a slot is reused. Refresh
   all required state on retransmission, including transitions between hardware
   and software paths; never reuse an old checksum seed as a completed checksum.
6. Establish safe write access before either backend finalization or Zutcp's
   preceding header writes. Reject duplicate in-flight use before mutating the
   submitted frame. Resolve refusal rollback and retry semantics together with
   R1; moving checksum calculation alone does not fix the earlier header race.
7. Update the Zxdp interface and affected module guidance, packet fixtures and
   direct codec callers together. Tests that construct frames without a device
   must explicitly finalize their checksum; do not retain a second production
   fallback in Zutcp merely to preserve a fixture's old call shape.

**Validation:** independently verify checksums at the receiving peer with
offload available, unavailable and packet-ineligible. Exercise both backends,
both IP families, zero/odd/full-size payloads, TCP options, Ethernet padding,
all control packets and retransmission with changed ACK/window/options. Check
refusal, slot reuse and stop/restart for stale flags, modified in-flight bytes,
duplicate leases and exact retirement. A capture before NIC checksum completion
does not establish a bad wire checksum. Software-only success does not establish
hardware-offload correctness; record unavailable device coverage explicitly.

**Expected improvement:** hardware-capable paths avoid the CPU's TCP payload
checksum traversal. Software-only devices retain a complete, correct checksum
without caller capability branching. Measure latency, CPU cost and throughput;
do not claim that moving the software loop between libraries makes it cheaper.

## Measurement-gated follow-ups

These are investigations, not authorized assumptions that the design is wrong.

### O1. Account for remaining metadata and scheduling costs

Measure producer stubs, retained source nodes, sent-packet nodes, outstanding
range-tree nodes, retransmit queue/hash nodes and owner posts per application
message and wire segment. Separate first-use container provisioning from steady
state and recovery. Include reference-count traffic and retained bytes.

The TCP path generally records one DATA reference in a `SentPkt` with capacity
for eight references. Measure its actual node size and cache cost before changing
the layout. Consider consolidation only if it preserves multiple transmission
identities, late ACKs, cumulative/SACK handling, and prompt payload-lease release.
Historical records must not keep live payload unnecessarily. Do not move metadata
into device backing or sacrifice caller type identity merely to reduce counts.

### O2. Measure checksum and batching costs

Profile software checksum traversal separately from copying. Compare small FIX
messages, full segments, bursts, idle first-send latency, and recovery. Keep the
64-packet flush/CQ bounds unless measurements justify a change; report scheduler
fairness and control latency as well as throughput. Compare R5's software and
hardware paths using the same workload and verify actual backend selection;
independent wire validation remains required for offload acceptance.

### O3. Retain and explain required copies and size limits

Keep UDP's producer-to-wire copy unless a concrete replacement preserves the
original completion-buffer contract on both devices. Multicast loopback has an
additional full-frame copy with a separate receive owner; measure it separately.

Explain that native TCP requires registered, appropriately sized originals.
Oversized input and a reduced published payload budget currently fail rather
than transparently split retained data. This is the agreed whole-original policy,
not a defect to repair by adding fallback copies or new segmentation logic.

## Execution and acceptance

1. Rebase this plan's source observations onto the working tree at execution
   time. Record baseline heap counts, relevant tests and the active compiler,
   sanitizer and device configuration. Preserve existing changes.
2. Establish R1's ownership evidence and R3's progress evidence. Implement R2
   independently. Keep correctness and measured performance changes reviewable
   as separate patches; do not bundle optional layout/batching experiments.
3. Apply demonstrated ownership/progress repairs, then update the completion
   contract and affected consumers. Record any policy/interface decision needed
   for R1 rather than inventing an implicit exception. Implement R5 over the
   established ownership contract, with its interface/guidance updates and
   software fallback, before claiming checksum-offload support.
4. Rebuild affected libraries before their dependents using `make -j8`, sharing
   one jobserver if builds run concurrently. Follow [BUILD](docs/BUILD.md),
   current module guidance and applicable [REBUILD](REBUILD.md) freezes. Reuse
   the active build; do not reconfigure or clean merely to write or verify this
   plan. A required lower-layer change must explicitly reconcile its freeze.
5. Build default targets before test targets. Run affected Zutcp unit tests,
   then the five native drivers: `zutcppairtest`, `zutcppooltest`,
   `zutcpstacktest`, `zutcpiptest`, `zutcpmxtest`. For backend changes, run Zxdp
   unit/integration coverage first. Follow the documented private fixtures in
   [Zutcp itest](zutcp/itest/README.md) and [Zxdp itest](zxdp/itest/README.md).
6. Run independent kernel-peer interoperability in both roles and IP families;
   enabled DPDK coverage; UDP/mixed transport coverage when the common handoff
   changes; and available Ztcp/Ztls application fixtures. A skipped backend or
   optional consumer is a recorded limitation, not acceptance evidence.
7. Use Clang/debug/ASan with leak detection for development and applicable memory
   checks. Keep any non-ASan Memcheck or optimized performance closure separate
   and consistent. Functional ASan timings are not performance results.

Use explicit fixture gates, owner continuations and observed completion state
for correctness tests. Timeouts bound failure; sleeps do not prove ordering.
Captures and independent peers must establish the expected checksum, payload,
ACK and recovery behavior. Report physical-NIC coverage separately from veth or
ring-PMD results.

The implementation record must list changes, reproduced failures, allocation and
copy deltas, tests and skips, configuration, remaining concerns and measurements.
No repair is complete with leaked leases, premature backing reuse, modified bytes
under an outstanding device submission, stranded eligible work, lost control
reserve, or a shutdown that releases owners before accepted work retires.
