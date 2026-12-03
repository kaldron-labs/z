# Zxdp AF_XDP and DPDK backends

* **Author:** Huw Rogers
* **Date:** 2026-11-16
* **Status:** Working hypothesis; seven brainstorming lenses completed. Proposed resolutions below await design/readiness confirmation; no source implementation has begun.

## Overview

Make `Zxdp::Instance` a virtual interface implemented by AF_XDP and DPDK.
Remove the base class's `InstanceData *m_data`; make backend operations pure
virtual. Add `ZtEnumNS(uint8_t, Backend, AF_XDP, DPDK)` and `Backend::T backend`
to `Params`. Add the namespace factory `ZmRef<Instance> instance(const Params
&params)`, which switches on `backend` and creates the corresponding derived
instance. Use the merged AF_XDP implementation as the behavioral reference.

Represent interface configuration with:

```cpp
struct If_AF_XDP { unsigned index = 0; };
struct If_DPDK { /* DPDK device selection; exact fields to be designed */ };
ZuDerive(If, (ZuUnion<void, If_AF_XDP, If_DPDK>));
```

`Params::interface` becomes `If interface = {}`. The caller supplies `txPools`
and singular `rxPool`; these determine packet storage and ring provisioning.
Do not duplicate that provisioning in `If_DPDK`.

## Analysis

The objective is to let callers use AF_XDP or DPDK through the same raw-packet
boundary while preserving the merged AF_XDP behavior. This is a backend extension,
not a transport stack. The baseline contract is [zxdp/INTERFACE.md](zxdp/INTERFACE.md):
separate caller and submission leases, a borrowed synchronous commit hook,
scheduler sender service, counted receive wakes, queue telemetry and retryable
shutdown. Backend-specific mechanisms may differ; these ownership guarantees may not.

### Confirmed decisions

The author selected the virtual `Instance` boundary with no base `m_data`, pure
virtual backend operations, the exact `Backend` enum and `Params::backend`, the
one-argument namespace factory, and the tagged `If` representation above. Caller
`txPools` and singular `rxPool` determine packet storage and ring provisioning.
Software DPDK tests remain in scope. These choices are not reopened by the reviews.

### Proposed resolutions from the reviews

These are recommendations, not additional author approvals. Blockers below block
implementation readiness, not further brainstorming.

1. **Admission — blocker.** Reserve capacity in a bounded, preallocated DPDK
   submission queue and acquire every required metadata credit before invoking
   `commit`. False cancels that reservation without a submission lease; true
   publishes unconditionally. Reuse the scheduler sender slot to pass accepted
   entries to the poll-mode driver (PMD), retaining unsent entries after a short
   burst. Service immediately without an intentional batching delay. A later
   device failure follows instance failure/close handling; it cannot turn an
   accepted send into a rejected send. DPDK burst admission can be partial, so
   placing the hook immediately before the driver call is insufficient.
   [DPDK ethdev API](https://doc.dpdk.org/api-25.11/rte__ethdev_8h.html).

2. **Driver release — blocker.** Evaluate preallocated per-slot mbuf and external
   buffer shared information with a private release callback mapped directly to
   the slot. The callback indicates final detachment of driver-visible mbufs;
   caller ownership remains a separate lease. Publish release identity through
   a bounded preallocated handoff to the caller's Tx owner before changing its
   pending/active lists. `pollTx()` drains that handoff and counts retired
   submissions; `writable()` follows retirement, never enqueue success. Final
   caller return may run on any thread. The external-buffer API supports such
   callbacks, but supported PMDs, cleanup progress with no further traffic,
   DMA registration and callback contexts still require proof.
   [DPDK mbuf API](https://doc.dpdk.org/api-25.11/rte__mbuf_8h.html).

3. **Shared backing — major.** Factor the smallest backend-neutral arena/slot
   lifetime component beneath the existing `BufPool`. Today it retains `UMem`
   and directly accesses its layout and `TxSlot`; a virtual instance alone does
   not remove this coupling ([ZxdpAlloc.hh](zxdp/src/ZxdpAlloc.hh),
   [ZxdpAlloc.cc](zxdp/src/ZxdpAlloc.cc)). Keep direct slot lookup, the existing
   payload-overlay recycling list and allocation-free packet operations. Keep
   XSK registration and DPDK registration private to each backend. Pool-held
   backing must survive instance close until the last caller packet returns.
   This needs no general allocator framework or second unrelated pool API.

4. **Capacity — major.** Derive descriptor requests, submission credits and
   mbuf/shared-info metadata from existing pool counts and sizes. Validate the
   adjusted device limits, alignment/headroom and minimum useful Rx capacity at
   setup. Account for caller-held Rx packets and driver caches; distinguish
   descriptor capacity from packet credits. Reject unsatisfiable configurations
   with the selected device and offending pool constraint. Add no public ring
   sizing in `If_DPDK`.

5. **Device/EAL lifecycle — major.** Prefer a named, already-created Ethernet
   device in `If_DPDK`. The application or test fixture initializes DPDK's
   process-wide Environment Abstraction Layer (EAL) and creates virtual devices;
   ordinary instance close must not tear down EAL or unrelated ports. Specify
   exclusive queue/port ownership during binding, release of resources configured
   by the instance, and reuse after close. Validate backend/tag mismatch, an unset
   interface and absent device once on the cold path. Keep arbitrary EAL arguments
   and PMD-specific tuning outside the selector.

6. **Factory failure — major.** Preserve the exact one-argument factory. Retain
   the baseline distinction between null after completed rollback and a non-ready
   handle owning pending rollback. The owner retains that handle and schedules
   `close()` retries; it releases ownership only when retirement is complete.
   Recommend existing cold-path error logging for setup cause, backend/device,
   native operation and cleanup status, with runtime errors still surfaced by
   `close()`. The precise diagnostic convention and a minimal caller example must
   be settled before caller migration. Do not add a completion callback or silently
   discard a partially initialized instance ([current factory](zxdp/src/Zxdp.cc)).

7. **Receive idle behavior — major, unresolved feasibility gate.** Preserve one
   Rx owner, counted preposted/concurrent wakes, prompt interruption under load,
   and return only for wake or device failure. PMD Rx interrupts are optional;
   indefinitely waiting on only the wake eventfd would miss subsequent packets.
   Prefer real packet-arrival notification where supported. For ring/pcap, select
   and validate an arrival mechanism or an explicitly described bounded polling
   fallback, including its idle CPU and latency cost and its relationship to the
   spin-then-block contract. Do not claim this resolved by a wake-only test.
   [DPDK Rx interrupt contract](https://doc.dpdk.org/api-25.11/rte__ethdev_8h.html).

### Common API meanings to settle in the design

Keep existing operations pure virtual; document backend results so callers do not
need backend switches. This proposed matrix identifies the minimum semantic work.

| Operation | AF_XDP reference | Proposed DPDK treatment / remaining detail |
| --- | --- | --- |
| `ifindex()` | Linux interface index | Return unavailable sentinel (proposed `0`) for software-only ports; never substitute a DPDK port ID. |
| `mtu()`, `mac()` | Queried Linux link values | Use configured device values where meaningful; define software-port values and unavailable results before coding. |
| `zeroCopy()` | Negotiated XSK mode | Specify an equally precise DPDK meaning; no physical DMA claim from ring/pcap results. |
| `netmask` | Destination selection compiled into XDP | Preserve configured packet selection; choose a shared parser/software predicate or reject unsupported masks at setup. Never silently ignore them. |
| `allQueues()` | Identified Rx/fill/Tx/CQ ring views, retained after close | Enumerate actual backend queues with documented units/final views; no fabricated hardware CQ or unsupported zero-valued statistic. |
| `pollTx()` | Tx-owner CQ retirement count | Tx-owner drain of actual release records; sender consumption is a separate event. |
| `stopSender()`, `close()` | FIFO sender barrier, safe retirement, retryable close | Quiesce producer/sender, resolve queued and PMD/peer-owned mbufs, retain final caller backing; no timeout-based reclamation. |

Use existing queue views and cold diagnostics first. Additional owner-local
counters or close-phase views are optional only when necessary to diagnose a
specific test failure; a new tracing/observability subsystem is outside scope.

## Goals vs. Non-Goals

* **In-Scope Goals:** Virtual Instance API; backend enum and namespace factory;
  tagged interface parameters; AF_XDP and DPDK implementations in zxdp; migration
  of affected callers; pool-driven provisioning; software DPDK tests; preservation
  of admission, ownership, service and shutdown contracts.
* **Out-of-Scope Non-Goals:** A transport stack or application runtime; duplicate
  public ring sizing; compatibility shims; new sender threads; hot-path allocation,
  packet searches or payload staging; a general allocator or tracing framework;
  claims of physical NIC DMA, offload or wire-latency validation from software tests.

## Alternatives Weighed

* **Rejected by author:** Separate ring configuration in `If_DPDK`; multiple
  `rxPools` (that spelling was a typo). Keep pool-driven provisioning and singular
  `rxPool`.
* **Not recommended:** Hook immediately before `rte_eth_tx_burst()`; no reservation
  protects the no-refusal promise. A bounded internal admission queue adds metadata,
  one ownership phase and possible backpressure queueing, but preserves the contract
  without copying. Derive its capacity from pools.
* **Not recommended:** Treat enqueue success, descriptor consumption, or a cleanup
  count as packet-specific retirement. The proposed direct-slot release callback
  avoids searches; costs include external-buffer metadata, registration constraints,
  a cross-owner handoff and a stronger teardown proof.
* **Not recommended:** Duplicate the pool allocator or force DPDK through XDP page
  geometry. A narrow common storage/lease component preserves the existing invariant
  with less duplicated lifecycle logic.
* **Receive alternatives still open:** PMD notification versus bounded polling.
  Notification needs driver support; polling trades idle CPU and arrival latency.
  The inventive lens found no false compromise requiring a different architecture.

## Key Decisions & Staging for Next Steps

Confirmed decisions are listed above. All new resolutions remain proposals;
Goldfish completion is not author approval or implementation readiness.

1. **Contract and feasibility:** Specify the API matrix, factory diagnostic
   workflow, named-device/EAL ownership, capacity equations and per-PMD Rx wait
   strategy. Prove the direct-slot release mechanism and no-traffic cleanup for
   the initial supported PMDs. Record producer, sender, Rx and retirement owners.
2. **AF_XDP first:** Introduce the virtual boundary, enum, tagged parameters,
   namespace factory and shared backing seam together with every affected caller.
   Preserve AF_XDP behavior before adding DPDK. Search all factory/interface users,
   including Zutcp, zxdp utility/unit/integration tests and Zutcp pool integration.
   Propagate the intentional API/ABI break without shims and rebuild dependents.
3. **DPDK implementation:** Add the narrow selector and pool-derived resources,
   admission/service path, retirement handoff and retryable teardown. Add the
   dependency through repository configure/pkg-config conventions. Keep existing
   scheduler ownership and bounded service turns.
4. **Shared contract validation:** Reuse admission, ownership and lifecycle cases
   across backends. Test rejected send and hook cancellation; caller return before
   and after driver release; retained packet mutation/retransmission after retirement;
   no-traffic completion; Rx exhaustion; preposted/continuous-traffic/wait-transition
   wakes; packet arrival after idle; failed setup with rollback pending; two instances;
   and repeated close/recreate with shared EAL. Build/test according to
   [docs/BUILD.md](docs/BUILD.md), keeping environment-dependent cases in `itest`.

### Software fixture boundary

Use `net_ring` for controlled in-process mbuf transport/ownership and `net_pcap`
for deterministic capture input/output. A normal ring loopback exchanges original
mbuf pointers and ignores its configured Rx mempool; therefore Tx-origin backing
cannot be returned through the dedicated `rxPool`. Prefer a controlled peer that
consumes/releases Tx mbufs and separately injects Rx-origin packets, plus PCAP
input for independent Rx-provisioning coverage. Any fixture copy is test machinery,
not production payload staging. Explicitly drain queued mbufs before ring destruction;
the v25.11 ring close path does not do this for the fixture.
[Official ring source](https://github.com/DPDK/dpdk/blob/v25.11/drivers/net/ring/rte_eth_ring.c).

Distinguish accepted, peer-dequeued and peer-released states; packet equality alone
does not prove retirement. Record tested DPDK version/PMDs. Physical hardware
validation remains separate. [Ring guide](https://doc.dpdk.org/guides/nics/ring.html),
[PCAP guide](https://doc.dpdk.org/guides-25.03/nics/pcap_ring.html),
[EAL parameters](https://doc.dpdk.org/guides-25.11/linux_gsg/linux_eal_parameters.html),
[local testing context](dpdk_loopback.md).

## Reviewer Status

All reviewers ran with fresh parent-conversation context, read the target,
supplied repository standards and relevant selected sources, and returned actual
reports. The long historical tool/web dumps in `dpdk_loopback.md` were inspected
as provenance; its substantive final guidance was read. Source reads were allowed
to narrow by lens. No inaccessible standards, failed reviewers or retries occurred.

| Lens | Status | Principal contribution |
| --- | --- | --- |
| `egm-design` | completed | Admission, release and ring/Rx ownership blockers; idle and capacity risks. |
| `egm-codebase-details` | completed | Honest queue semantics and actionable failure/rollback context. |
| `egm-zoom-out` | completed | Small shared backing seam; narrow selector; reuse scheduler and pools. |
| `egm-comprehension` | completed | Factory workflow, device semantics and initialization ergonomics. |
| `egm-implementation-readiness` | completed | Atomic caller migration, retained rollback, EAL restart safety. |
| `egm-structural` | completed | Storage coupling, owner map and shared behavioral tests. |
| `egm-inventive-catalyst` | completed | No false compromise detected; advisory reservation/release patterns and costs. |

Raw per-lens reports and deduplicated findings are under
`/tmp/zxdp-brainstorm-review/`. Review completion does not certify DPDK feasibility;
the receive wait and driver-release proofs remain explicit design gates.
