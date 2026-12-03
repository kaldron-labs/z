# Zutcp receive-path repairs

## Scope and evidence

R1-R7 below are implemented. O1 was prototyped and measured, then excluded because
the queued case did not justify its larger metadata. O2 retains the consumer's
existing contiguous-frame contract. The implementation record at the end gives
validation, measurements and limitations; earlier rebuild results are not used
as evidence for these changes.

The primary path is Ethernet ingress through AF_XDP or DPDK, Zutcp TCP
validation/reassembly, the Zi receive context, and Ztcp/Ztls application input.
UDP and the direct `Cxn_::process(Reader &)` branch are included where their
ownership or copying differs. With no mx plugin, kernel sockets replace Zpkt
and Zutcp; the upper Zi/Ztcp/Ztls framing facilities remain relevant.

Source anchors:

- [Zutcp dispatch and receive scheduling](zutcp/src/Zutcp.cc):
  `Instance::received()`, `rxProgress()`, `recv()`.
- [TCP admission, reassembly and delivery](zutcp/src/ZutcpCxn.hh):
  `receiveSegment()`, `receiveDataFrame_()`, `queueRxSlices()`, `recvMx()`.
- [Slice backing and range helpers](zutcp/src/ZutcpPQueue.hh):
  `RxSliceAllocator`, `DataRx::attach()`, `rxNovelSpans()`.
- [Ingress retention](zutcp/src/Zutcp.hh): `Instance::retainRx()`.
- [UDP dispatch](zutcp/src/ZutcpUDP.cc): `receivedUDP()`, `UdpCxn::receive()`.
- [AF_XDP receive](zpkt/src/Zpkt.cc): `consumeRx()`.
- [DPDK receive](zpkt/src/ZpktDpdkInstance.cc): `receive()`, `rx()`.
- [Stream extraction and gathering](zi/src/ZiRxStream.hh).

## Current costs and invariants

An ordinary, single-range TCP packet delivered through the plugin involves an
original-packet `IOBufStub`, an `RxMsg`/`DataRx` slice node, and an upper layer's
prepared typed Rx stub. These are three descriptor allocations over steady-state
reception, generally serviced by recycling heaps. They are not three payload
allocations. Physical ingress backing is provisioned separately.

The unique registered-packet path transfers backing into the typed stub without
copying payload. Shared backing falls back to allocation and copying. An already
backed receive context appends incoming data and may grow/copy existing bytes.
Upper-layer frame gathering and TLS plaintext allocation add their own costs.

Every repair must preserve:

- Rx ownership of routing, reassembly, reader state and receive-context mutation;
  Tx ownership of outgoing ACK/window work, reached through existing handoffs.
- TCP validation, duplicate/overlap handling, cumulative ACK/SACK behavior,
  generation checks, final-size checks and EOF/half-close behavior.
- Publication of accepted receive state before an application callback can
  enqueue a response.
- Typed receive metadata and its original allocator. Do not replace an
  application's descriptor with an incompatible internal node.
- Exactly one return of each physical allocation through its original pool;
  slice aliases and buffers retained by the application remain valid.
- The documented per-connection retention list and its bound. Do not remove it,
  introduce another backing reference count, or add a global slot ledger.
- Safe callback completion/replacement and reentrant receive arming. Do not
  remove `m_mxRxActive`/`m_mxRxPending` without proving their work unnecessary.
- Receive credit retirement on delivery as currently defined, independently of
  final physical-buffer release. Changing that policy is outside this plan.

## Directly justified repairs

### R1. Queue one quantum continuation per receive turn

**Priority:** first. **Owner:** Zutcp `Instance::rxProgress()`.

`rxProgress()` currently wakes XDP and posts another `rx()` whenever
`++m_rxPackets >= mx()->rxQuantum()`. DPDK's `receive(true)` processes its whole
32-packet burst before `rx()` checks the wake request again. Consequently, after
crossing the quantum, each remaining packet can post another continuation.
AF_XDP checks the wake condition between descriptors and usually hides this cost.

Repair the threshold to enroll a continuation only on the first crossing in a
turn. Use the existing counter, reset by `Instance::rx()`, rather than adding a
second pending flag or a scheduling object. `ZiMultiplex::start__()` already rejects
a zero receive quantum before device service; retain that contract. Process and
release every already-dequeued DPDK mbuf.

**Expected improvement:** remove redundant queued callbacks, wake requests and
empty receive turns. This is a demonstrated source-level scheduling issue;
latency improvement has not been measured.

**Validation:** burst delivery with quantum 1, 7, 32, 33 and above one burst;
threshold crossings in the middle of later bursts; exactly one quantum-driven
continuation per turn; complete packet delivery, scheduler fairness and stop/wake
progress. Exercise actual DPDK as well as AF_XDP.

### R2. Remove the test-only retention-refusal mode from production admission

**Priority:** first batch. **Owners:** `Instance::retainRx()`,
`receiveDataFrame_()`, `queueRxSlices()` and their fixtures.

Production `Instance::retainRx()` always returns true: it adds the packet to the
bounded retention list and evicts old list references. Nevertheless, the receive
path supports a false result, a `refused` output parameter, rejection of
out-of-order ranges, and a forced heap copy for contiguous ranges. The forced
copy uses `ensure(length + 1)` solely to escape packet-backed storage.

The false-return mode is exercised by fixture overrides in `ZutcpDataTest` and
`ZutcpRxAdmissionTest`; it is not the native instance's pressure policy.

Make retention express its real production contract, then remove that refusal
branch, the forced-copy flag and the corresponding output-parameter plumbing.
Update `receiveSegment()` and direct callers together. Preserve genuine TCP
validation failures, normal ACK processing and actual pool-exhaustion behavior.

Replace synthetic retention-refusal scenarios with coverage of the real
contracts: bounded retention eviction, independent connection limits, application
aliases surviving eviction, actual pool pressure, and eventual slot return.
Do not merely delete those assertions or add a replacement production mode for
the tests. Keep independent ACK-retirement coverage on a real discard or duplicate
case where appropriate.

**Expected improvement:** one admission contract, fewer branches and parameters,
and removal of a payload-copy path that cannot run under the production owner.
This does not remove the legitimate shared-backing copy in `DataRx::attach()`.

### R3. Delete empty diagnostics and the unused copying helper

**Priority:** first batch. **Owner:** Zutcp source and tests.

`BufDiag` is empty; `Diag::add(const BufDiag &)` does nothing. Its pointer is
threaded through `receiveDataFrame()`, `processFrame()`, `receiveDataFrame_()` and
`queueRxSlices()` without being used. Remove the type, no-op overload, parameters
and fixture calls together. Preserve working transport/path diagnostics.

`queueRxSpans()` has no callers in the repository-wide tracked-source search.
It allocates/copies ranges through a separate callback interface, whereas the
live path uses packet-backed `queueRxSlices()`. Delete the unused helper rather
than consolidating the live path onto its copying behavior.

**Expected improvement:** a smaller receive interface and one live slice-building
path. Do not claim a measured packet-rate benefit from deleting unused code.

**Validation:** compile every Zutcp source directory and dependent test fixtures;
run the existing diagnostics and receive suites. Additional tests that merely
check deletion of parameters or unused functions are unnecessary.

### R4. Avoid unnecessary span allocation and a separate reduction pass

**Priority:** second batch. **Owners:** `receiveDataFrame_()`, `newRxSpans()` and
`rxNovelSpans()`.

The ordinary in-order path already uses a single stack span. Preserve it.
The general path reserves scratch for `m_rxQueue.count_() + 1` spans even for
FIN-only input, then performs separate span enumeration, byte summation through
`rxSpanBytes()`, and slice construction.

After the existing validation/final-size checks, pass an empty span set directly
to the existing acceptance logic for zero-payload input. Similarly, fully
consumed duplicate data without FIN can avoid allocating a span workspace once
the same acceptance semantics are established. Do not skip receive-state, credit,
ACK or FIN processing by returning early from the whole operation.

Accumulate novel-byte length while enumerating gaps and return it alongside the
enumeration result. Remove the subsequent `rxSpanBytes()` traversal. Keep the
spans until all admission checks have completed: enqueueing slices while walking
the same mutable gap index would change iterator and transaction semantics.

Keep the scan that establishes the contiguous accepted frontier until the queue
can supply an equivalent authoritative result. Accepted TCP bytes and bytes
already published to the reader are distinct positions.

**Validation:** FIN-only with pending ranges, duplicates, partial overlaps,
multiple novel islands, gap closure, receive-window boundaries and invalid final
size. Verify admitted-byte counts, reader order, ACK/SACK and original-packet
lifetime. Measure reordered traffic separately from the ordinary in-order path.

### R5. Use direct head removal for whole-slice delivery

**Priority:** second batch. **Owners:** Zi `RxStream` and Zutcp `recvMx()`.

`recvMx()` reads the head span, then calls the generic frame-oriented
`m_rx.extract()` with a callback selecting exactly that span and an allocator
callback that always returns null. No frame recognition, split or gathering is
wanted; the complete head node is being removed.

Add the smallest queue-head transfer operation to the owning stream facility,
maintaining its readable-byte count and returning the existing node without a
new reference layer or payload allocation. Use that operation in `recvMx()`.
Keep normal `extract()`/`extractShared()` for real framing callers. Do not expose
the underlying queue for callers to manipulate independently of stream accounting.

**Expected improvement:** remove generic frame scanning, null allocation plumbing
and redundant head inspection from the plugin bridge. Measure generated code or
cycles before claiming a latency gain; compiler inlining may already remove
some of this machinery.

**Validation:** empty reader, partial prior advancement, several queued nodes,
unchanged descriptor identity, exact readable length and source lifetime.
Exercise Zi's kernel-backed consumers too. This changes Zi and requires its
foundation tests and affected kernel-backed consumer validation before dependent
checks.

### R6. Consolidate registered-backing transfer into one ownership operation

**Priority:** second batch. **Owners:** `recvMx()`, `DataRx::attach()`.

The caller checks packet registration/builtin status and both reference counts
before removing the retention-list reference. `attach()` checks substantially the
same conditions again, with the packet count now reduced from two to one.
Knowledge of the same lease transition is split between the two functions.

Give one owner operation responsibility for checking eligibility, conditionally
unlinking the retention reference, transferring backing, and clearing the old
descriptors. Preserve support for direct fixtures where the packet is already
uniquely owned without a retention-list reference. Keep copying as the explicit
fallback for shared or non-transferable storage.

The implementation must distinguish a retention reference from arbitrary aliases;
reference-count equality alone must not authorize removing an unrelated list
node. Do not add a global membership index, another backing counter, allocator
lookup, or a callback-based completion protocol.

**Expected improvement:** one place to reason about lease transfer, with fewer
repeated eligibility checks. Preserve the ability to replace a slice's backing
with heap storage and release its packet reference immediately.

**Validation:** unique registered, shared packet, shared slice, unregistered and
builtin input; custom typed destination; clipping; retained aliases; growth;
reentrant callback completion/replacement; stop/restart and teardown. Assert
payload addresses, allocator identity and exactly-once physical return.

### R7. Avoid needless UDP multicast snapshot allocation and packet copies

**Priority:** second batch. **Owner:** `receivedUDP()`, `UdpCxn::receive()`.

Multicast always builds a dynamic `ZtArray<ZmRef<UdpCxn>>` snapshot, including
the zero/one-recipient cases. For additional recipients it allocates and copies
a whole frame before `receive()` checks whether that endpoint has an armed,
compatible empty receive stub.

Keep a local handle for the first match and create the array only when a second
match is found. Preserve the complete recipient snapshot before invoking any
application callback and retain its endpoint references: callbacks may unbind or
close other recipients.

Before allocating a duplicate frame, determine whether the recipient can receive
it using the same authoritative eligibility operation as delivery. Check at the
point of delivery, since an earlier recipient's callback may have changed the
later endpoint. Do not replace this with a stale readiness snapshot.

Preserve one independent allocation per simultaneously delivered recipient,
mutable payload semantics, pool-exhaustion behavior, endpoint ordering and the
existing raw-packet fallback. Sharing a single writable packet across callbacks
is not an equivalent optimization.

**Validation:** zero, one and multiple multicast recipients; armed and unarmed
contexts; callback-induced unbind/close/rearm; mutable independent payloads;
copy-pool exhaustion; IPv4/IPv6 and mixed TCP/UDP service. Count snapshot
allocations and full-frame copies.

## Larger optimizations requiring measurement first

### O1. Bypass temporary slice metadata for immediately deliverable input

The common plugin case constructs a packet wrapper and slice node, moves the
slice through the reader, then transfers its backing into a third, typed
descriptor. A carefully bounded immediate-delivery path might avoid the slice
allocation and reader hop.

Investigate only after R1-R7 establish a smaller common implementation. Eligibility
must include an established/ready connection, validated novel contiguous bytes,
no earlier reader or reassembly data, an armed empty typed stub, transferable
backing and no active/reentrant receive delivery. Early data, gaps, aliases,
unarmed readers and ambiguous ownership take the existing path.

Reuse the same admission, frontier/credit update, ACK-publication and delivery
operations as the queued path. Do not write a second TCP state machine or invoke
the application before committed receive state is visible. Preserve the documented
retention policy and typed allocator contract.

Reject the optimization if it requires another backing owner/counter, broad
callback changes or duplicated protocol logic. Accept it only with demonstrated
fewer descriptor allocations and improved latency under the same workload,
including the cost of its eligibility branches.

### O2. Reduce application frame gathering at the actual consumer boundary

Both kernel and plugin input can reach `Zi::RxStream::consume()` with a frame
spread across nodes; its contiguous callback requires scratch allocation and
gathering. `extract()` can copy a frame/remainder; `extractShared()` and `each()`
already provide alternatives for consumers whose contracts permit views/spans.

Identify actual high-volume consumers and their need for contiguous mutable
storage. Use existing facilities where the parser can consume spans or authorized
shared views. Keep gathering where the API requires a contiguous frame. Do not
silently turn one frame callback into several callbacks or lose atomic framing.
Retain aliases only for their required lifetime; measure pool pressure as well as
copy savings.

TLS authenticated plaintext allocation is a separate security/lifetime contract.
Do not fold this optimization into in-place TLS decryption or expose provisional
plaintext. Kernel socket copies and AF_XDP/DPDK device-mode copies are also outside
these receive-bridge repairs.

## Implementation and validation order

1. Establish a fresh source/build baseline when implementation is requested.
   Record configuration and source hashes; the paused rebuild's earlier results
   do not validate future changes.
2. Implement R1-R3 together, then validate actual native pressure and callback
   lifetime behavior before simplifying the remaining data path.
3. Implement R4, then the Zi head-transfer primitive and R5/R6, with foundation
   checks before freezing Zi. Keep protocol acceptance changes out of the
   mechanical ownership-transfer commit.
4. Implement R7 independently. Investigate O1/O2 only with baseline allocation,
   copy and latency evidence.
5. Batch rebuilds through a single eight-slot make jobserver, reuse the current
   build configuration, and build libraries before their dependent directories.
   Do not run builds as part of writing this plan.

Required behavior coverage includes registered-pointer identity and exact pool
return, independent per-connection retention, held aliases, ordered and reordered
traffic, overlaps/duplicates, fragmented/coalesced upper frames, receive-context
replacement and rearming, callback-triggered disconnect, FIN/EOF, teardown and
restart. Reuse and extend existing tests around these contracts; do not add tests
which merely repeat an implementation helper's branches.

Run Zutcp unit tests, the documented AF_XDP and enabled DPDK integration drivers,
Ztcp/Ztls application drivers, the four IPv4/IPv6 UDP/mixed combinations, and the
independent kernel interoperability suite. Zi changes also require its unit
suite and affected kernel-backed consumers. Compare matched kernel, AF_XDP and
DPDK FIX workloads in the same configuration.

Measure descriptor allocations/returns, copied payload bytes, scheduled receive
continuations, occupied ingress slots, callback counts and latency distribution.
Keep temporary measurement instrumentation outside production hot paths or
compiled out. Report actual device mode and sanitizer configuration. A reduction
in descriptors or callbacks is evidence of less work, not proof of a particular
latency improvement.

Use ASan for lifetime checks and Valgrind where supported. The previous run's
current ASan binary could not start under traced Valgrind because its shadow
mapping overlapped; preserve that limitation rather than claiming a Memcheck pass
or silently changing configurations. Keep test/crash residue outside the worktree
and clean each phase's owned temporary files and private network fixtures.

## Implementation record (2026-11-21)

### Accepted changes

| Repair | Result |
| --- | --- |
| R1 | `rxProgress()` schedules only when the existing packet counter equals the configured quantum. No pending flag was added. Zero is rejected by Zi before device service. |
| R2 | `retainRx()` returns `void`; admission no longer carries refusal outputs or a forced-copy mode. Fixtures use the real bounded retention list. |
| R3 | Removed empty `BufDiag`, its no-op aggregation overload, and unused `queueRxSpans()`. |
| R4 | Empty FIN and fully consumed duplicate ranges avoid span scratch. Gap traversal returns novel-byte totals directly; the contiguous-frontier scan remains. |
| R5 | Added `RxStream::shift()` and used it to detach a complete reader head directly into the existing typed Rx stub. Backed destination buffers retain append/copy behavior. |
| R6 | `DataRx::attach()` owns eligibility, safe retention unlinking, backing transfer and fallback copying. Head/tail membership checks cover the common case; older reordered packets use a bounded membership check. |
| R7 | Multicast holds the first recipient locally, allocates a snapshot only for additional recipients, and checks current receive eligibility before copying. All matches are retained before callbacks. |

No second backing counter, global membership index, dispatch mode, or application
callback contract was introduced. The retention limit, TCP acceptance rules,
ACK publication order, typed metadata and original allocator remain authoritative.
Unrelated concurrent Tx changes and other modules' work were preserved.

### Optional optimization decisions

**O1: excluded after measurement.** An external prototype made an ingress
`RxMsg` carry its first immediately deliverable range through the existing reader.
It preserved the single intrusive reference count and separate retention/reader
hooks, and did not introduce another TCP state machine or early callback.

A focused CPU-pinned receive benchmark used 100,000 19-byte records per trial,
21 trials per variant, alternating groups of baseline/prototype runs under the
current Clang ASan `-O1` configuration:

| Scenario | Baseline median ns/record | Prototype median ns/record | Descriptors/record |
| --- | ---: | ---: | --- |
| Armed, immediately deliverable | 3274.7 | 2891.6 | 3 → 2 |
| Queued before receive arming | 3354.1 | 3427.8 | 3 → 3 |

Immediate delivery improved by 11.7% in this focused workload. The queued median
was 2.2% higher, and its original descriptor grew from 72 to 200 bytes while still
requiring a separate slice. That tradeoff did not justify adopting O1. All
prototype changes to production code and its dependent tests were removed;
prototype sources, binaries and raw measurements remain outside the repository.
These measurements are not release-build or end-to-end wire-latency claims.

**O2: existing facilities already cover the authorized FIX paths.**
`Zfix::RxFramer::next_0()` uses `each()` to append remaining fragments directly
into its final prefix buffer, selects `extractShared()` when a slice allocator
is supplied, and rebases validated `FrameView` offsets after extraction. Its
remaining frame/session callbacks require one contiguous owned frame. Removing
that gathering would change their contract, so no parser rewrite was made.

### Validation and evidence

Evidence directory: `/home/ubuntu/zutcp-rx-repairs-20261121`.
Configuration remained Clang, GNU C++2b, ASan/LSan, `-O1`, `/usr`, DPDK enabled.
Builds shared one eight-slot GNU make jobserver. No reconfiguration or clean build
was performed.

- Zi: 22 executables, 158 tests passed, including direct head removal after a
  partial advance and stream length/lifetime checks.
- Ztcp: 3 executables, 7 tests passed. There is no `ztcp/itest` directory;
  kernel-backed application coverage also comes from Ztls and the FIX matrix.
- Ztls: 21 unit executables, 124 tests, plus 3 integration executables and
  15 tests passed.
- Zutcp: 22 unit executables, 322 tests passed with R1-R7. New tests exercise
  burst quanta 0/1/7/32/33/64/65; exact packet delivery; real retention and window
  rejection; duplicate-range ACK progress; transfer from the head, tail and
  middle of the correct retention list; foreign-list/shared fallback; and
  exactly-once backing return.
- Multicast: IPv4 and IPv6 cases cover zero/one/two recipients, independent
  writable payloads, unarmed endpoints, callback-induced disarm/rearm and pool
  exhaustion. Zero/one recipient uses no snapshot allocation; an unarmed extra
  recipient causes no frame copy. Additional simultaneous deliveries retain
  independent allocations.
- Native/application integration: 8 executables, 98 tests passed, including
  AF_XDP, enabled DPDK, Ztcp and Ztls drivers. All four IPv4/IPv6 UDP/mixed
  fixture combinations passed. Independent kernel interoperability passed
  all 36 cases.
- FIX: all 18 combinations of order/marketdata/updates, IPv4/IPv6 and
  kernel/AF_XDP/DPDK passed, each with 100 warmup and 10,000 measured messages,
  one connection and pipeline depth one. Packet captures passed wire checks.
  These local fixtures use veth/bridge AF_XDP and the DPDK software device;
  they do not establish hardware zero-copy NIC latency.

Native and FIX validation ran against the accepted R1-R7 source snapshot.
After the optional prototype was removed, production source hashes matched that
snapshot except for deleting an extra blank line in `ZutcpPQueue.hh`. Final
test-only cleanup also groups the fixture header's includes, adds its direct
`string.h` dependency, aligns the counters and removes a blank line left by a
deleted wrapper. The final restored tree rebuilt without warnings and passed all
22 Zutcp unit executables and 322 tests again (`phasefinal/results.json`).

ASan/LSan runs reported no lifetime errors. Traced Valgrind cannot initialize
the current ASan binary because its shadow mapping overlaps; the fresh attempt
is recorded in `valgrind-traced.log`. An untraced Valgrind launch re-executes
outside instrumentation and is not a Memcheck pass. No sanitizer configuration
was changed to bypass this limitation.
