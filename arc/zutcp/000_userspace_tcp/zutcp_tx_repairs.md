# Zutcp transmit-path repair plan

## Scope and evidence

This is the repair plan and execution record for the working tree, including
existing uncommitted changes. The authorized current-configuration execution is
complete: R1–R5 have implementation and available-device regression evidence,
and O1–O3 have scoped measurements and recorded conclusions. Physical-NIC
offload and ARM execution remain unverified; they are recorded limitations,
not passing coverage. The final requirement audit below distinguishes these
limits from completed work. Source observations alone do not establish runtime
acceptance. Preserve unrelated work.

## Progress at this revision

| Item | Current implementation | Verification status |
| --- | --- | --- |
| R1 | Retained endpoint output calls `txReady()` before header encoding. Both backends expose slot readiness, and `zutcpstacktest` holds the sender while repeated real endpoint recovery attempts check the entire frame remains unchanged. | Focused software-device gates passed on both backends, including real FIN-bearing retained DATA, both ACK/retirement orders and held-stop coverage. Broader regression and measurement/coverage audit are recorded below. |
| R2 | `recordTxUnackd()` inserts a value directly; `TxUnackdRanges` no longer exposes the temporary node interface. Inline storage and indexed fallback remain. | Range/recovery tests passed. Named-heap telemetry over accepted/refused whole originals confirms zero temporary-range allocations. |
| R3 | First-DATA and control-allocation gaps were reproduced and repaired with bounded, coalesced completion-driven continuation; Tx reset and teardown cancel membership. SYN allocation refusal now arms its existing PTO. | Five native progress/cancellation cases, IPv4/IPv6 final-FIN-ACK gates and the 130-waiter test passed; broad regression results are recorded below. |
| R4 | The module README documents all four completion boundaries, producer metadata detachment and UDP's preserved descriptor. Callback/reentry fixtures exist in `ZutcpDataTest`. | Source audit found no demonstrated native caller violation; callback/reentry and Ztcp/Ztls application fixtures passed. |
| R5 | Software checksum and seed preparation now live in `Zutcp::Instance::tcpChecksum(...)`; start caches `tcpChksumOffload()`, device callers use plain `send()`, and the disabled Rx check guards cached state. DPDK owns native metadata; AF_XDP discovers netdev XSK capability and enables registered metadata on native zero-copy service. | Available registration/fallback, software and kernel-emulated wire checks passed. Physical NIC offload and ARM remain unverified; see the final audit for scope. |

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
- [Device handoff](zutcp/src/Zutcp.cc): `sendPacket()`, `submitPacket()`,
  `submittedPacket()`, `reconcileTx()`.
- [Checksum code](zutcp/src/ZutcpChecksum.cc) and
  [layout/seed helper](zutcp/src/ZutcpChecksum.hh): relocated under R5.
- [Held-submission fixture](zutcp/itest/zutcpstacktest.cc): real endpoint header
  encoding with the sender held and repeated recovery attempts.
- [AF_XDP](zpkt/src/Zpkt.cc): `send()`, `serveTx()`, `reapTx()`.
- [DPDK](zpkt/src/ZpktDpdkInstance.cc): `send()`, `pollTx()`, `reapTx()`;
  [slot leases](zpkt/src/ZpktDpdkPool.cc).
- [UDP](zutcp/src/ZutcpUDP.cc): `UdpCxn::submit()` and `sent()`.

## Current costs and contracts

Ordinary TCP DATA uses its original registered source slot as final wire backing.
`sendTCP()` constructs a borrowed packet view; the endpoint writes headers ahead
of the existing payload. No payload staging allocation or payload copy is needed
after construction. Software TCP checksum calculation still reads the payload.

A source normally acquires a device-pool slot and a producer `IOBufStub`, then
allocates a retained `TxRanges::Node` and a sent-packet node. Unacknowledged-range
insertion now uses a value directly, eliminating the former temporary node.
Outstanding-range indexes, recovery queues and scheduler handoffs have additional state-dependent costs.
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
- The target checksum boundary is Zutcp-owned software calculation through
  `Zutcp::Instance::tcpChecksum(...)`, using offload state cached from Zpkt during
  start. Zpkt discovers/enables device offload and submits through plain `send()`;
  it does not calculate software TCP checksums. Keep per-packet owner references,
  packet searches and hot-path heap allocation out of Zpkt.

The current [Zutcp guidance](zutcp/GUIDELINES.md),
[Zpkt interface](zpkt/INTERFACE.md), [Zpkt guidance](zpkt/GUIDELINES.md), and
[I/O policy](docs/IO.md) govern these contracts. Historical QUIC material does
not describe the live TCP wire path. R5 below supersedes this plan's earlier
Zpkt-owned `sendTCP()`/software-fallback design. Reconcile corresponding interface,
guidance and codec comments during implementation.

## R1. Establish exclusive header access before retransmission writes

**Priority:** first correctness investigation. **Owners:** Zutcp packet builder
and endpoint; Zpkt only if the demonstrated ownership failure belongs there.

The earlier ordering concern has an implementation repair: `Endpoint_::send_()`
checks `Instance::txReady()` for retained backing before `writeTCP()`. AF_XDP
checks the existing slot's pending state; DPDK checks that only the caller lease
is held. Encoding and synchronous send remain on the same Tx owner with no
intervening submission. Readiness reserves nothing, acquires no lease and adds
no slot state; backend send still performs its own admission checks.

The corresponding Zpkt interface and guidance now explicitly permit this
readiness query. This is the contract revision required by the earlier plan,
which prohibited introducing a speculative writable query without establishing
its ownership and hot-path cost. The implementation uses existing slot lookup
and state, without a new ledger, callback, lock or owner.

`zutcpstacktest` now gates the sender, submits through the real endpoint encoder,
snapshots the wire frame including padding, and attempts recovery three times
with changed ACKs/window. It now covers eight wire profiles: IPv4/IPv6, TS/SACK
options and FIN flags. Refused attempts also change timestamp/SACK values and
option length while preserving the original payload position. It checks refusal,
unchanged bytes and unchanged pending count, then compares the independent peer's
entire received frame and a separate bytewise checksum reference. These AF_XDP
cases passed (see execution record). `zutcpdpdktest::heldOwnership` now repeats
them while a fixture-held PMD mbuf preserves actual driver ownership. It checks
callback entry for every attempted encoding, exact native reference count,
changed post-retirement wire headers, both peer-ACK/device-retirement orders and
stop with a held PMD submission. The original AF_XDP profile overrides remain
codec-only, but the follow-up `checkSourceRetirement` exercises actual DATA and
DATA+FIN references through the endpoint, with both peer-ACK/CQ orders. The DPDK
FIN profiles now carry FIN in the retained protocol reference through original
send, refused attempts, recovery and final ACK. These direct reference-API tests
do not change the native packetizer's policy of emitting FIN separately.

The required ownership contract and acceptance gates are:

1. Preserve the full-frame and retained-source retirement proofs on both
   backends, including FIN-bearing DATA, both peer-ACK/device-retirement orders
   and held-stop behavior. Continue checking entire frames, including padding,
   rather than payload alone. Focused available-device evidence is below;
   physical NIC behavior is still not established by software fixtures.
2. Verify the readiness guard prevents writes during device ownership. Exercise actual
   `sendTCP()` and endpoint encoding, not just a second raw backend `send()`.
3. If reachable, repair the write/retirement ordering at its owning boundary.
   A refused attempt must leave the outstanding frame unchanged, preserve the
   caller lease and queued recovery work, and eventually retry after safe
   retirement. Prevent mutation before the write, not merely duplicate descriptor
   publication afterward.
4. Preserve the documented `txReady()` Tx-owner contract and raw accepted/refused
   send interface. Do not add a reservation, commit callback, unconditional copy,
   lock, global slot ledger or new owner thread. Document any further necessary
   interface revision and its hot-path cost before implementation.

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

**Status:** implemented and measured in the existing whole-original fixture;
range/recovery tests passed. See the execution record for named-heap deltas.

`recordTxUnackd()` now calls
`m_txUnackd.add(TxUnackdRange{offset, length, fin})` directly.
`TxUnackdRanges` exposes value insertion without the former temporary `Node`
interface. Its eight inline entries and real indexed-fallback allocations remain.
Range merging and cumulative ACK behavior are not redesigned by this repair.

Confirm repository callers and fixtures use the value interface, then execute
the existing coverage below. Do not reintroduce a temporary node wrapper.

**Expected improvement:** eliminate one named-heap allocation/free pair per
executed `recordTxUnackd()` insertion, including recovery cases that invoke it.
This is not a claim that all recovery bookkeeping becomes allocation-free.

**Validation:** run existing range insertion/merge, partial ACK, FIN, SACK reneging
and indexed-fallback tests. Confirm the temporary heap allocation disappears
using heap telemetry or focused instrumentation. Do not add a test mirroring
the replacement expression.

## R3. Verify refused-output progress and credit retirement

**Priority:** alongside R1. **Owners:** connection flush/recovery and Instance
completion service. **Status:** completion continuations and SYN allocation-failure PTO repaired;
progress/cancellation and bounded-service regressions passed. Complete the
remaining scenario-specific acceptance gates below.

`sendPacket()` can refuse for instance admission, backend ring pressure or an
already-submitted slot. `flushTCP()` stops when a send fails. Previously,
`reconcileTx()` only retired device counts; it now also schedules the waiting
connection continuation when an actual completion returns capacity.
`submittedPacket()` activates Tx completion service for the first pending
submission and periodically reconciles counts during continuous output;
`submitPacket()` also reconciles on admission pressure. These mechanisms keep CQ
retirement live with an idle producer. Continue tracing recovery/FIN cases
against their existing protocol timers and the new completion continuation.

Use controlled admission and completion gates to establish whether queued DATA,
retransmission and pending ACK/FIN make progress after capacity returns, without
requiring a new application send or an unrelated peer packet. Distinguish the
documented connection-failure policy for exhausted source pools from temporary
submission refusal. Do not turn source exhaustion into waiting/backpressure
propagation to other connections.

The gated AF_XDP fixture now reproduces the first-DATA gap: five unrelated
DATA submissions fill admission while the sender is held; a queued first original
is refused. After release, CQ retires all five, but the original remains queued
and the peer receives no bytes. It has no accepted DATA to arm an RTO.

Repair contract: add one intrusive wait membership per connection, bounded by
live connection admission. Enroll after an actual synchronous output refusal or
internal control-buffer exhaustion while counted device submissions remain. A second gated case
reproduces ACK allocation exhaustion before the submission callback; this is
separate from application source exhaustion, which still fails admission.
CQ retirement posts one coalesced Instance Tx continuation, servicing at most 64 waiters per turn and
attempting recovery before fresh output. A waiter can re-enroll on repeated
refusal, but retries consume a finite completion-triggered budget; no timer or
empty-CQ polling generates retries. Cancel membership on Tx generation reset
and owner teardown, before destruction. The list owns no reference. Cost is two
pointers per connection plus a saved generation, fixed Instance list/counter
state, O(1) failure/cancellation operations and no per-packet callback/allocation.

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

**Status:** documentation, scoped source audit and existing fixture execution
completed; no demonstrated caller violation found (see execution record).

The module README now distinguishes admission, source dequeue, device retirement
and cumulative ACK. It states that accepted native TCP submission can clear
producer metadata before its callback, that callbacks read signed completion
length, and that admission does not authorize alias mutation of retained bytes.
It also documents UDP's preserved producer descriptor and independent leases.
`ZutcpDataTest` includes callback/queue resumption and reentry fixtures; their
presence does not complete the caller audit.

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

## R5. Move software TCP checksum ownership into Zutcp

**Priority:** finish over R1's established write-ownership contract.
**Owners:** Zutcp Instance and wire path; Zpkt device capability discovery,
offload enablement and native submission metadata. **Status:** software ownership relocated; both device metadata paths implemented.
Physical NIC and broader matrix acceptance remain open.

At initial inspection, the working tree had `ZpktChecksum.cc`,
`ZpktChecksum.hh`, `ZpktTCP.hh` and a virtual `Zpkt::Instance::sendTCP()`.
AF_XDP finalized checksums in software; DPDK selected hardware or software per
packet. That implementation has now been relocated/revised:

- `ZutcpChecksum.cc/.hh` contains the existing scalar/SIMD implementation and
  seed helper; the public entry points are `Zutcp::Instance::tcpChecksum(...)`.
- Start reads the device's active offload state after successful activation and
  before publishing Up. TCP submissions finalize or seed in Zutcp, then call
  plain device `send()`. Refusal restores the preceding checksum field.
- The Zpkt software implementation and `sendTCP()` entry points are removed.
  DPDK derives native header lengths/flags through `rte_net_get_ptype()` without
  changing caller bytes. Short TCP frames exclude software padding from the
  mbuf extent so the NIC supplies padding after checksum completion.
- AF_XDP queries netdev generic-netlink XSK checksum capability, reserves a
  private aligned metadata prefix and registers its length with UMEM. It reports
  active offload only with metadata registration, native zero-copy service and
  current driver support; copy mode and unsupported registration report false.
  Full-page pool capacity is preserved by disabling optional metadata. Accepted
  TCP descriptors carry checksum start/offset and exclude software padding;
  generic frame reuse clears descriptor options. No library software checksum
  flag or payload checksum traversal is introduced.
- Disabled Rx validation moved from the stateless free codec into Instance;
  it remains under `#if 0` with `if (!m_tcpChksumOffload)`.
- Codec fixtures use the Zutcp facility. `ZutcpChecksumTest` moved with the
  implementation and adds restart capability selection, software/seed output,
  refused-send rollback and metadata-detachment coverage for both IP families.

The target requirements and remaining acceptance checklist are:

1. Move software TCP checksum code into Zutcp and expose it as
   `Zutcp::Instance::tcpChecksum(...)`. Retain pseudo-header accumulation,
   IPv4/IPv6 support, odd lengths, byte-order handling and existing optimized
   accumulation where applicable. Exclude Ethernet padding. Calculate directly
   over the original registered frame with no payload copy or allocation.
   Preserve the ability to validate an already checksummed segment.
2. Add `bool Zpkt::Instance::tcpChksumOffload();`. It returns true when TCP
   checksum is actually being offloaded on the active device, rather than merely
   advertised by a NIC. Zpkt queries DPDK / AF_XDP capabilities and enables offload
   when supported and necessary. Unsupported or unavailable offload returns
   false; the current AF_XDP path must report false unless a supported metadata
   path is installed. Zpkt has no software TCP checksum implementation.
3. During Zutcp start, after the device has established its active offload
   configuration and before packet service begins, read `tcpChksumOffload()` into
   `m_tcpChksumOffload`. Refresh it on every start, including restart, rather
   than retaining discovery-time capability after activation fallback.
4. Use that cached state to finalize software TCP checksums in Zutcp when
   offload is unavailable. Cover every native TCP output: handshake, ACK, reset,
   FIN, persist, DATA and retransmission. Keep IPv4 header checksum finalization
   in the wire builder independent of TCP offload. On the offload path, prepare
   checksum fields/seeds and native device metadata as required by the actual
   backend contract. Packet layouts emitted while the capability is true must
   be supported by that contract; do not silently omit a checksum for an
   ineligible layout or restore a software fallback inside Zpkt.
5. Remove `Zpkt::Instance::sendTCP()` and both backend overrides. Callers revert
   to plain `send()` with the same synchronous accepted/refused, lease,
   completion and teardown semantics. Reconcile the current TCP-specific
   submission/layout plumbing with that interface; Zpkt still owns native
   offload enablement and submission flags, not software checksum calculation.
   Refresh required flags/lengths on each submission and clear stale state on
   slot reuse, refusal and stop/restart.
6. Keep disabled Rx software checksum validation under `#if 0`, with its
   capability guard expressed where the Instance's cached state is available:

   ```cpp
   #if 0
   if (!m_tcpChksumOffload) {
     // Validate with Zutcp::Instance::tcpChecksum(...).
   }
   #endif
   ```

   The current free `readTCP()` has no Instance state; reconcile the receive
   call boundary so this guard uses the real cached member. Do not enable
   software Rx validation as part of the move or leave an unconditional
   checksum check inside the disabled block.
7. Preserve R1's readiness check before header writes, software finalization or
   offload preparation. Keep encoding and send on the same Tx owner; a refusal
   must leave an already outstanding frame untouched and acquire no extra lease.
8. Move checksum tests and build entries with their owning implementation.
   Update direct codec fixtures to use the Zutcp facility, and remove obsolete
   Zpkt software helpers, exports and includes. Reconcile module guidance,
   interface documentation and wire-code comments with this boundary. Keep
   device capability/metadata tests in Zpkt.

**Validation:** independently verify checksums at the receiving peer with
offload active and inactive. Exercise both backends, both IP families,
zero/odd/full-size payloads, TCP options, Ethernet padding, all control packets
and retransmission with changed ACK/window/options. Check active capability
reporting after configuration fallback and restart, plus supported offload
layouts and required seeds/flags. Check refusal, slot reuse and stop/restart for
stale state, modified in-flight bytes, duplicate leases and exact retirement.
Keep Rx validation disabled and verify the guarded source uses cached state.
A capture before NIC completion does not establish a bad wire checksum.
Software-only success does not establish hardware-offload correctness; record
unavailable device coverage explicitly.

**Expected improvement:** hardware-capable paths avoid the CPU's TCP payload
checksum traversal. Software-only devices retain a complete checksum calculated
by Zutcp. Measure latency, CPU cost and throughput; moving the software loop
between libraries alone does not make it cheaper.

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

UDP now frames directly in registered producer headroom, preserving its original
producer descriptor and payload through the completion callback. The former
producer-to-wire copy is absent; preserve this path and validate independent
caller/device leases on both backends. Multicast loopback still makes a full-frame
copy for a separate receive owner; measure that required copy separately.

Explain that native TCP requires registered, appropriately sized originals.
Oversized input and a reduced published payload budget currently fail rather
than transparently split retained data. This is the agreed whole-original policy,
not a defect to repair by adding fallback copies or new segmentation logic.

## Execution and acceptance

1. Rebase this plan's source observations onto the working tree at execution
   time. Record baseline heap counts, relevant tests and the active compiler,
   sanitizer and device configuration. Preserve existing changes.
2. Validate R1's implemented readiness guard and R3's progress evidence. Verify
   R2's implemented value insertion and allocation delta independently. Keep correctness and measured performance changes reviewable
   as separate patches; do not bundle optional layout/batching experiments.
3. Apply any remaining demonstrated ownership/progress repairs and complete R4's
   caller audit against the documented completion contract. Preserve R1's explicit
   readiness contract. Finish R5's move into Zutcp, active capability query/cache,
   plain `send()` boundary and interface/guidance updates before accepting the
   checksum work. Do not treat the existing Zpkt software fallback as completion
   of the revised R5.
4. Rebuild affected libraries before their dependents using `make -j8`, sharing
   one jobserver if builds run concurrently. Follow [BUILD](docs/BUILD.md),
   current module guidance and applicable [REBUILD](REBUILD.md) freezes. Reuse
   the active build; do not reconfigure or clean merely to write or verify this
   plan. A required lower-layer change must explicitly reconcile its freeze.
5. Build default targets before test targets. Run affected Zutcp unit tests,
   then the five native drivers: `zutcppairtest`, `zutcppooltest`,
   `zutcpstacktest`, `zutcpiptest`, `zutcpmxtest`. For backend changes, run Zpkt
   unit/integration coverage first. Follow the documented private fixtures in
   [Zutcp itest](zutcp/itest/README.md) and [Zpkt itest](zpkt/itest/README.md).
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


## Execution record — 2026-11-22

Configuration reused without reconfiguration or cleaning: Clang, debug/ASan,
x86-64, DPDK enabled. Builds use `make -j8` in dependency order. The revised R5
explicitly authorizes its scoped Zpkt changes despite the older REBUILD phase-5
freeze; unrelated lower modules are preserved.

Implemented in this execution: R5 checksum relocation, capability cache and
plain send boundary; corresponding guidance/interface/README updates; moved
checksum tests and added restart/refusal checks. No new payload copy, packet
allocation or device lease is introduced by the move. Software traversal remains
necessary when offload is inactive. DPDK packet classification adds bounded
header parsing only when TCP offload is active; hardware cost is unmeasured.

Execution logs and generated failure/success residue are preserved outside the
worktree at `/home/ubuntu/zutcp-tx-evidence-20261122`.

Validation so far:

- Zpkt unit suite: 6 programs, 18 top-level tests passed.
- Zpkt AF_XDP packet/filter/wake tests passed; sender, leases and unstarted
  packet cases passed in separate private namespaces.
- Zpkt DPDK packet/wake/loop suite: 3 programs, 8 top-level tests passed.
- Zutcp checksum test passed, including cached capability refresh across three
  starts, IPv4/IPv6 software and seed paths, checksum rollback on refusal and
  backing detachment on acceptance.
- Initial Zutcp unit run passed 22 programs; `ZutcpHandshakeTest` aborted because
  its FIN/replacement fixture requested a writer without a registered allocator.
  GDB identified `GateApp::dataTxAllocator()` accessing cold Instance allocators.
  The fixture now provides typed registered backing for both writer and retained
  sends; its rerun passed all 24 top-level tests.
- Zutcp pool, stack and IP integration drivers passed. The stack driver includes
  the gated real endpoint recovery frame check. The initial pair invocation used
  stale example binaries after the Instance layout change; examples were rebuilt
  before rerunning. The corrected pair run passed all 28 cases; the mx driver
  passed in the initial combined run. All five native drivers therefore passed
  across these runs; the stale-example pair failure is excluded from acceptance.
- Zutcp DPDK driver passed, covering both families and TCP/UDP/mixed traffic.
- UDP/mixed fixtures passed for IPv4 and IPv6.
- Ztcp and Ztls application fixtures passed: 2 drivers, 8 top-level tests.
- Kernel-peer matrix passed all 36 cases under the required anonymous outer
  network namespace. Earlier launcher mistakes (wrong working directory, then
  missing outer namespace) are excluded from transport acceptance.

R4 source audit: native Ztcp/Ztls use the common ZiTx queue. Its completion uses
signed `io.length` and callback-owned offsets; descriptor owner identity survives
native detachment. Ztcp/Ztls completion handlers consume success/failure rather
than dereferencing detached payload. The direct Zi HTTP example uses descriptor
length in its completion but configures kernel Zi only; it is not a demonstrated
native caller defect. Existing callback/reentry tests passed in ZutcpDataTest.
Keep `m_mxTxActive`/`m_mxTxPending`.

At that checkpoint, open work included R3's producer-idle progress gates, R2 heap
telemetry and R1 option/family/FIN/retirement coverage beyond the existing
software-device fixtures. R2 and the reproduced R3 gaps now have the follow-up
evidence below. Physical-NIC checksum offload, ARM execution, optimized
performance measurements and a consistent non-ASan Memcheck closure are not established by
these ASan software-device runs. Keep the overall goal active.


### R2/R3 follow-up execution

`r2-telemetry.log` records heap request/free deltas around the existing
whole-original send/refusal, partial ACK, full ACK and SYN fallback scenarios.
Each case reports zero requests/frees for `Zutcp.TxUnackdRange`, the inline range
array and its indexed fallback. An accepted ordinary original still allocates
and frees one retained `TxRanges` node, one sent-packet node and one outstanding
range node. Refused ordinary DATA allocates only its retained source node;
refused SYN DATA has provisional sent/outstanding nodes. Accepted SYN fallback
also uses a retransmit-queue node. These are named-heap application requests,
including cache traffic, rather than just arena provisioning.

In this x86-64 debug/ASan configuration, `sizeof(SentPkt)` is 528 bytes, its
sent-queue node is 688 bytes, and a retained `TxRanges` node is 352 bytes. This
starts O1's accounting; it is not a cache-cost or optimized timing result, and
no metadata consolidation is justified by these measurements alone.

`r3-before.log` demonstrates a refused first original left queued after all five
blocking AF_XDP submissions retired; the independent peer saw no original bytes.
`r3-after.log` passes that same scenario with the completion-driven continuation.
`r3-controls-before.log` then passes reset/close cancellation cases but reproduces
internal ACK/control allocation exhaustion leaving work idle after CQ. The
control-only allocation failure now enrolls on the same wait path while counted
submissions remain. Application original admission/exhaustion is unchanged.
The 130-connection synthetic device test passed: it checks finite
completion-triggered passes over more than two 64-entry owner turns, repeated
enrollment coalescing, exact submission retirement and drained stop.
`r3-controls-after.log` passes all four gated native scenarios (idle first DATA,
generation reset, close and internal control exhaustion), including peer bytes
for the live cases and no old output for cancelled cases. The fresh full unit
suite passed all 23 programs / 327 top-level tests. The full module default build
completed without warnings, and the extra UDP driver was rebuilt explicitly
because it is not part of the default target. DPDK and Ztcp/Ztls application
reruns passed; IPv4/IPv6 UDP mixed fixtures returned success. The fresh kernel
matrix passed all 36 cases. The five-driver native rerun passed all 89 top-level
tests (`r3-native.log`), including the mx lifetime/reentry matrix.

Premature runs of the still-stale Runtime binary after an interrupted build and
the extra (non-default) UDP driver produced Instance-size ABI mismatches. These
outputs are excluded from acceptance. The full default build and explicit extra
target rebuild completed before their passing reruns.


Initial SYN control-allocation refusal was reproduced with a focused connection
fixture (`syn-before.log`). The shared refusal helper now arms the existing SYN
PTO for both allocation and send refusal. The regression checks the deadline and
fires it to reach the SYN retry (`syn-after.log`). The fresh full module build and
explicit extra UDP target completed without warnings; 23 unit programs / 328
top-level tests passed (`syn-offload-units.log`).

AF_XDP capability/metadata implementation is now present. `offload-tests.log`
records seven lower unit programs / 22 top-level tests. Metadata parsing and
arena checks cover private alignment, untouched caller bytes, VLAN/options,
truncation and full-page fallback. Actual generic-netlink family discovery was
observed with strace (`offload-query.strace`); the veth advertises no checksum
capability. Actual kernel metadata registration passed, together with injected
legacy-flag and unavailable-metadata fallbacks (`offload-registration-0.log`
through `-2.log`). The legacy retry test does not establish older-kernel support.

`offload-wire.log` passes independent IPv4/IPv6 wire validation using fixture-only
capability/zero-copy emulation and the real kernel's software checksum test flag.
It covers empty/odd/full-MTU payloads, TCP options, padding, refused duplicate
submission, raw-frame slot reuse and enabled/disabled/enabled capability restart
on retained backing. The production library never requests that software flag.
An initial fixture failure used an IPv6 packet larger than the veth MTU; the
corrected fixture uses 1440 payload bytes for a 1500-byte IPv6 packet. This result
validates descriptor/seed integration, not physical NIC checksum execution.

The final regression rerun passed five native drivers / 89 top-level tests
(`syn-offload-native.log`), all 36 independent kernel cases
(`syn-offload-kernel.log`), DPDK integration (`syn-offload-dpdk.log`), Ztcp/Ztls
application drivers / eight tests (`syn-offload-apps.log`), and IPv4/IPv6 mixed
UDP fixtures (`syn-offload-udp4.log`, `syn-offload-udp6.log`, successful exits).
Lower packet/filter/wake drivers passed after the fixture interposition changes
(`offload-final-xdp.log`); the corrected wire test and all three registration
modes passed on the final fixture binary. All evidence is under
`/home/ubuntu/zutcp-tx-evidence-20261122/`. Source whitespace checks passed.

Focused R1 software-device ownership gates now pass on both backends, including
retained DATA+FIN and both ACK/device-retirement orders. The remaining goal work
is the requirement/evidence audit, measurement-gated follow-ups and explicit
unavailable-platform/device coverage described below. Native FIN is emitted separately from DATA;
the source observation and final-ACK lifecycle evidence below distinguish this
from directly constructed FIN-bearing DATA references. The expanded option/family
codec profiles and final-ACK gates are recorded below.
AF_XDP hardware offload is restricted to advertised native zero-copy metadata;
copy mode remains software output in Zutcp. The available `ena` interface carries
the workspace network; no separate physical NIC is provisioned for wire-offload
acceptance. Current-build-only scope excludes creating a separate optimized or
non-ASan build merely to obtain performance or Memcheck observations.


### Expanded R1 ownership fixture

`r1-matrix.log` passes the real endpoint's eight held-submission wire profiles
in the current Clang debug/ASan build. Both IP families combine no options or
TS/SACK options with absent/present FIN wire flags. Each accepted frame is held
while three later callback attempts change ACK/window, timestamp/SACK values and
option length; original payload coordinates stay fixed. The complete outstanding
frame remains identical and pending admission does not increase. After sender
release an independent packet socket receives the exact snapshot, and an
independent bytewise checksum validates TCP and (for IPv4) the IP header. The
existing native recovery resumes after CQ in this same driver. These bounded
header overrides do not change the synthetic writer's FIN history, so actual
FIN-bearing DATA lifecycle and DPDK/physical-device coverage remained separate
gates at that checkpoint; later software-device evidence follows below.


### R3 refused recovery progress

`r3-recovery.log` passes the expanded stack driver (85 internal assertions),
including all eight R1 profiles above and a fifth completion-progress scenario.
With the sender held, an accepted eight-byte original and four unrelated DATA
frames fill usable admission. Four logical peer ACKs trigger the existing
non-SACK duplicate-ACK loss detector. Recovery encounters three refusals,
retains its queued range and leaves exactly five device submissions outstanding.
After release, the actual CQ continuation reaches `Cxn_::resumeTx()`, retries
recovery before fresh output, accepts it once and empties the recovery queue.
Fixture instrumentation requires that acceptance occur inside the completion
continuation; a timer-driven acceptance cannot satisfy this check. The independent
peer sees both the original and its exact retransmitted payload. The producer
submits no new bytes after setup. Reset/close/control-exhaustion cases still pass.
The current-build fixture rebuild has no warnings and source whitespace checks
pass. No production repair was needed for this recovery scenario.

An initial fixture tried to place a still-outstanding original directly in the
retransmit queue. That operation correctly refused: loss detection must retire
its outstanding-send index first. This incomplete setup was excluded from
acceptance and replaced with the real duplicate-ACK loss path above. The final
FIN ACK gate is covered by the follow-up below.


### R3 final FIN ACK under control-slot pressure

`r3-finalack.log` passes all 91 internal stack-driver assertions, including the
IPv4 and IPv6 final-ACK gates. A synthetic established connection uses the actual
`Cxn_::fin()` / `flushTCP()` / `sendTCP()` path and endpoint wire encoder to send
its local FIN while the AF_XDP sender is held. The earlier pressure fixture owns
one control slot; this FIN's kernel lease holds the other. The peer FIN+ACK is
delivered to the connection's Rx API, and the application retires EOF. The ACK
of the local FIN releases its transport reference, but kernel retirement still
prevents control allocation. Both cases observe one refused allocation, one
pending device submission and no graceful-close completion before sender release.

Actual CQ returns the slot and resumes the final ACK through `resumeTx()` exactly
once. The connection completes its existing graceful-retirement joins and owner
drains once, and Instance pending admission reaches zero. With the unrelated
control lease still held, exactly one control slot can be reallocated after the
final ACK retires. The independent packet socket observes the local FIN and final
ACK with correct sequence/ACK positions and independently checked checksums; the
IPv4 control frames also verify six zero padding bytes. No producer submission,
new peer packet or protocol timer drives the successful retry. No production
repair was needed for this scenario. The current Clang debug/ASan fixture build
has no warnings; source whitespace checks pass.

The synthetic connection explicitly initializes its receive window before FIN
input. Initial fixture setup omitted that initialization and was excluded from
acceptance. `fin()` itself invokes the packetizer synchronously; the fixture
observes the resulting accepted FIN instead of inferring its result from a
second empty flush. Failure cleanup now drains the connection before releasing
its timer owners.

Source review across `src`, `util`, `example`, `bench` and `interop` finds that
both native roles create original DATA, SYN DATA and new TLP references with
`fin=false`. `flushTCP()` creates FIN as a separate zero-length reference after
the DATA queue drains, and `nextTxRange()` follows the same separation. Recovery
clipping preserves or removes an existing FIN; its queue deduplicates references
without coalescing DATA with FIN. Thus the native packetizer does not currently
originate a FIN-bearing positive-length DATA reference. The generic reference API
and direct test inputs still support that combination; do not claim this source
observation as runtime coverage of arbitrary caller-constructed combinations.
The held-wire FIN profiles remain codec coverage, while these new gates exercise
the native separate-FIN and final-ACK lifecycle.


### R1 DPDK endpoint ownership and retirement matrix

`r1-dpdk.log` passes the full DPDK driver in the current Clang debug/ASan build,
including 33 assertions in the new `heldOwnership` subtest and the existing six
IPv4/IPv6 TCP-only, UDP-only and mixed application cycles. The fixture does not
start its forwarding wire until this subtest finishes. Instead, its independent
peer dequeues and holds the real ring-PMD mbuf, keeping the driver's reference
live while connection/endpoint output attempts run on the actual Tx owner.

Eight profiles combine IPv4/IPv6, TS/SACK options and FIN wire flags. Each first
submission uses the original registered producer source and a mbuf reference
count of two. Three subsequent attempts change ACK/window, timestamp/SACK values
and option length. Callback counters require that every attempt reach endpoint
encoding; pacing-only refusal cannot satisfy the test. Device readiness remains
false, every original frame byte remains identical, pending admission stays one
and the mbuf reference count stays two. An independent bytewise reference checks
TCP/IPv4 checksums and exact payload, sequence, ACK/window and encoded lengths.
At this initial matrix checkpoint FIN flags were codec inputs, as in the
original AF_XDP matrix. The follow-up below upgrades DPDK FIN profiles to genuine
retained DATA+FIN protocol references.

After the peer releases the PMD reference and actual completion retires, the
same native slot accepts recovery with ACK/window 500 and a changed option
length. Independent header/checksum/payload checks pass on that output. In the
ACK-before-device-retirement cases, the source's payload pointer becomes null
and its caller lease disappears while the driver still holds the slot. In the
opposite order, the caller lease and one in-use native slot remain until ACK.
After both events, slot lease bits are zero and the mempool in-use count drops
by exactly one.

The final profile additionally resets/drains connection and endpoint owners
while the acknowledged frame still has a live PMD lease. A fixture thread waits
for the actual Instance Closing state, verifies the complete frame unchanged
and releases that reference. Mux stop drains the submission, then restart reuses
the arena; the same slot/mempool retirement checks still pass. Existing
caller-held small-pool backing, later traffic and final port reuse also pass.
The default integration build completed without warnings; whitespace checks
pass. These are stock ring-PMD results, not physical NIC DMA or checksum-offload
acceptance. No production repair was needed for these DPDK cases.


### R1 retained DATA+FIN and AF_XDP ACK/CQ ordering

`r1-xdp-fin.log` passes 107 stack-driver assertions. Eight new retained-source
cases combine IPv4/IPv6, ACK-before-CQ/CQ-before-ACK and ordinary DATA/DATA+FIN.
These cases submit an actual eight-byte registered source through `sendTCP()`
and the real endpoint encoder. A FIN case passes a FIN-bearing `SentFrameRef`,
sets the connection's FIN intent, commits the source's FIN retention flag and
advances `txNext` to nine. It is not just a wire-header override. The native
packetizer's normal separate-FIN policy remains unchanged.

The sender stays gated while three more source submissions enter the endpoint
with changed ACK/window headers. Callback counts require all three to reach
encoding. The complete original wire frame stays identical and Instance pending
admission stays one. The other internal DATA slot is held so allocation identifies
this source's exact final return. If ACK comes first, source payload and caller
lease clear but kernel ownership prevents allocation. If CQ comes first, the
transport's caller lease prevents allocation until cumulative ACK. After both,
allocation returns the original canonical address once; a duplicate ACK creates
no extra return. The independent peer receives the exact payload with valid
TCP/IPv4 checksum and the expected FIN flag. Connection/endpoint owner drains
complete before references leave scope.

`r1-dpdk-fin.log` passes the full DPDK driver, including all 33 ownership assertions
and the six existing traffic cycles. FIN profiles now construct DATA+FIN retained
references before the first send; the endpoint no longer supplies the FIN flag
as an override. The reference retains FIN through actual send/recovery accounting
and cumulative ACK covers nine sequence positions. Both FIN and ordinary DATA
exercise each ACK/device-retirement order, across the two IP families and option
profiles. Full-frame refusal, callback entry, native reference count, same-slot
recovery, independently checked wire headers/checksums, final pool return and
held-PMD stop/restart still pass.

The default integration build completed without warnings, and source whitespace
checks pass. No production change was needed for these final ownership cases.
The former `ZpktChecksum` objects, dependency files and obsolete test executable
were unreferenced leftovers from the removed helper; they are archived under
`obsolete-checksum-build/` in the evidence directory. The rebuilt Zpkt library
exports no old `TCPChecksum` or `sendTCP` symbols.


### Requirement/evidence audit after R1 follow-up

This checkpoint separated functional repair evidence from measurements that
were then unfinished and unavailable configurations. Subsequent follow-ups
complete the available measurements; the final audit below supersedes this
checkpoint's execution status without treating unavailable coverage as passing.

| Requirement | Current evidence | Audit result |
| --- | --- | --- |
| R1 writable ownership before headers/checksum, first send/refusal/recovery, both families/options, DATA+FIN, ACK/device ordering and held stop | AF_XDP full-frame profiles, actual DATA/DATA+FIN source cases and final held-stop test; DPDK 33-assertion ownership matrix, both orders, genuine FIN recovery and held-stop/restart | Focused software-device functional gates pass. Broad native/kernel rerun recorded below. Physical NIC remains separate. |
| R2 temporary unacknowledged-range allocation removal, insertion/merge/partial ACK/FIN/SACK/fallback correctness | Current value insertion, named-heap deltas in `r2-telemetry.log` and prior full unit suite | Demonstrated repair and functional/heap evidence present. Broader O1 accounting is not implied. |
| R3 producer-idle DATA/control/recovery/final-ACK progress, bounded/coalesced continuation, cancellation and SYN refusal timer | Five native refusal/cancellation cases, two final-ACK gates, 130-waiter Runtime test and SYN allocation-refusal PTO test | Demonstrated gaps repaired; named functional gates pass. No timer polling or per-packet CQ callback added. |
| R4 four completion boundaries, callback replacement/reentry and native caller audit | Module README, scoped caller inspection, DataTest callback checks and Ztcp/Ztls application reruns | Evidence present for current callers; preserve active/pending reentry guards. |
| R5 software ownership/API, active offload cache, plain device send, disabled guarded Rx validation, software checksums/seeds and backend metadata | Current source/Makefiles/guidance; checksum unit fixtures; AF_XDP real registration/fallback and kernel-emulated wire path; DPDK flags/length tests | Implementation and available software-device checks pass. Physical offload and ARM execution remain unverified and explicitly unavailable here. |
| O1 producer stubs, retained/sent/outstanding/retransmit metadata, owner posts, refcount traffic and retained bytes | Writer/recovery heap accounting, persistent FIX metadata/owner counters, selected producer/source semantic reference updates and process cache profiles | Scoped first-use, steady and recovery costs are measured below. Cache misses are not attributed to individual metadata objects; the investigation supplies no basis for layout consolidation. |
| O2 checksum/batching profile, FIX/full segments/bursts/idle/recovery, fairness/control latency, actual hardware comparison | Current-build traversal probes, bridge-validated FIX/burst/idle/load/recovery traffic, full registered-original/kernel segment exchanges and owner-yield assertions | Available current-build measurements are recorded below. Optimized comparison and physical offload remain unverified; observed latency/progress does not establish a scheduling bound. |
| O3 original UDP headroom/descriptor/lease behavior, required copies and original-size limits | Current UDP path, AF_XDP/DPDK descriptor/lease fixtures, mixed UDP runs and README size-limit policy | Functional handoff/size-policy evidence and measured complete-frame loopback/fanout volumes are present; see the O3 follow-up below. Measurements distinguish refused-send work and failed allocations. |
| Execution/acceptance configuration and memory checks | Reused Clang debug/ASan x86-64/DPDK build, warnings/whitespace checks, full unit/native/kernel/backend/application/UDP records | Applicable current-build evidence present. Separate optimized and consistent non-ASan Memcheck configurations remain outside this execution scope. |

O3 source inspection also identifies Rx multicast fanout: beyond the first
matching destination, each successfully allocated additional receive frame copies
the full received frame length. Count that separately from the optional Tx
multicast loopback copy. Neither copy is the removed UDP producer-to-wire copy.
This was initially a source observation; the O3 follow-up below adds measured
complete-frame copy-volume checks.


Final R1 regression closure: `r1-final-native.log` passes all five native drivers
and 89 top-level tests on the final fixture binaries; `r1-final-kernel.log`
passes all 36 independent kernel-peer cases. Focused final binaries report
107 stack assertions (`r1-xdp-fin.log`) and 33 DPDK ownership assertions plus
all existing DPDK traffic/lifecycle checks (`r1-dpdk-fin.log`). The default
integration build (`r1-fin-build.log`) has no warnings. These close the available
software-device R1 correctness gates; they do not close the measurement or
unavailable-device items in the audit table.


### O3 measured UDP loopback and fanout copies

`o3-copy.log` records strengthened multicast fanout checks and the new
`ZutcpRuntimeTest::testLoopCopies`. `o3-copy-units.log` passes all 23 unit
programs / 329 top-level tests. The current-build default unit build has no
warnings, source whitespace checks pass and no production code changed.

The existing fourteen Rx fanout cases now compare the complete received frame
before callbacks mutate payload and count physically distinct copied backing.
A successful additional destination copies one complete frame: 60 bytes for
IPv4 or 66 bytes for IPv6 with the four-byte test payload. A single destination,
no destination or an unavailable recipient makes no copy; allocation exhaustion
records the attempted allocation and zero successful copies. Reentrant recipient
shutdown/readiness cases preserve the previously tested independent mutation
and ownership behavior. The reported copy counts now come from observed frame
addresses and full-frame equality, rather than the expected case classification.

Tx loopback measurements use a deterministic packet device and a counted ingress
pool. The device's submitted pointer must match producer headroom directly, and
the completion callback still sees the original payload. Every ingress return
compares the entire clone with a fixture-only capture of the submitted frame.
This also observes a clone freed without delivery after a refused send. Counter
deltas record allocation attempts, returned clones and copied bytes; fixture
capture/comparison work is excluded from the reported production copy volume.

| Tx case, four-byte payload | Ingress allocation attempts | Complete clones | IPv4 / IPv6 copied bytes | Loopback deliveries |
| --- | --- | --- | --- | --- |
| Unicast | 0 | 0 | 0 / 0 | 0 |
| Multicast, loopback disabled | 0 | 0 | 0 / 0 | 0 |
| Multicast, loopback enabled, accepted | 1 | 1 | 60 / 66 | 1 |
| Multicast, loopback enabled, synchronous refusal | 1 | 1 | 60 / 66 | 0 |
| Multicast, loopback enabled, ingress exhausted | 1 | 0 | 0 / 0 | 0 |

The refused-send row measures the current pre-submission cloning order: a full
clone is made and immediately discarded. It is measured work, not a successful
receive delivery or the removed producer-to-wire copy. No ordering optimization
or new backing-sharing scheme is included in this measurement change. For a
successful loopback/fanout delivery, separate mutable receive backing remains
required by the existing contract. These are exact copy volumes for the bounded
fixture cases, not CPU/latency measurements or a traffic-distribution benchmark.
The registered-original and size-limit policy remains documented in the module
README and covered by the earlier native allocator/adapter checks.


### O1 producer, metadata and first-use recovery accounting

`o1-metadata.log` records sixteen selected named heaps around the real registered
writer path in the existing stack driver. It passes all 107 functional assertions
with these diagnostics enabled. Snapshots separate first admission, three direct
refused replays of a still-outstanding source, and ACK/CQ/owner teardown. A second
series samples actual duplicate-ACK loss, queued refused recovery, CQ-driven
retry and connection drain. `o1-metadata-summary.json` aggregates the raw rows
and verifies request/return counts and byte totals balance for every measured
heap ID in all nine cases. The default integration build has no warnings.

Counts include cache plus heap application requests. Byte totals weight each
request by `HeapTelemetry::size`, the rounded heap object size. They exclude
allocator arena/RSS, ASan redzones, fixed connection/setup state outside the
snapshot, uninstrumented allocations and scheduler/refcount work. These results
are the Tx-owned internal writer's eight-byte originals, not all Zi adapter
producer types or an optimized allocation-latency measurement.

| First-admission component | Requests | Rounded requested bytes | State after admission |
| --- | --- | --- | --- |
| Actual `Zutcp.Data.Tx` producer stub | 1 | 192 | Already returned in this writer scenario |
| Retained `TxRanges` source node | 1 | 384 | Retains source identity/lease |
| Sent-packet node | 1 | 704 | Retains transmission identity |
| Outstanding-range node | 1 | 64 | Live index |
| Outstanding-flow node | 1 | 64 | Live index |
| Lazily created outstanding-flows owner | 1 | 192 | Connection-local container |
| FIN-only exact-index node and owner | 2 extra | 64 + 192 | Present for DATA+FIN |

Ordinary first admission makes six requests / 1,600 rounded bytes, with the
192-byte producer stub returned and 1,408 selected metadata bytes live. DATA+FIN
makes eight requests / 1,856 bytes, leaving 1,664 selected metadata bytes live.
The earlier `sizeof` figures (sent node 688, retained node 352) are object-layout
sizes; the heap rounds those requests to 704 and 384 bytes respectively.
Temporary unacknowledged-range, inline-range-array and indexed-fallback requests
remain zero in these bounded cases.

Three direct held-source refusals each request and return one 704-byte provisional
sent node; no new source or producer stub is allocated. Those ranges remain
covered by the original outstanding transmission, so they do not need another
range/flow index node. This differs from actual loss recovery after the old
outstanding index has been retired:

| Actual recovery phase | Requests / returns | Requested / returned bytes |
| --- | --- | --- |
| First original admission | 6 / 1 | 1,600 / 192 |
| Loss and three refused recovery attempts | 15 / 14 | 4,992 / 2,816 |
| Successful completion-driven retry | 3 / 1 | 832 / 64 |
| Final connection/owner teardown | 0 / 8 | 0 / 4,352 |

Loss recovery provisions one 2,048-byte retransmit-queue block, a 192-byte pending
hash owner and its initial 64-byte pending key. Each refused queued retry then
cycles a provisional sent node (704), range node (64), flow node (64) and pending
hash key (64): 896 rounded requested/returned bytes per attempt in this scenario.
The successful retry retains a new sent/range/flow record and removes the pending
key. At that point 4,352 selected metadata bytes remain, including both original
and recovery transmission identities and the empty queue/hash provisioning.
All are returned by the final sampled drain. This is evidence for keeping
transmission identities distinct, not justification for collapsing them.

The eight-byte application payload uses a 122-byte logical producer view,
including the 114-byte header reserve, over a pool with 1,514-byte capacity and
observed 2,048-byte adjacent-slot spacing. The raw slot remains unavailable until
both transport and device leases end; it returns before retained historical
metadata is destroyed. No additional producer stub or source slot is acquired
for the successful recovery. These figures distinguish payload, view capacity,
slot retention and metadata requests; they are not a count of bytes copied.

The subsequent persistent-connection measurements extend this accounting to
steady originals and owner publications; the final reference trace separates
selected objects' atomic updates from move bookkeeping. Cache profiles remain
process-wide rather than metadata-specific. No metadata layout, refcount protocol
or batching change is made from these counts alone.

### O1/O2 current-build persistent traffic and traversal probes

The benchmark now reports existing scheduler ring and named-heap counters after
owner stop. `Zutcp.Bench.Output` distinguishes the real application producer from
receive stubs without changing its allocation size, type or alignment. Reports
precede finalization and include setup, warmup and shutdown. They introduce no
new production hot-path counters. The benchmark rebuild and `--selftest` pass.

`profile-steady-order` runs matched kernel/native IPv4 order FIX, one connection,
pipeline one, 500 warmup plus 5,000 measured messages. `profile-steady-long`
extends native to 25,000 measured messages on the same persistent connection.
Application exactness and drains pass. The kernel row passes independent wire
analysis; the native/native endpoint rows return
`excluded_native_native_capture`, because AF_XDP can bypass that capture point.
The earlier wording incorrectly counted that exclusion as independent wire
acceptance. Bridge reruns below supersede those native wire claims. Native
software checksum selection is active; none of these private-veth runs exercises
physical checksum offload.

| Client counter | 5,500 originals | 25,500 originals | Difference per extra original |
| --- | ---: | ---: | ---: |
| Actual output producer, 128 rounded bytes | 5,500 | 25,500 | 1 |
| Retained source, 384 bytes | 5,500 | 25,500 | 1 |
| Sent node, 704 bytes | 5,501 | 25,501 | 1 |
| Outstanding range, 64 bytes | 5,500 | 25,500 | 1 |
| Outstanding flow, 64 bytes | 5,500 | 25,500 | 1 |
| Rx scheduler publications | 731 | 3,231 | 0.125 |
| Tx scheduler publications | 22,056 | 102,118 | 4.0031 |
| Sender scheduler publications | 5,505 | 25,505 | 1 |

All five message metadata/producer request counts have matching returns and zero
live entries after stop. The outstanding-flows owner is provisioned once per
connection in both runs, rather than once per message. The extra sent identity
is the final FIN. Actual registered Zi producers use a 128-byte stub here;
the earlier internal writer's `Zutcp.Data.Tx` stub is a different 192-byte type.
The steady selected producer/source/sent/range/flow requests total 1,344 rounded
bytes per original, excluding receive metadata, fixed owners and backing pools.
The fixture's short originals occupy one DATA segment each. Scheduler counters
count all published work, including ACK/credit/control work; they do not identify
individual callback types or count direct owner calls/polling. All queues drain
in these two order runs with equal publications/consumptions, zero pending and
zero full observations. Existing ring publication statistics use relaxed
load/store updates, not fetch-add, and can lose increments with concurrent
publishers. The pipeline run observes five fewer client Tx publications than
consumptions and four fewer on the server. Single-owner consumption counts and
actual pending state remain separate observations; no queue loss is inferred
from approximate publisher statistics and no lower-layer counter change is made.

`profile-counter-summary.json` preserves both endpoint roles' queue, heap and
hardware counters. `perf` runs with the existing debug/ASan closure, diagnostic
capture and DWARF sampling. The outer recorder wraps `perf stat`, which measures
the application and its threads rather than the collector. Native client whole
process counts are 2.464/10.004 billion cycles, 31.647/125.803 million L1 data
replacements, 12.929/48.890 million L2 request misses and 1.971/7.125 million
retired locked loads for the short/long order runs. Counters include startup,
warmup, shutdown, report/CSV and sanitizer work; they are not measured-interval
or metadata-only costs. Generic cache events read zero in a pilot; the explicit
L1/L2 events above produce positive counts and run without multiplexing.

The longer run has 594 user-cycle samples with none lost. Leading self samples
include scheduler work (11.42%), completion reconciliation (11.00%), device
retirement (9.36%), Rx queue service (8.30%) and Tx polling (6.51%); sanitizer
work is also substantial. `profile-atomic` repeats 10,500 total order messages
with nonprecise retired-locked-load sampling and passes application/drain checks;
its endpoint capture is also excluded. Samples cover scheduler, allocator,
sanitizer, pool and transport
code. This event includes all locked operations; skid and inlining prevent exact
per-object ref/deref counts. Precise sampling is unsupported by this PMU.
Debug ownership hooks also observe move-reference operations, so counting those
hooks as atomic increments would overstate traffic. These observations do not
justify changing refcounts or the sent-node layout.

`profile-pipeline` exercises market-data FIX with two connections, pipeline eight,
10,000 measured plus 500 warmup messages per connection. `profile-burst` exercises
IPv6 updates with two connections, pipeline/burst sixteen, nominal 1 ms spacing,
5,000 measured plus 512 warmup messages each. Both pass application/drain checks;
`profile-shapes-wire.json` excludes their native/native endpoint captures rather
than proving complete wire traffic. Each burst connection completes 345
bursts, including four late bursts, and all 5,512 requests/responses; queues
drain. This establishes progress for both connections, not a scheduler/control
latency bound or optimized throughput comparison.

`profile-recovery` uses the existing bridge fixture to drop the first real order
request, with one connection, pipeline sixteen, no warmup and 128 messages. Its
independent recovery/control analyzer passes loss evidence, actual delivered
retry, all FIX records and both FIN acknowledgments. The same profiler wrapper
preserves process counters and call stacks. This is a bounded recovery profile;
setup gating and sanitizer overhead prevent treating its elapsed time as an
ordinary first-send or production recovery-latency result.

A separate external `checksum-profile.cc` probe links the same ASan libraries
and calls the read-only `Instance::tcpChecksum` overload over one hot buffer.
Copy-only calls separately copy the same extent to a distinct buffer and verify
it. Compiler barriers preserve both traversals. Each operation runs two million
iterations pinned to CPU 0, with no concurrent benchmark. Raw operation logs and
hardware counters are `checksum-<length>-<operation>.{log,csv}`.

| TCP extent in bytes | Checksum ns/call | Copy-only ns/call |
| ---: | ---: | ---: |
| 178 | 31.13 | 27.91 |
| 204 | 34.79 | 24.99 |
| 256 | 23.90 | 25.46 |
| 1,460 | 57.45 | 39.21 |

The lower checksum time at 256 reflects the existing SIMD dispatch boundary;
no threshold is changed. This is one hot-buffer diagnostic including API,
pseudo-header and sanitizer overhead, not optimized wire throughput, cold-cache
cost, physical-offload benefit or evidence that ordinary TCP copies payload.
At that checkpoint, end-to-end full-segment, idle/control fairness and optimized
measurements remained separate gates. The next follow-up supplies the available
current-build workload measurements. Current configuration is preserved.

### O2 bridge capture correction and full-size/idle/control follow-up

The direct native/native diagnostic runs above passed application checks but
were excluded by the wire analyzer. A zero analyzer exit status alone did not
prove wire acceptance: its per-run status must also be inspected. Fresh
`profile-bridge-{idle,fairness,steady-order,steady-long,pipeline,burst,atomic}`
runs use the existing middle bridge and two directional captures. All eight
rows have `status=pass`, `capture_topology=bridge` and no analyzer errors in
`profile-bridge-wire.json` and `profile-bridge-atomic-wire.json`. These checks
decode TCP/IP checksums, complete FIX bytes/sequence, both FIN acknowledgments,
and zero capture drops independently of endpoint application results. The
native/native rows correctly retain `independent_kernel=false`: they provide
independent wire decoding, not a kernel peer or physical-NIC comparison.

The bridge steady-order runs reproduce the selected metadata requests and
balanced returns in the earlier table exactly. Client Rx publications are
732/3,232; Tx publications are 22,056/102,123; sender publications are
5,505/25,505 for 5,500/25,500 originals. Existing Tx publisher statistics under
pipeline concurrency again undercount consumptions (six on the client, five
on the server); all queues have zero pending and zero full observations.
`profile-bridge-counter-summary.json` records both roles, rather than silently
replacing the earlier direct-profile observations.

Bridge short/long client whole-process counts are 2.430/10.729 billion cycles,
32.721/136.390 million L1 replacements, 12.635/55.825 million L2 request misses
and 2.103/7.747 million locked loads. The longer user-cycle profile has 605
samples, none lost; self samples include reconciliation 11.20%, Tx polling
10.03%, scheduler work 9.20%, device retirement 8.20% and Rx queue service 7.72%.
The same process/sanitizer/setup scope and attribution limits apply as above.
Bridge burst connections finish all 5,512 originals in 345 bursts each, with
four and five late bursts respectively. No batching threshold is changed.

The idle profile uses four persistent connections, pipeline/burst one,
nominal 25 ms spacing, eight warmup and 64 measured requests per connection.
Captured request interarrival medians are about 25.25 ms; the warmup/measurement
phase transition deliberately starts immediately rather than sleeping on an
owner. Each connection completes every request and ordinary close. The load
profile uses four connections, pipeline 64, 500 warmup and 5,000 measured order
requests each. All four reach pipeline 64 and complete equal request counts.

| Bridge profile | Measured requests | Observed requests/s | Application RTT p50 / p99 / max, ms |
| --- | ---: | ---: | --- |
| IPv4 idle | 256 | 160.869 | 0.642 / 3.994 / 4.011 |
| IPv6 idle | 256 | 160.718 | 0.656 / 0.971 / 0.976 |
| IPv4 four-connection pipeline 64 | 20,000 | 58,013.062 | 4.020 / 7.706 / 8.845 |

These are single debug/ASan runs with capture/profiler overhead, not optimized
throughput or latency claims. Load-profile per-connection RTT medians span
4.017–4.022 ms; p99 spans 7.438–7.938 ms. Equal completions and comparable observed
distributions establish progress in this workload, not a worst-case fairness
guarantee or a heterogeneous priority policy.

`control-profile.py` separately decodes the bridge captures and requires all
four initiating SYN flows. `control-profile-summary.json` retains every control
interval and per-connection RTT/interarrival distribution. A FIN interval runs
from its first captured FIN to the next reverse ACK covering that FIN; it
includes peer processing, scheduling and bridge traversal. Each profile has
eight FIN intervals. IPv4/IPv6 idle FIN-ACK medians are 239.8/276.8 microseconds
and maxima 403.9/387.0 microseconds. Under load the median is 186.9 microseconds
and maximum 1,590.0 microseconds. Two load-profile intervals overlap captured
DATA on other flows, providing actual control-progress observations during
traffic. No synthetic ACK or timing cutoff substitutes for wire evidence.

`ZutcpRuntimeTest::testCompletionRetries` now queues ordinary Tx-owner work from
the first callback of each actual completion pass. In both passes it must run
after 64 retry callbacks and before the next batch, even when all 130 connections
refuse and re-enroll. `o2-marker.log` reports exactly `64,64`, with diagnostic
delays 7,940/6,945 ns in that run. Acceptance uses the ordering, not these elapsed
times. `o2-marker-build.log` has no warnings; `o2-marker-units.log` passes all
23 programs / 329 top-level tests with leak detection. No production path changes.

Full-size traffic uses the existing independent kernel-peer fixture, copied to
the external evidence directory with its source diff retained. The baseline
request is increased to 262,144 deterministic binary bytes; its echo adds six
bytes. Default-producer profiles in both roles/families demonstrate actual
980-byte native originals and 1,188-byte kernel segments, rather than claiming
full-sized native packets merely from the large application request.

`full-pool-pair.cc` is a separate application-only copy of `zutcppair.cc`, using
2,048-byte requested producer types and the existing maximum `maxPayload=1472`.
Its build reuses the current utility's complete Clang/ASan link command and
libraries; the repository utility, library configuration and short FIX corpus
are unchanged. The actual registered pool caps logical size at 1,514 bytes and
reserves 114 bytes of producer headroom, leaving 1,400 bytes for an original.
`profile-pool-v{4,6}-{client,server}` passes the existing full independent kernel
checker, exact binary echo, final ACKs and native application stop in all four
cases. Captures contain 187 full 1,400-byte native originals plus one tail per
direction; kernel peers send 1,448-byte IPv4 or 1,428-byte IPv6 payload segments
with timestamps, plus tails. This measures the actual full registered-original
boundary; it does not claim that the conservative producer reserve fills every
Ethernet MTU byte or introduce fallback segmentation.

`full-pool-histograms.json` records actual payload lengths. Whole native process
hardware counters and capture arrival envelopes are in `full-pool-counters.json`.
Native-direction DATA arrival spans are 4.911–5.169 ms for these roughly 256 KiB
transfers, about 50.7–53.4 million payload bytes/s over that capture span. The
separate whole-process task-clock observations are 104.43–128.09 ms and include
startup, peer waits, echo, teardown and sanitizers. Neither scope is relabeled
application measurement-interval throughput. Intermediate 1,412-byte-cap profiles
also remain in the evidence directory, with actual 1,376-byte native originals;
they are not substituted for the full-pool results.

Available current-build O2 workload, traversal, control and bounded-yield
observations are now present. Separate optimized measurement, physical native
offload comparison and ARM execution remain unverified. Preserve the existing
64-packet/connection bounds and checksum dispatch thresholds; these diagnostic
profiles do not justify a production optimization.

### O1 semantic reference-update follow-up

The hardware locked-load event above includes allocator, scheduler and sanitizer
operations; it cannot count individual objects' references. A separate diagnostic
uses the existing `ZmObject_DEBUG` hooks on selected producer/source objects.
External copies of the stack driver and FIX benchmark enable each selected
object's debug flag and define hooks that record object, caller image and return
address. No library, repository test source or production hook protocol changes.
The copies replace debug backtrace-tree bookkeeping with event logging; they do
not alter the subsequent refcount update or add a `ZmRef` to track an object.
Debug logging and its allocations/locks are excluded from performance claims.

`reftrace-analyze.py` and `reftrace-producers.py` resolve every hook caller through
the exact executable/library's DWARF and inspect the corresponding header source
line. All observed sites classify as an ordinary `ref`/`deref` update or one half
of `mvref`. Each move emits two debug hooks but changes no reference count.
Representative disassembly in `reftrace-representative-assembly.txt` also shows
the atomic paths rejoining actual `lock incl`/`lock decl` instructions, while
move hooks remain a separate pair. The analyzers reject unknown locations,
unpaired moves, missing selected cases and unbalanced final counts after adding
the recorded activation baseline.

`reftrace-real-producer` runs the actual Zi application with one persistent
connection, pipeline one, 500 warmup and 5,000 measured order messages, in both
kernel/kernel and native/native configurations. Only sequence 1 and sequence 501
are selected in each endpoint process. Thus first and steady producers traverse
ordinary allocation, Zi queueing/completion and native admission, rather than
the private writer's direct protocol entry. All eight selected producer lifetimes
finish, and both bridge rows have wire-analyzer `status=pass` in
`reftrace-real-wire.json` with checksums, exact bytes, sequence and final ACKs.

| Actual Zi producer, after activation at refcount 1 | Atomic increments | Atomic decrements | Move pairs |
| --- | ---: | ---: | ---: |
| Kernel, first or steady, either endpoint | 3 | 4 | 15 |
| Native, first or steady, either endpoint | 5 | 6 | 20 |

`reftrace-producer-summary.json` records every selected lifetime, and
`reftrace-producer-sites.json` retains all 50 classified call sites. These
observations are for the FIX benchmark's current producer type and dispatch
shape. They exclude reference initialization before activation, receive objects,
connection/owner references, direct atomic operations outside the debug hooks
and other adapters. The baseline plus increments equals decrements for every
selected producer; moves must not be added to those atomic totals.

The stack copy additionally selects the internal writer's eight-byte producer
and retained source in all eight IPv4/IPv6 × ACK/CQ-order × DATA/DATA+FIN cases.
Producer activation occurs with count 1 before enqueue. Source activation occurs
with count 2 immediately after the first `txRange()` query, before encoding.
The query and construction operations before that point are deliberately outside
the trace, not inferred to be free. Each of the eight cases has identical counts:

| Selected object/phase after activation | Atomic increments | Atomic decrements | Move pairs |
| --- | ---: | ---: | ---: |
| Internal producer through first admission | 0 | 1 | 8 |
| Retained source through first admission | 9 | 9 | 7 |
| Source, three held-device refused replays | 12 | 12 | 9 |
| Source, ACK/CQ and final history teardown | 1 | 3 | 2 |

Thus each held-source refusal adds four increments/decrements and three moves in
this fixture. These are real source-node updates, not a per-packet reference on
Instance/provider ownership. The producer is already retired at first admission;
ACK and device retirement independently release the raw backing as established
by the existing ownership assertions. Extra source metadata references can
survive that raw-slot release without retaining the packet lease.

`reftrace-recovery` extends the same trace to the existing duplicate-ACK loss
fixture, including its three queued refusals, actual completion-driven accepted
retry and final drain. The selected producer again has zero increments, one
decrement and eight move pairs after activation. The source observations are:

| Actual recovery source phase | Atomic increments | Atomic decrements | Move pairs |
| --- | ---: | ---: | ---: |
| First admission after activation at count 2 | 10 | 10 | 5 |
| Loss plus three refused recovery attempts | 17 | 16 | 16 |
| Successful completion-driven retry | 4 | 4 | 5 |
| Final teardown | 0 | 3 | 0 |

The extra outstanding reference after loss belongs to the retained recovery
state; all three final references retire during drain. This is the private
protocol/pressure fixture, not a claim that its synthetic duplicate ACKs came
from an independent kernel peer. The raw-slot and recovery progress checks
remain mandatory alongside these counters.

`reftrace-recovery.log` passes all 107 stack assertions with leak detection;
the external builds have no warnings. `reftrace-recovery-analysis.log` verifies
72 classified sites, 18 selected objects, paired move hooks and final
baseline-adjusted balance. Raw sources, diffs, build commands and analyzers are
retained in the external evidence directory. These traces extend the measured
reference traffic beyond aggregate PMU counts, while preserving the distinction
between the internal 192-byte writer producer and the actual native Zi
128-byte benchmark producer. Cache attribution remains inconclusive, so no
sent-node consolidation, ownership change or batching experiment is applied.

## Final requirement audit — current configuration

The final audit re-read the live sources and inspected the actual result logs,
per-run analyzer status and available interfaces. `final-audit.json` records
source-contract checks, verified result logs and SHA-256 hashes of the current
Zutcp/Zpkt sources and shared libraries. Default `make -j8` builds of Zpkt source,
Zutcp source and integration targets report nothing to rebuild; their logs are
`final-audit-build.log` and `final-audit-itest-build.log`. The production source
timestamps precede the accepted regression records. Source whitespace checks
pass. No unrelated edits are reverted, no clean/reconfiguration is performed,
and generated evidence remains outside the worktree.

| Required result | Inspected evidence and disposition |
| --- | --- |
| R1 guard precedes retained header/checksum writes; refused attempts preserve bytes, leases and recovery | Current `Endpoint_::send_()` guard precedes `writeTCP`; eight AF_XDP and eight DPDK held-frame profiles, real DATA/DATA+FIN retirement cases, both ACK/CQ orders, held stop/restart and independent peer checks pass. No reservation protocol, copy, per-packet owner reference or new thread added. |
| R2 removes the temporary range allocation without changing range semantics | Current `recordTxUnackd()` inserts `TxUnackdRange` by value. Range/SACK/partial-ACK/FIN/fallback tests and named-heap snapshots pass; temporary-range requests remain zero in the measured paths. |
| R3 resumes eligible idle DATA/control/recovery after real capacity returns, with bounded cancellation-safe work | Live finite-budget/coalesced queue, generation checks and reset/teardown cancellation inspected. Native first-DATA/control/recovery/final-ACK gates, SYN PTO refusal check, 130 waiters and the ordinary-work marker between 64-callback batches pass. |
| R4 completion contract and callers | Four boundaries, metadata detachment and UDP descriptor preservation are documented. Actual Zi/Ztcp/Ztls callers and callback reentry checks show no demonstrated remaining violation; application drivers pass. |
| R5.1 software checksum API/implementation belongs to Zutcp | Both static `Instance::tcpChecksum` overloads, scalar/SIMD paths, pseudo-header seed and bounded frame parsing are in Zutcp; tests cover validation, IPv4/IPv6, odd/full lengths, options, padding and stale fields without payload staging. |
| R5.2 active native offload discovery/enablement | Zpkt's virtual query is implemented by both backends, guarded by readiness. DPDK enables capability with configuration fallback; AF_XDP requires native zero-copy, successfully registered metadata and advertised XSK checksum support. Registration fallback/capability tests pass; physical completion remains unverified. |
| R5.3 cache at each start before Zutcp becomes ready | Live startup assigns `m_tcpChksumOffload` after device activation and before `m_ioState = Up`. The restart/capability fixture verifies refresh across three starts. |
| R5.4 every native TCP submission uses software finalization or seed preparation as selected | Endpoint/control output converges on `submitPacket`, using cached state. Unit, native and kernel-peer matrices cover handshake, DATA, ACK, FIN, reset, persist and changed recovery headers. Native metadata/seed tests and kernel-emulated wire checks cover the available active-metadata path; this does not prove physical-NIC offload. |
| R5.5 plain device `send()`; fresh native metadata and unchanged refusal/retirement | No `sendTCP` or software `TCPChecksum` implementation remains in Zpkt source or exported symbols. Refusal rollback, native metadata reset/reuse and stop/restart checks pass on available backends. |
| R5.6 Rx software validation stays disabled behind cached-state guard | The current Instance receive block is exactly under `#if 0` and `if (!m_tcpChksumOffload)`; free `readTCP` remains a parser. |
| R5.7 retained readiness before preparation | Current endpoint guard plus full-frame refusal tests establish the same Tx-owner boundary before header encoding, software checksum or seed preparation. |
| R5.8 tests/build/guidance move with ownership | Current source/test Makefiles, module guidance, interface and README entries point to Zutcp checksums and Zpkt native capability/metadata coverage. Obsolete Zpkt checksum build outputs are archived outside the worktree. |
| O1 measured accounting before any layout experiment | First-use/steady/recovery heap counts, rounded sizes and retained bytes, owner publications/consumptions, semantic producer/source reference updates and process cache profiles are recorded. Metadata-specific cache attribution is inconclusive; no consolidation or ownership optimization is applied. |
| O2 checksum, workload, fairness and control observations | Separate checksum/copy probes, full registered-original/kernel segments, FIX pipeline/burst/idle/load/recovery, per-connection RTT and control ACK intervals, and bounded owner-yield assertions are present. All final bridge rows have actual `status=pass`; endpoint-capture exclusions are explicitly corrected. No optimized speedup or physical-offload comparison is asserted. |
| O3 necessary copies and size policy | Full-frame Rx fanout and Tx multicast-loopback copy volumes are measured, including refusal/allocation-failure cases. UDP producer-to-wire copy remains absent; descriptor/lease tests and original-size/headroom policy are documented. |

Accepted regression records inspected in this audit include 7 Zpkt unit programs
/ 22 top-level tests, AF_XDP packet/filter/wake coverage, the lower DPDK suite,
23 Zutcp unit programs / 329 top-level tests, all five native drivers / 89
top-level tests, 36 independent kernel-peer cases, the enabled Zutcp DPDK driver
with its 33 ownership assertions, and 2 Ztcp/Ztls application drivers / 8 tests.
Focused stack traces pass all 107 internal assertions. These records establish
their stated software-device scope, not all possible devices or platforms.

The older UDP runner logs were empty on successful exit. To make that evidence
independently reviewable, the final audit reruns IPv4 and IPv6 mixed TCP/UDP
fixtures with explicit ASan/leak options. Both return zero;
`final-audit-udp-status.json` records the exit codes alongside the logs. No
functional test is inferred to have passed merely from an empty output file.

`final-device-inventory.json` confirms x86-64 and one physical interface,
`enp39s0`, which carries the default route. There is no separate provisioned NIC
for a physical offload comparison. Veth/ring-PMD and kernel-software metadata
fixtures do not establish NIC DMA/checksum correctness. ARM is not executed.
Separate optimized and non-ASan Memcheck configurations are excluded by the
explicit current-configuration-only execution rule. These are the recorded
unavailable/out-of-scope checks required by the plan, not silently accepted
coverage; no physical device is repurposed and no build configuration is mixed.

All work executable within the authorized current-configuration scope is
finished. No further repair or layout/batching change is justified by the
measured evidence. Future physical-offload or optimized claims require their
own provisioned-device/consistent-build validation; the current record makes
neither claim.
