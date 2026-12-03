# Publish AF_XDP Tx in doubling groups

Start each vector `Zpkt::Xdp::Nif::send()` by publishing frame one through the scalar fast path. Complete its sender handoff before inspecting frame two. Publish the remaining ready frames in groups whose targets double after each full group, up to 64. Each nonempty group gets one pending-count addition and one producer-index store. Publish a short final group immediately. Every new call, including a retry, starts at one.

The public API already limits each call to 64 frames. With that limit, a 64-frame vector reaches a final **target** of 64 with one frame left. [Tx API](zpkt/src/Zpkt.hh)

| Ready frames offered | Group sizes published with sufficient capacity | Publications |
| ---: | --- | ---: |
| 1 | 1 | 1 |
| 3 | 1, 2 | 2 |
| 8 | 1, 2, 4, 1 | 4 |
| 10 | 1, 2, 4, 3 | 4 |
| 63 | 1, 2, 4, 8, 16, 32 | 6 |
| 64 | 1, 2, 4, 8, 16, 32, 1 | 7 |

Packetio's adapter validates a prefix. Its pinned `go-afxdp` implementation caps that prefix at free Tx slots, fills the mapped descriptors in order, publishes the producer index once and conditionally kicks the socket on the calling thread. Zpkt already has a dedicated sender and shared UMEM. Borrow the ring publication technique and use Zpkt's existing sender handoff. [Packetio adapter](https://github.com/atoonk/packetio/blob/a92b0d6187cb553d235deb98f59f2fab30023f43/afxdp/queues.go#L119-L142) · [go-afxdp v0.12.0 Tx](https://github.com/atoonk/go-afxdp/blob/v0.12.0/socket.go#L860-L885)

## 1. Give the producer a bounded, partial reservation

Today the vector overload loops over scalar sends. Accepting eight frames can perform eight ring commits and eight atomic increments on a cache line shared with the sender. The existing idle transition already coalesces sender scheduling. The expected saving is in producer publication and accounting. [Current send and sender loop](zpkt/xdp/ZpktXDP.cc) · [Mapped ring](zpkt/xdp/ZpktRing.hh)

Add a producer-only `reserveUpTo(limit)` to the private ring. Reuse the cached peer cursor when it covers the request. Otherwise refresh the kernel consumer position once and reserve the smaller of available space and the limit. Return zero on an empty request or full ring. Keep exact `reserve(n)` for its existing users. Add a producer-only `commit(n)` for the initialized prefix of a reservation. Assert `n <= reserved`, advance the wrapping cursor by exactly `n`, and discard the unused reservation. A zero commit cancels without writing the producer index. Share the existing release-store implementation with full `commit()`. Ring pressure telemetry stays best-effort.

This permits one pass over the inputs and direct writes to the mapped ring. A short reservation is a valid partial send. The owner can return the prefix admitted using that capacity snapshot, even if the kernel frees additional space during the call.

## 2. Admit frames and publish each group

Implement this in [ZpktXDP.cc](zpkt/xdp/ZpktXDP.cc), using the existing [slot bookkeeping](zpkt/xdp/ZpktUMem.hh) and [checksum metadata writer](zpkt/xdp/ZpktTx.cc).

1. For empty input return zero. Otherwise call the existing scalar send for entry zero. On refusal return zero. On success the descriptor is already visible and an idle sender has been scheduled. Set the total accepted to one and the next group target to two. End the call when the total reaches the smaller of the span length and `MaxTxBatch`.
2. For each subsequent group, request the smaller of its target and the remaining offer. Cap that request by the remaining active-slot capacity and the Tx ring's outstanding-slot limit, then call `reserveUpTo()`. If no slot is available, return the total already published. Remember whether capacity shortened the request.
3. Walk only this group’s reserved entries, in order. Preserve the current readiness check at each admission because the sender can observe a fatal error asynchronously. Resolve the pool, canonical slot and wire offset. Keep the caller-ownership assertions, nonzero length and remaining-capacity checks. A busy slot or invalid extent ends the prefix. A foreign backing pointer remains a contract violation. Keep the scalar overload's existing validation order and distinct `OK`, `NotReady` and `IOError` results.
4. Once an entry passes admission, record `slot.wire`, its active index and canonical pointer, mark it pending, and take its kernel lease immediately. A duplicate later in the vector, including a different interior address of that slot, now stops admission in constant time. Using the index within the current reservation, fill `ring.entry(i)` with the actual UMEM wire offset, length and freshly initialized options. For eligible TCP frames write the metadata prefix and use the wire length excluding software padding. Preserve the raw-frame path for other packets. Factor common scalar/vector logic into small inline operations so metadata and lease handling have a single definition. The scalar path still reserves and publishes one entry directly.
5. Publish the admitted portion of the group, complete its sender handoff, and add its size to the call's accepted total. If the group accepted zero entries, cancel its reservation. End the call on any refusal, capacity shortfall or exhausted input. If a full target was published and input remains, set the next target to `min(2 * target, 64)` and repeat. Earlier groups are already visible. For example, if frame six is busy, publish frames 1, then 2–3, then 4–5, and return five.
6. Leave the refused entry and remaining tail untouched. If the refusal aliases an accepted slot, that slot stays busy until its own completion. Once a slot takes its lease, finish publishing it even if readiness changes during preparation of the next entry. The caller's existing stop protocol quiesces the Tx owner before ring teardown.

No temporary descriptor array, payload copy, new per-slot field or heap allocation is needed. Each submitted packet still has one independently retireable kernel lease.

## 3. Preserve the sender handoff

For every nonempty group, finish its descriptors and slot bookkeeping, then execute these operations in order on the Tx owner before preparing another group. [Sender and CQ implementation](zpkt/xdp/ZpktXDP.cc) · [Atomic fetch-add semantics](zm/src/ZmAtomic.hh)

1. `previous = m_txPending.xchAdd(groupCount)` counts every descriptor before the kernel can consume it. Use the **old** value returned by this single atomic operation.
2. `ring.commit(groupCount)` release-publishes exactly this group.
3. If `previous == 0`, schedule `serveTx()` once on `m_txSid` after publication. Use the old count from this group’s addition each time. The sender can drain to idle between two groups of the same call.

If the sender subtracts its last consumed descriptors first, the producer observes zero and schedules a successor. If the producer adds first, the subtraction leaves a positive count and the current sender remains responsible. It may briefly see counted work before publication. Its existing `needsKick()` checks the published ring and `NEED_WAKEUP`. Keep `sendto()`, retry handling and wrapping consumer-index accounting on that sender. Kernel consumption debits `m_txPending`. A matching CQ entry releases a submitted slot and contributes to `pollTx()`. Preserve the existing stop barrier, retained-CQ recovery and caller-held retransmission behavior. [Packet service contract](zpkt/INTERFACE.md#packet-service)

## 4. Prove the boundaries

| Test location | Cases and observable result |
| --- | --- |
| [ZpktRingTest](zpkt/test/ZpktRingTest.cc) | Offer six descriptors with two free. Accept two. Reserve six and initialize three across the physical ring boundary and 32-bit cursor rollover. A peer sees the old producer index until commit, then exactly three intact descriptors. Reuse the unused tail immediately. Exercise zero commit, full ring, and legacy exact reservation. |
| [AF_XDP packet fixture](zpkt/itest/zpktpackettest.cc) | Check the group sizes in the table with test-only observation of producer commits. Gate preparation of frame two to verify frame one is already published and its idle handoff issued. Exercise empty input, the 64-frame call limit on a longer offer, and a retry that starts at one. Put a busy slot, duplicate interior pointer, zero length or out-of-range extent as the first entry of a group and partway through a group. Constrain capacity independently to force a short group. Assert the sum of all published sizes equals the accepted count. Verify peer order, exact accepted and CQ counts, refusal/retry, and retained bytes. Include mixed pools and mixed TCP/raw descriptors. In the offload case check descriptor options, padded wire length and untouched metadata on a distinct refused slot. |
| Existing sender, leases and restart cases in the [fixture guide](zpkt/itest/README.md) | Drive the existing gated sender with real vectors. Publish while the sender is paused before its last subtraction and again after it has gone idle between groups of one call. The next group must make progress even when it is the final group. Exercise partial kernel consumption and transient kick errors. Verify that all accepted frames retire exactly once without an extra submission, kicks run on the sender slot, and stop drains a final unpolled batch. Return caller leases from another thread in both orders relative to CQ retirement. Send again after restart. |

Update the AF_XDP vector-send description in [INTERFACE.md](zpkt/INTERFACE.md#packet-service). Use [REBUILD.md](REBUILD.md) for the configured dependencies and phases through `zfix` and its benchmark tools. Run `make -C zpkt/test test`, the AF_XDP private-veth cases, and the existing Zutcp runtime and integration coverage before the managed FIX comparison.

## 5. Measure first-frame latency and publication cost

Frame one becomes visible at the scalar publication point. The first frame in each later group waits for the rest of that group to be prepared. For a full 64-frame offer, frame 32 waits for preparation through frame 63. Measure that latency as well as the reduction from 64 publications to seven. Compare the current and proposed backend on the same NIC in its optimal supported AF_XDP mode, with mode, offloads, Tx-owner and sender CPU placement, spin settings and pool sizes recorded. Use veth for functional evidence and label its timing separately.

- **Direct Tx.** Offer already-ready vectors of 1, 2, 4, 8, 32 and 64, including an idle sender, an active sender and partial ring capacity. Measure Tx-owner cycles per accepted frame, time to the first and last peer-observed frames, and latency for frames at the start of later groups (2, 4, 8, 16 and 32 where present). Use a common or synchronized clock for cross-endpoint timing. Verify one pending add and one producer publication per nonempty group using a separate test or instrumented build. Keep instrumentation out of timed runs.
- **Managed FIX.** Compare old and new builds with `BENCH_TX_BATCH=1` on both. Repeat with batching disabled as the scalar control. Include sparse pipeline-one requests and ready bursts. Record observed vector sizes and accepted prefixes in a diagnostic run, then measure request/response p50, p99, p99.9, completed requests/s and CPU in uninstrumented runs. Zutcp's vector path is opt-in and subject to credits, eligible originals and pacing. Application burst size alone does not establish that vector sends occurred. [Zutcp batch admission](zutcp/src/ZutcpCxn.hh) · [Submission and retry](zutcp/src/Zutcp.cc) · [Benchmark controls](zfix/bench/README.md#managed-plain-fix-over-tcp)

Compare repeated runs against scalar publication. Report the producer cost saved at observed vector sizes, whether first-frame and singleton latency stay within baseline variation, and the effect on later frames and FIX tail latency. The backend optimization requires no change to Zutcp's batching default.
