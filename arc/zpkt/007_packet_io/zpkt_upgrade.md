# Zpkt backend upgrade

**Ready for implementation.** Build through `zfix`, `zutcp` and their test and benchmark dependencies using the phase numbers from the [scoped rebuild](zpkt_rebuild.md).
Deliver the Linux AF_PACKET plugin `libZpkt_afp`, publish AF_XDP Tx vectors in doubling groups, and retire DPDK Tx submissions from the exact mbufs returned by the driver. Verify all three through Zutcp and managed FIX. The endpoint is the tested `zfixbench` and the hardware comparisons in Phase 7.

| Phase | Depends on | Deliverable |
| --- | --- | --- |
| [1](#phase-1--framework-prerequisites) | Current configuration | Built and tested framework libraries |
| [2](#phase-2--ztcp) and [3](#phase-3--zdbus-and-ztls) | 1 | Tested Ztcp, Zdbus and Ztls dependencies |
| [5](#phase-5--zpkt-backends) | 1, Linux | [AF_XDP publication](#af_xdp-tx-publication), [DPDK completion](#dpdk-tx-completion) when enabled, and [AF_PACKET](#af_packet-plugin), followed by one Zpkt verification and freeze |
| [6](#phase-6--zutcp-integration) | 2, 3, 5 on Linux | Transport integration, kernel interoperability and benchmark runner |
| [7](#phase-7--managed-fix-and-hardware-benchmarks) | 2, 3 and 6 when enabled | Managed FIX tests and matched hardware runs for latency and throughput |

Use the current build configuration and the target selection in the top-level `Makefile.am`. Phases 2, 3 and 5 can proceed concurrently after Phase 1. Use subagents for independent work and one make jobserver with eight jobs total. Coordinate shared Autotools, test makefiles and interface documentation in Phase 5. Regenerate affected Autotools files with the current configure arguments, reuse compatible products, batch rebuilds and remove temporary, test and crash residue after each phase. Follow the scoped rebuild’s instructions for private listener fixtures, debugging and ptrace outside the sandbox, and Valgrind for memory-corruption diagnosis. Use sanitizer instrumentation when present in the current configuration. [Scoped rebuild](zpkt_rebuild.md) · [Repository rebuild](REBUILD.md)

Record the pre-upgrade source revision and configuration before changing the backends. Retain or reproduce that build for the AF_XDP and DPDK before/after runs. Use the same workload, placement and hardware for each pair.

## Implementation Plan

### Phase 1 · Framework prerequisites

Build `zu`, `zm`, `zt`, `ze`, `zf`, `zi` and `zv`. Run `make -C <module>/test test` for each configured module. Diagnose and repair failures before freezing these libraries for subsequent phases.

### Phase 2 · Ztcp

After Phase 1, build `ztcp` and run `make -C ztcp/test test`. Repair failures and freeze `ztcp`.

### Phase 3 · Zdbus and Ztls

After Phase 1, build and test the configured `zdbus` and `ztls` targets in that order. Run `make -C <module>/test test` for each. Repair failures and freeze the completed modules.

### Phase 5 · Zpkt backends

Implement the three backend changes through `Zpkt::Plugin` and `Zpkt::Nif`, with the loopback capability query specified below. Each backend accepts an ordered Tx prefix, preserves the caller’s allocation lease and counts each accepted submission once at retirement. The mechanism that establishes retirement differs across the three paths.

#### Interface names and backend loopback

The host OS interface name is the primary key for configuration and for `Env::nif(mx, name)`. Resolve a host ifindex from the name only on paths that need one. DPDK selects its native port from the configuration keyed by that name. Preserve Env’s existing same-name cache and conflicting-multiplexer checks. Reserve the exact name `_loop` for backend-provided loopback. The ordinary host name `lo` retains its usual meaning. [Env lookup](zpkt/src/ZpktEnv.cc) · [DPDK configuration](zpkt/dpdk/ZpktDPDK.cc)

Expose `bool Env::loopback() const` after initialization and before opening a Nif. Delegate it to `virtual bool Plugin::loopback() const` on the loaded instance. Default the plugin method to false. DPDK returns true and implements `_loop` with `net_ring`. AF_XDP and AFP inherit false. On an open of `_loop`, check the capability before any host lookup. Return a structured unsupported error when false. When true, pass the reserved name to the plugin and obtain interface geometry from the backend. Document this contract in `zpkt/INTERFACE.md` and rebuild the core and loadable modules together. [Plugin interface](zpkt/src/ZpktPlugin.hh) · [Public Env](zpkt/src/ZpktEnv.hh)

Exercise the query through a loaded Env before the first open. Cover true with DPDK, false with AF_XDP and AFP, and install a test lookup that fails if either sentinel path queries the OS. Verify ordinary named opens still resolve the host index where required. Verify packet exchange through the DPDK ring fixture and preserve the one-Nif-per-name rule for `_loop`.

#### Packet-buffer geometry across all backends

For every AF_XDP, DPDK and AF_PACKET packet pool, align each canonical buffer base to at least `L = Zm::CacheLineSize` and round its physical backing size up to a multiple of `L`. Size each Rx, TxTCP, TxUDP and reserve pool from the capacity requested for that pool. This applies to all application-sized message buffers, including Zutcp’s dedicated control buffers. Use the target’s framework constant and honor stronger caller and native alignment constraints. [Platform cache-line size](zm/src/ZmPlatform.hh) · [Pool contract](zi/src/ZiIOBuf.hh)

Validate the requested geometry first. Let `N` be the required data extent from the canonical base, including any backend-required offset before a full-length frame and any native minimum. Round that extent up with `(N + (L - 1)) & ~(L - 1)`, checking the addition for overflow. Place any private prefix so that the canonical data base still satisfies the effective alignment. Include headers and padding when computing the stride and preserve alignment from one slot to the next. Check the resulting size, count and backend representation limits before publishing the pools. Keep the caller’s requested logical capacity, headroom, tailroom and interior-pointer semantics. Use the actual wire length in descriptors and syscalls. Alignment padding stays outside the accessible range.

| Backend | Apply the layout at allocation |
| --- | --- |
| AF_XDP | Use the effective alignment when sizing both the UMEM stride and the Tx metadata prefix. Use the same layout for registration and pool publication. Include the aligned prefix in page-fit and checksum-offload fallback decisions. Preserve the kernel’s Rx wire offset and valid interior Tx offsets. [UMEM layout](zpkt/xdp/ZpktUMem.cc) |
| DPDK | Apply the effective alignment to ordinary and over-aligned direct-mbuf pools. Account for native headroom and private slot metadata when aligning the canonical data base. Size the native data room for rounded backing and enforce caller bounds using the logical capacity. [DPDK pool layout](zpkt/dpdk/ZpktDpdkPool.cc) |
| AF_PACKET | Align each slot after accounting for its metadata and give it a cache-line-multiple stride. Use the requested logical capacity for receive vectors, Tx validation and address lookup. |

In Phase 5, extend each backend’s pool tests to allocate every slot in a small multi-slot pool. Check base addresses, physical size and stride with requests just below, at and just above a cache line and with a stronger requested alignment. Check the last logical byte, the first padding byte and an exact-fit send from the existing control pool. For XDP, exercise Tx metadata both enabled and disabled. For DPDK, update the existing exact data-room assertion to distinguish physical rounding from the advertised logical capacity. [XDP pool tests](zpkt/test/ZpktPoolTest.cc) · [DPDK pool tests](zpkt/test/ZpktDpdkPoolTest.cc)

#### AF_XDP Tx publication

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

##### Give the producer a bounded, partial reservation

Today the vector overload loops over scalar sends. Accepting eight frames can perform eight ring commits and eight atomic increments on a cache line shared with the sender. The existing idle transition already coalesces sender scheduling. The expected saving is in producer publication and accounting. [Current send and sender loop](zpkt/xdp/ZpktXDP.cc) · [Mapped ring](zpkt/xdp/ZpktRing.hh)

Add a producer-only `reserveUpTo(limit)` to the private ring. Reuse the cached peer cursor when it covers the request. Otherwise refresh the kernel consumer position once and reserve the smaller of available space and the limit. Return zero on an empty request or full ring. Keep exact `reserve(n)` for its existing users. Add a producer-only `commit(n)` for the initialized prefix of a reservation. Assert `n <= reserved`, advance the wrapping cursor by exactly `n`, and discard the unused reservation. A zero commit cancels without writing the producer index. Share the existing release-store implementation with full `commit()`. Ring pressure telemetry stays best-effort.

This permits one pass over the inputs and direct writes to the mapped ring. A short reservation is a valid partial send. The owner can return the prefix admitted using that capacity snapshot, even if the kernel frees additional space during the call.

##### Admit frames and publish each group

Implement this in [ZpktXDP.cc](zpkt/xdp/ZpktXDP.cc), using the existing [slot bookkeeping](zpkt/xdp/ZpktUMem.hh) and [checksum metadata writer](zpkt/xdp/ZpktTx.cc).

1. For empty input return zero. Otherwise call the existing scalar send for entry zero. On refusal return zero. On success the descriptor is already visible and an idle sender has been scheduled. Set the total accepted to one and the next group target to two. End the call when the total reaches the smaller of the span length and `MaxTxBatch`.
2. For each subsequent group, request the smaller of its target and the remaining offer. Cap that request by the remaining active-slot capacity and the Tx ring's outstanding-slot limit, then call `reserveUpTo()`. If no slot is available, return the total already published. Remember whether capacity shortened the request.
3. Walk only this group’s reserved entries, in order. Preserve the current readiness check at each admission because the sender can observe a fatal error asynchronously. Resolve the pool, canonical slot and wire offset. Keep the caller-ownership assertions, nonzero length and remaining-capacity checks. A busy slot or invalid extent ends the prefix. A foreign backing pointer remains a contract violation. Keep the scalar overload's existing validation order and distinct `OK`, `NotReady` and `IOError` results.
4. Once an entry passes admission, record `slot.wire`, its active index and canonical pointer, mark it pending, and take its kernel lease immediately. A duplicate later in the vector, including a different interior address of that slot, now stops admission in constant time. Using the index within the current reservation, fill `ring.entry(i)` with the actual UMEM wire offset, length and freshly initialized options. For eligible TCP frames write the metadata prefix and use the wire length excluding software padding. Preserve the raw-frame path for other packets. Factor common scalar/vector logic into small inline operations so metadata and lease handling have a single definition. The scalar path still reserves and publishes one entry directly.
5. Publish the admitted portion of the group, complete its sender handoff, and add its size to the call's accepted total. If the group accepted zero entries, cancel its reservation. End the call on any refusal, capacity shortfall or exhausted input. If a full target was published and input remains, set the next target to `min(2 * target, 64)` and repeat. Earlier groups are already visible. For example, if frame six is busy, publish frames 1, then 2–3, then 4–5, and return five.
6. Leave the refused entry and remaining tail untouched. If the refusal aliases an accepted slot, that slot stays busy until its own completion. Once a slot takes its lease, finish publishing it even if readiness changes during preparation of the next entry. The caller's existing stop protocol quiesces the Tx owner before ring teardown.

No temporary descriptor array, payload copy, new per-slot field or heap allocation is needed. Each submitted packet still has one independently retireable kernel lease.

##### Preserve the sender handoff

For every nonempty group, finish its descriptors and slot bookkeeping, then execute these operations in order on the Tx owner before preparing another group. [Sender and CQ implementation](zpkt/xdp/ZpktXDP.cc) · [Atomic fetch-add semantics](zm/src/ZmAtomic.hh)

1. `previous = m_txPending.xchAdd(groupCount)` counts every descriptor before the kernel can consume it. Use the **old** value returned by this single atomic operation.
2. `ring.commit(groupCount)` release-publishes exactly this group.
3. If `previous == 0`, schedule `serveTx()` once on `m_txSid` after publication. Use the old count from this group’s addition each time. The sender can drain to idle between two groups of the same call.

If the sender subtracts its last consumed descriptors first, the producer observes zero and schedules a successor. If the producer adds first, the subtraction leaves a positive count and the current sender remains responsible. It may briefly see counted work before publication. Its existing `needsKick()` checks the published ring and `NEED_WAKEUP`. Keep `sendto()`, retry handling and wrapping consumer-index accounting on that sender. Kernel consumption debits `m_txPending`. A matching CQ entry releases a submitted slot and contributes to `pollTx()`. Preserve the existing stop barrier, retained-CQ recovery and caller-held retransmission behavior. [Packet service contract](zpkt/INTERFACE.md#packet-service)

##### Prove the boundaries

| Test location | Cases and observable result |
| --- | --- |
| [ZpktRingTest](zpkt/test/ZpktRingTest.cc) | Offer six descriptors with two free. Accept two. Reserve six and initialize three across the physical ring boundary and 32-bit cursor rollover. A peer sees the old producer index until commit, then exactly three intact descriptors. Reuse the unused tail immediately. Exercise zero commit, full ring, and legacy exact reservation. |
| [AF_XDP packet fixture](zpkt/itest/zpktpackettest.cc) | Check the group sizes in the table with test-only observation of producer commits. Gate preparation of frame two to verify frame one is already published and its idle handoff issued. Exercise empty input, the 64-frame call limit on a longer offer, and a retry that starts at one. Put a busy slot, duplicate interior pointer, zero length or out-of-range extent as the first entry of a group and partway through a group. Constrain capacity independently to force a short group. Assert the sum of all published sizes equals the accepted count. Verify peer order, exact accepted and CQ counts, refusal/retry, and retained bytes. Include mixed pools and mixed TCP/raw descriptors. Submit a 60-byte frame containing a 14-byte Ethernet header, a 40-byte IPv4/TCP packet and 6 bytes of Ethernet padding. For TCP checksum offload assert `len == 54` and `options == XDP_TX_METADATA`. For raw transmission of the same frame assert `len == 60`. Verify metadata on a distinct refused slot stays untouched. |
| Existing sender, leases and restart cases in the [fixture guide](zpkt/itest/README.md) | Drive the existing gated sender with real vectors. Publish while the sender is paused before its last subtraction and again after it has gone idle between groups of one call. The next group must make progress even when it is the final group. Exercise partial kernel consumption and transient kick errors. Verify that all accepted frames retire exactly once without an extra submission, kicks run on the sender slot, and stop drains a final unpolled batch. Return caller leases from another thread in both orders relative to CQ retirement. Send again after restart. |

#### DPDK Tx completion

Apply this change when DPDK is enabled in the current build.

Retire each accepted transmission in `libZpkt_dpdk` from the exact mbuf returned by the poll-mode driver (PMD). Keep one direct mbuf per data slot. TCP must be able to retransmit the same bytes at the same address after retirement, even if it holds the allocation across stop and restart. An empty completion poll should touch zero packet slots, however many submissions are outstanding.

##### What changes

Today `Slot::submit()` adds a second native reference. Driver release takes the count from two to one, so the native mempool receives no pointer. `rte_eth_tx_done_cleanup()` can prompt the driver to release mbufs and reports a count. During normal operation, each `pollTx()` call can inspect up to 32 outstanding mbufs to discover which ones the driver released. Replace that scan with direct processing of returned mbufs so an empty poll touches zero packet slots. Activation recovery and finalization currently may inspect the full outstanding set. The slot metadata already exists in the mbuf private area. Given a returned mbuf, `BufPool::slot(mbuf)` finds it directly. Keep `AddressIndex` for the separate case where an application supplies an interior wire pointer to `send()`, `txReady()` or `free()`. [Pool and slot](zpkt/dpdk/ZpktDpdkPool.hh) · [Current Tx service](zpkt/dpdk/ZpktDpdkNif.cc) · [Public ownership contract](zpkt/INTERFACE.md#stop-and-finalization)

Use a cacheless Tx mempool with private return operations. Give the PMD the sole native reference on acceptance. Keep the caller and submission leases in the slot. A driver return identifies the completed buffer, the Tx owner retires its submission, and the last logical lease makes the backing available for allocation. Packetio demonstrates that a DPDK mempool enqueue receives the returned mbuf identities. Zpkt also needs to preserve caller-held backing and support returns from other threads. [Packetio return operation](https://github.com/atoonk/packetio/blob/a92b0d6187cb553d235deb98f59f2fab30023f43/dpdk/internal/eal/shim.c#L70-L96)

##### Implement Tx pool provisioning and return delivery

Implement the pool mechanics in [ZpktDpdkPool.hh](zpkt/dpdk/ZpktDpdkPool.hh) and [ZpktDpdkPool.cc](zpkt/dpdk/ZpktDpdkPool.cc).

- Register named Tx mempool ops once in the loaded DPDK module, check the registration result, and select them before population. Use them for every TxTCP, TxUDP and reserve pool, in both ordinary and over-aligned allocation paths. Keep the existing Rx mempool and its return notification. Preserve socket locality, native headroom, data IOVA, alignment, logical capacity and the requested per-pool sizing.
- Give each Tx pool a native ring of returned mbufs and a separate free list for application allocations. Use preallocated storage safe for the actual producers and consumers, including off-owner caller frees and a ring peer releasing mbufs. During population, enqueue newly created objects into the native ring without touching uninitialized slots or announcing completions. Initialize mbufs and their private slots, then check out the objects through the native get API and seed the application free list. Allocate all pools, indexes and return storage provisionally in `Nif::alloc()`. Publish the completed set together.
- In normal operation a native put into a Tx pool represents a driver return. The callback publishes the mbuf pointers to the pool’s multi-producer return ring. The Tx owner locates pools through one Nif-wide multi-producer, single-consumer ready queue. Each pool starts with a zero-valued atomic `scheduled` flag. A value of one means that a thread owns the obligation to enqueue that pool, the pool is queued, or the Tx owner is servicing it.
- Size each native ring and application free list for the full pool count, and the Nif queue for the number of distinct Tx pools. Account for the ring implementation's usable capacity and check size conversions during setup. Enqueue from a PMD free path must always have room. Treat overflow as an internal invariant failure. Use release/acquire publication, bounded bulk operations and zero per-packet allocations. Return callbacks publish identities only. The Tx owner alone updates send accounting and calls ethdev cleanup.
- Consume returned mbufs through matching cacheless `rte_mempool_get_bulk()` calls on the indicated pool, in sizes its ring can supply. This balances the PMD's native put, including DPDK debug cookies, and checks out the same direct objects for reuse. Use the raw mempool get so a retained packet's bytes and application geometry survive retirement. Report native ring availability through the ops' `get_count`. Track application availability separately. [DPDK mempool get/put implementation](https://github.com/DPDK/dpdk/blob/v25.11/lib/mempool/rte_mempool.h)

**Return notification (B1).** Use an acquire-release exchange for every transition below. On this Linux backend, a private aligned unsigned flag accessed with `__atomic_exchange_n(&scheduled, value, __ATOMIC_ACQ_REL)` supplies the required semantics on both x86 and ARM. The return ring must publish the entire bulk before the callback exchanges the flag. Its emptiness check must read current published ring positions. The ready queue publishes entries with release/acquire ordering.

1. **Returning thread.** After publishing each nonempty bulk, unconditionally exchange `scheduled` to one, even when it already holds one. If the exchange returned zero, enqueue the pool exactly once. An old value of one leaves the existing owner responsible. Keep the callback counted as active through the enqueue.
2. **Tx owner with returns remaining.** If the drain budget expires and the return ring still has entries, retain the claim and enqueue the pool at the back of the ready queue. This hands off the existing claim.
3. **Tx owner observing an empty ring.** Exchange `scheduled` to zero, then recheck the return ring. If it is nonempty, exchange the flag to one. Enqueue the pool only if this exchange returned zero. If the recheck is empty, finish servicing this pool.

The exchanges on one flag establish the order. A producer exchanging before the clear publishes its ring writes to the consumer’s acquire-release clear, through intervening exchanges if needed. The consumer’s subsequent recheck sees that return. A producer exchanging after the clear either claims and queues the pool or observes the claim of a thread already responsible for it. This also covers a producer paused between ring publication and its exchange. Keep the exchanges unconditional: a load that sees one followed by an early return breaks the first ordering argument. The hot producer path costs one flag exchange per returned bulk.

##### Replace submission and retirement together

Update the Nif declarations in [ZpktDpdkNif.hh](zpkt/dpdk/ZpktDpdkNif.hh) and implement the transitions in [ZpktDpdkNif.cc](zpkt/dpdk/ZpktDpdkNif.cc) and the pool. The Nif owns the outstanding-submission count and the queue of pools ready to drain. Each Tx pool owns its returned-mbuf ring and scheduled flag. Keep the scalar path, vector accepted-prefix semantics, wire offsets and checksum metadata preparation.

| Event | Required transition |
| --- | --- |
| Application allocates | Pop a slot from its application free list, reset mbuf metadata for a fresh allocation, and set the caller lease. Its direct mbuf is already checked out with native refcount one. |
| Tx owner prepares | Validate the frame, then claim the submission lease before preparing the next entry or entering the driver. Two interior pointers into the same slot therefore end the eligible prefix. Pass the original direct mbuf with refcount one. |
| `rte_eth_tx_burst()` returns | Record exactly the accepted prefix in the Tx owner's outstanding count. For the refused suffix, clear provisional Tx metadata and release the provisional submission lease locally. Only accepted objects can go through the driver return path. A copying PMD can return an accepted mbuf inside the burst call. The callback queues it, and the same Tx owner can drain it once the accepted count is committed. |
| PMD returns an mbuf | Its native pool enqueues that exact pointer. The submission lease stays set until the Tx owner consumes the return. A caller holding the slot continues to see `Zi::NotReady` from `txReady()` during that interval. |
| Tx owner consumes a return | Resolve the existing slot with `BufPool::slot(mbuf)`, clear its submission lease, decrement outstanding, and count one retirement. A remaining caller lease makes the slot immediately eligible for retransmission. |
| Caller frees, on any thread | Resolve the interior pointer and clear the caller lease. Whichever release clears the last logical lease pushes the slot once onto its original application free list. Application recycling goes directly to that list, so freeing an unsent buffer or freeing after retirement cannot manufacture a completion. |

Use an atomic lease transition for last release and order the slot's final writes before publishing it for reuse. Once a thread publishes a free slot, another thread may immediately allocate it. Reinitialize the native Tx fields that a PMD may change before each submission, including offsets, lengths and offload metadata. Keep mixed-pool bursts valid and retain the existing ethdev offload selection.

Replace `m_pending`, `m_reapCursor`, `reapTx()` and the refcount-based `Slot::retired()` check. Retain an exact Tx-owner outstanding count and the aggregate Tx capacity used to size descriptors. Have `pollTx()` service already published returns promptly and request driver cleanup when outstanding work needs progress, including the last packet on an otherwise idle port. Drain up to the existing burst budget and return the count actually retired. Handle unsupported cleanup and the existing errors as today. A positive cleanup result, a timeout or submission order alone cannot identify a slot.

##### Drain through stop, restart and finalization

Preserve the current Rx-to-Tx stop handoff. Close submission admission, quiesce Rx and let the Tx owner service returns asynchronously. Use the existing stop deadline and error handling for a driver that withholds buffers until port stop. Drain again after `rte_eth_dev_stop()`, which can itself return mbufs. During activation recovery and finalization, drain all available returns and preserve backing for every submission the driver still owns. An unresolved submission leaves the backing and callback state alive and prevents a successful restart. A clean stop drains the old run's return work. Caller-held backing survives and can be submitted in the next run. [Current lifecycle](zpkt/dpdk/ZpktDpdkNif.cc) · [I/O teardown](docs/IO.md#teardown)

Keep pool and queue state at stable addresses throughout provisioning, moves of `Prepared`, driver callbacks and rollback. Before destruction, establish that producers have finished publishing, the Tx owner has retired all accepted submissions, and callers have returned their allocations. In particular, a producer may still be announcing a pool after publishing its pointers. Count active enqueue callbacks once per bulk, entering before the first pointer is published and leaving after the last access to queue state. After admission closes and outstanding reaches zero, every accepted mbuf has already entered its callback. Wait asynchronously for active callbacks to reach zero, then consume any residual pool announcements before resetting the run or freeing storage. Use the application free-list count to verify that every Tx slot is back. In teardown mode, return the checked-out objects to the native mempool without issuing completion notifications, then destroy the full native pool. Unwind partially seeded pools the same way. This work is proportional to pool size only at provisioning and destruction. [DPDK mempool destruction](https://github.com/DPDK/dpdk/blob/v25.11/lib/mempool/rte_mempool.c)

##### Verify identity, progress and cost

| Test | Evidence required |
| --- | --- |
| Pool ownership | Extend [ZpktDpdkPoolTest](zpkt/test/ZpktDpdkPoolTest.cc) for both release orders, simultaneous caller and owner release, unsent free, and retransmission of the same retained mbuf. Check payload, alignment, per-pool sizing, exact-once reuse, and finalization with a caller lease outstanding. Inject partial provisioning failure and retry. |
| Elimination of the scan | In the [ring packet test](zpkt/itest/zpktdkpackettest.cc), hold more than 32 accepted mbufs. Return only the last one and require the first poll to retire that exact slot. Check the others remain busy. Use a test-only count of slots visited by the drain to verify zero visits for an empty poll and one for that return. Release the remainder out of order across multiple pools and check exact totals over bounded polls. |
| Partial and immediate returns | Exercise scalar refusal, a partially accepted vector, a repeated slot via a different interior pointer, and retry of the refused suffix. Use the existing pcap case for synchronous return inside Tx. Check independent caller ownership, identical wire bytes, no completion for a refusal, and zero on a second poll after draining. In the existing Tx availability assertion, verify availability through application allocation. Retain the native availability checks on Rx. |
| Final return racing the clear (B1) | Use gates after the Tx owner first observes an empty ring. In separate runs (a) let the last return publish and exchange before the clear, (b) let it claim after the clear but before the recheck, (c) pause its producer after publication until the owner clears, rechecks and reclaims, and (d) publish only after the empty recheck. Assert that at most one ready-queue entry for the pool exists at a time, that polling retires the exact final mbuf once, and that subsequent polls retire zero. Issue no further sends or returns to drive progress. |
| Concurrent returns and lifecycle | Return from two producer threads while polling. Exercise a pool still queued after a partial drain. Cover peer-thread return, unsupported cleanup, final idle submission, returns during port stop, a withheld mbuf, late return followed by recovery, and retained backing across restart. Verify teardown waits for the last publisher. Keep the allocation-failure injection in [zpktniftest](zpkt/itest/zpktniftest.cc) on a creation path used by the new Tx allocator. |

#### AF_PACKET plugin

Add a Linux raw Ethernet backend in `zpkt/afp` for applications that use a kernel-managed interface and can open an `AF_PACKET` socket. Select it through the existing `Zpkt::Env` module configuration. The first version uses nonblocking `recvmmsg()` and `sendmmsg()` with preallocated application buffers. This gives Zutcp independently retainable packets, permits one system call per burst, and works without DPDK EAL, XDP attachment, or a dedicated sender thread. Tx requests `PACKET_QDISC_BYPASS` by default on each interface. The kernel copies packet data. Report `zeroCopy() == false` and `tcpChksumOffload() == false` on every run. [AFP review resolutions](zpkt_afp_review/goldfish_review_report.md)

##### AFP build checkpoints

1. Add `zpkt/afp/Makefile.am`, `zpkt/afp/ZpktAfpPool.hh`, `zpkt/afp/ZpktAfpPool.cc` and `zpkt/test/ZpktAfpPoolTest.cc`. Update `configure.ac`, `zpkt/Makefile.am` and `zpkt/test/Makefile.am`. Build the pool implementation as a private convenience library at this checkpoint. Run the pool tests without raw-socket privileges, including allocation failure after one provisional pool and a successful retry.
2. Add `zpkt/afp/ZpktAFP.cc`, `zpkt/afp/ZpktAFPCf.hh`, `zpkt/afp/ZpktAfpNif.hh`, `zpkt/afp/ZpktAfpNif.cc` and `zpkt/test/ZpktAfpInstanceTest.cc`. Build the installable module when its pool, Rx, Tx and lifecycle methods are present. Link the same implementation objects into the private test binary, with test-link wrappers for socket, setsockopt, bind, receive, send and poll and an allocation failpoint confined to the test build. Use a barrier in the test writer for the notification race. Run both AFP unit binaries and the existing Env tests, including a loader check through the public factory.
3. Register `zpkt/itest/zpktafp_test.cc` and `zpkt/itest/zpktafp_fixture.sh` in `zpkt/itest/Makefile.am`. Load the built module through Env for the veth tests, then smoke-test loading the installed module by name.

##### Build and open a named interface

- Add `zpkt/afp/Makefile.am` following `zpkt/xdp/Makefile.am`. Build `libZpkt_afp.la` with `-module -avoid-version`, install `libZpkt_afp.so` beside the existing modules, and keep AFP headers private. Add `afp` to the Linux source-directory setup and generated Makefiles in `configure.ac`, and to `zpkt/Makefile.am` after `src`, outside the DPDK conditional. The existing Linux build still checks for XDP headers. Making XDP optional at build time is a separate change.
- Export `extern "C" Zpkt::Plugin *ZpktPlugin(const ZfCf::AnyNode *cf)` with default symbol visibility. Copy the typed interface map during plugin construction so the source configuration can be released. Use the Linux interface name as the key and return a structured error for an unconfigured name. The optional `rxSpin` defaults to `(Zi_DefltSpin << 2)` as in XDP. Zero goes directly from an empty probe to the readiness wait. The optional per-interface boolean `qdiscBypass` defaults to `true`. Set it to `false` when AFP traffic should use the host’s egress scheduling or shaping.
- Implement `Plugin::nif(mx, name, info)` using the core-supplied ifindex, MTU and MAC. Report one logical receive queue. Open a nonblocking, close-on-exec `AF_PACKET/SOCK_RAW` socket with protocol zero and bind it to the ifindex with protocol zero. This checks raw-socket permission and the interface binding during named creation while leaving ingress dormant. Return a stopped, unallocated Nif. Let Env own cache hits and propagate a structured error on failure.

```text
module libZpkt_afp.so
interfaces {
  veth0 { rxSpin 0 }
  shaped0 { qdiscBypass false }
}
```

An application opens the named device with `env->nif(mx, "veth0")`. Opening the raw socket and claiming device ingress require `CAP_NET_RAW` and `CAP_NET_ADMIN` in the user namespace governing its network namespace. Arrange device creation and subsequent runs in the same network namespace. [Env contract](zpkt/INTERFACE.md#construction-and-env-ownership) · [Linux packet sockets](https://man7.org/linux/man-pages/man7/packet.7.html)

##### Provision pools and completion storage

Implement the AFP pools behind `Zi::IOBufPool`. Allocate the common Rx pool, all distinct TxTCP and TxUDP pools, and transport reserves as a single transaction. Preserve caller list membership, requested size, alignment, headroom and tailroom, including Tx pools smaller than the MTU. Check size arithmetic before allocating. Publish backing only after every pool and its bookkeeping succeeds. A repeat with the same collection succeeds and a changed collection fails. Retain backing and packet addresses across stop and failed activation. [Pool interface](zi/src/ZiIOBuf.hh) · [Zpkt allocation contract](zpkt/INTERFACE.md#shared-allocation)

Use `[base, base + size)` as the aligned slot’s wire storage. Validate `headRoom <= size` and `tailRoom <= size - headRoom`. Receive into `{base, size}`, deliver the base pointer and actual wire length, and accept valid interior pointers on pool return. Require Rx capacity of at least `mtu + 14`. Allow headroom equal to the requested size, as used by Zutcp’s dedicated control Tx pool. Reject duplicate Tx pool identities, including a reserve also present in the caller’s list, before publishing any backing. [Existing Zutcp pool requests](zutcp/src/Zutcp.cc)

For Tx, verify `offset < size` before checking `length <= size - offset`. In both directions require at least a complete 14-byte Ethernet header. Bound the wire length by the slot and by MTU plus the Ethernet header and four bytes per complete 802.1Q or 802.1ad tag. Lengths exclude FCS.

Build an address-to-slot index during allocation so an interior wire pointer resolves to its owning slot in bounded time. For a ready Nif, passing a Tx pointer into padding, outside caller-held Tx storage, or from another Nif violates the backing invariant. Assert it with `ZmAssert_`, as the existing backends do. Track caller and submission ownership separately. Final pool return can occur on any thread. Whichever owner releases the last lease recycles the slot exactly once. Preallocate a Tx-owner completion list sized to the total Tx slot count and fixed-size message vectors on each service owner. Pool exhaustion returns null.

##### Start and receive

Start with the multiplexer running and pools allocated. Create a fresh nonblocking, close-on-exec eventfd for the run. Set up callbacks, enable `PACKET_AUXDATA` and prepare receive vectors before binding with `sll_ifindex = ifindex()` and `sll_protocol = htons(ETH_P_ALL)`. Use the socket opened by `Plugin::nif()` for the first activation and open a new protocol-zero socket for each retry or restart. Publish readiness after activation succeeds. A failed start closes provisional run resources, clears run callbacks and completes activation once with failure. Retain the pools for retry. Reopening the service socket on restart requires raw-socket permission in the intended network namespace.

**Tx socket setup.** Before the active bind on every start, apply the interface’s policy to that run’s socket. With `qdiscBypass=true`, call `setsockopt(fd, SOL_PACKET, PACKET_QDISC_BYPASS, &one, sizeof(one))` with integer value 1. Success establishes effective bypass. On `ENOPROTOOPT`, continue on the normal qdisc path and report bypass as unsupported and effectively off. Propagate other errors through activation rollback. With `qdiscBypass=false`, use the fresh socket’s default qdisc path. Record the effective setting for this run when activation succeeds. [Linux packet-socket options](https://man7.org/linux/man-pages/man7/packet.7.html)

**Dequeue and wake.** Use `recvmmsg(MSG_DONTWAIT | MSG_TRUNC)` on the Rx owner. Reset address length, flags and control-buffer length on every vector entry. Size the private Rx vector to 32 entries, following the DPDK burst size. Cap each dequeue at the smallest of 32, `mx()->rxQuantum()` and the number of available Rx slots. Honor a pending public wake before the next dequeue. If a wake arrives during delivery, finish the bounded batch in order, flush its `ZiRxBurst`, consume one wake and return. A wake in the first callback can delay the return by at most the remaining callbacks in that batch. Check the stop gate between callbacks. On stop, release all undelivered slots. In every case return unused vector slots, and transfer delivered ones to the caller until explicit pool return. Use a stack burst scope for multiple deliveries and a null burst for a singleton. [Linux batch receive](https://man7.org/linux/man-pages/man2/recvmmsg.2.html)

**Wait and replenish.** Spin up to `rxSpin` on empty probes, publish the wait, recheck readiness and wakes, then poll the socket and eventfd. If the Rx pool is empty, arm a return notification, recheck for free slots and poll only the eventfd. A return first publishes the free slot. If it claims the arm, its write signals replenishment. Public wakes retain their separate counted semantics. Protect access to the run descriptor with the writer admission protocol under “Stop and restart.” [Common wake helpers](zpkt/src/Zpkt.cc)

**Receive complete frames.** Include non-IP traffic. Suppress outgoing packets with `PACKET_IGNORE_OUTGOING` when available and check `sll_pkttype == PACKET_OUTGOING` as a fallback. Discard truncated data, truncated control buffers, missing or short required auxdata, and frames outside the slot or wire bounds.

**Restore stripped VLAN tags.** When `TP_STATUS_VLAN_VALID` is clear, deliver the frame bytes as received. When set, use the reported TPID if `TP_STATUS_VLAN_TPID_VALID` is set, otherwise use 0x8100. TCI zero is valid. Check room for four additional bytes, move the bytes from offset 12 onward four bytes to the right, and write TPID and TCI in network byte order at offsets 12 and 14. Include the four bytes in the callback length. This preserves an existing inner tag. [Linux packet metadata](https://man7.org/linux/man-pages/man7/packet.7.html)

##### Transmit and retire

Implement the scalar `txReady(packet)` and `send(packet, length)` overrides with return type `Zu::IO::Result`. Compare named results explicitly in callers and tests. `Zi::OK` has numeric value zero. The vector `send(span)` and `pollTx()` return unsigned packet counts. [Nif interface](zpkt/src/Zpkt.hh) · [Result definitions](zu/src/ZuIOResult.hh)

| Scalar result | `txReady(packet)` | `send(packet, length)` |
| --- | --- | --- |
| `Zi::OK` | Caller may rewrite the frame on the Tx owner. | Accepted one submission and acquired its lease. |
| `Zi::NotReady` | An earlier submission still owns this slot. | Slot is busy or the socket has temporary pressure. |
| `Zi::IOError` | Provider is down. | Provider is down, the frame extent is invalid, or the socket reported a terminal error. An invalid extent fails that frame and leaves the provider running. |

Use one Tx-owner admission path for scalar and batch sends. Prepare up to `Zpkt::MaxTxBatch` leading entries. For each, check device readiness, caller ownership, wire offset, remaining slot capacity and the permitted Ethernet frame length. Mark the slot provisionally busy before preparing the next entry so a repeated slot ends the valid prefix, including two interior pointers into the same slot.

With bypass active, Linux sends directly to the driver. This avoids qdisc buffering and shaping. A busy device Tx queue can increase refusals or drops, so FIX latency depends on both queueing and recovery. Both settings use the same nonblocking `sendmmsg()` admission and retirement rules. [Kernel qdisc bypass behavior](https://docs.kernel.org/networking/packet_mmap.html#packet-qdisc-bypass)

Submit the prepared prefix with nonblocking `sendmmsg()`. A positive return accepts exactly that many entries, even if the syscall encountered an error later in the batch. Append those slots to the completion list and undo every provisional lease in the suffix. On `EAGAIN`, `EWOULDBLOCK` or `ENOBUFS` with zero progress, return `Zi::NotReady` for a scalar send and zero accepted entries for a vector send. On `EMSGSIZE`, return `Zi::IOError` for the scalar frame or the accepted vector prefix, and keep the device running. On `EINTR` before progress, recheck run state before retry. Undo provisional leases on any unsent entries before returning or scheduling error teardown. A refusal preserves the caller's bytes and allocation. [Linux batch send semantics](https://man7.org/linux/man-pages/man2/sendmmsg.2.html)

The copying syscall has finished reading accepted caller bytes when it returns. Keep their *logical* submission leases until `pollTx()` so Zutcp observes its normal contract. `txReady()` only checks eligibility. On the Tx owner, `pollTx()` releases each recorded submission once and returns the number retired. A caller that retained its allocation can then rewrite and resend it. Early caller return defers recycling until retirement. Completion conveys buffer reusability, independent of wire delivery. [Nif send contract](zpkt/src/Zpkt.hh) · [Zutcp completion accounting](zutcp/src/Zutcp.cc)

##### Stop and restart

1. Close work admission and disarm replenishment. Make claiming the notification arm and registering its writer one atomic transition against closing the gate. A return that wins holds a writer reference until it finishes accessing the eventfd. A return that loses simply publishes the free slot. Protect every path that can write the run descriptor, including concurrent public wakes, through writer admission or established caller quiescence.
2. The stop owner holds the run descriptor through teardown. Use that live descriptor to interrupt a parked receiver after writer admission closes. Quiesce Rx on its owner, flush the active burst and release undelivered slots. A receive callback requesting stop uses `stop(completion)` and returns so queued teardown can run. On the Tx owner, retire all accepted submissions once, preserving caller leases, then call `finishCallbacks()` once for this run. It clears the quiesced receive callback and invokes the optional `txStopped` callback on the Tx owner. Use this sequence for both normal stop and fatal-error teardown.
3. Wait asynchronously for admitted writers to finish. Drain the eventfd and close it and the service socket. Signal stop completion after teardown and after `finishCallbacks()` returns. No queued packet or pending notification carries over. A caller-held packet can survive stop. Returns while stopped make capacity available for restart. Start with a fresh dormant socket and eventfd, reset run state, and check pool availability before parking.
4. Use the existing engine transitions for overlapping start/stop requests. Finalization requires stopped service and returned caller buffers. Release persistent resources and retire the Env entry through the common path, including when allocation was never started. [I/O teardown](docs/IO.md#teardown) · [Nif lifecycle](zpkt/INTERFACE.md#stop-and-finalization)

**Service errors.** On Rx, `EAGAIN`/`EWOULDBLOCK` means empty. Retry an interrupted operation after checking stop and wake state. A fatal socket error or `POLLERR`, `POLLHUP` or `POLLNVAL` closes admission. The first failing owner claims the error handoff and wakes Rx as needed. The Rx owner records the operation and error and enters the asynchronous stop path once, even when a caller has already requested stop. Complete teardown after callbacks return and expose the first error at completion.

##### Queue telemetry

While ready, expose callback-scoped Rx and Tx views named `afp.<ifindex>.rx` and `afp.<ifindex>.tx`, owned by the multiplexer. Enumerate zero views when stopped. Rx `outCount/outBytes` describe callback deliveries. Report available socket drops and identify software discards separately. Tx `inCount/inBytes` describe accepted submissions, `outCount/outBytes` describe retirements, `count` samples pending submissions and `size` describes completion capacity. Identify the backend, interface, copy mode and queue arrangement in `status()`. Include the requested and effective `qdiscBypass` values for the active socket and the reason for an unsupported-option fallback.

Use one on-demand AFP sampler for `getsockopt(SOL_PACKET, PACKET_STATISTICS)`. Each successful read resets the kernel counters, so serialize sampling with other sample requests and with service-socket close. Add `tp_drops` to a per-run 64-bit total. Start it at zero on successful activation and keep the last published total if sampling fails. Status, queue observers and the benchmark read that shared total. The Rx queue’s `full` field exposes it saturated to the field width. Report AFP software discards separately in status. Sample only on observation, outside the packet path. [Linux packet statistics](https://man7.org/linux/man-pages/man7/packet.7.html)

These are best-effort snapshots. Use relaxed atomic reads or owner-published samples. Fields can reflect different instants during traffic. A smoke test enumerates and reads the active views safely. Exact ownership, recycling and `pollTx()` results come from slot bookkeeping. [Queue telemetry fields](zm/src/ZtcQueue.hh)

##### Verification

Add privilege-free TAP cases that exercise the production admission and lifecycle code. Use real packet sockets for the wire tests.

| Case | Acceptance evidence |
| --- | --- |
| Pool geometry and rollback | Exercise a valid interior pointer, a one-byte overrun, full-MTU Rx with nonzero headroom, and the existing small control Tx allocation. Send an exact-fit control frame and reject reserve/list overlap. Fail allocation after one provisional pool and retry the same collection successfully. |
| Wake and stop during a burst | Set the bounds to allow one dequeue of four numbered frames. Wake from callback one. Verify all four arrive exactly once in order and `rx()` returns before a second dequeue. Repeat with asynchronous stop from callback one. Only the first frame is delivered, the suffix is released, and completion runs after callback exit. |
| Pool returns and restart | Exhaust Rx, return a slot off-owner, and verify service resumes. Pause an admitted notification writer just before its write and request stop. Stop stays pending until the writer is released and the notification drained. Restart has a fresh descriptor and no stale wake. Also cover wake before wait, wake under continuous traffic and a caller-held buffer returned after stop. |
| VLAN and wire delivery | Inject auxdata with TCI zero, an explicit 0x88a8 outer tag around an existing tag, and a frame delivered intact. Compare exact bytes. Allow reconstruction with four spare bytes and reject it with three. Cover short/truncated metadata. On veth exchange full-MTU and non-IP frames in both directions, check outgoing suppression, and verify traffic sent while stopped cannot appear after restart. |
| Tx qdisc policy | Through Env, omit the setting for one interface and explicitly disable it for another. Verify the default requests bypass before the active bind, including on a fresh socket after restart. Verify opt-out leaves the socket default in force. Inject `ENOPROTOOPT` and check successful activation with effective bypass off. Inject another setup error and check rollback and retry. On supported Linux exchange frames over veth in both modes and verify delivery at peer ingress. |
| Scalar Tx contract | On valid caller-held backing check `txReady() == Zi::OK`, then `send() == Zi::OK`. A resubmission before retirement returns `Zi::NotReady`. Retire once, retain the caller lease and verify writability. Force socket pressure and invalid extent on that slot and check `Zi::NotReady` and `Zi::IOError`, respectively. A stopped Nif reports `Zi::IOError` for both scalar operations. |
| Tx and run failures | Force `sendmmsg()` on A, B, C to return one. Retire A once and leave B and C eligible for retry. Exercise duplicate slots, pressure, caller return on either side of retirement, and retransmit after retirement. Check the specified state for interrupt, empty and oversize outcomes. Fail activation at bind, then restart with the same pools and exchange a frame. With one accepted Tx outstanding and both callbacks installed, exercise normal stop and repeat with a fatal error racing stop. Record the retirement, callback thread and invocation order. Require exactly one retirement, then one `txStopped` invocation on the Tx owner, then one stop completion, with caller backing intact. For the race verify one teardown and the first error observable. |
| Telemetry | Inject a kernel drop delta followed by zero, with a status read between benchmark observations. Verify the published per-run total retains the earlier delta and a software discard appears separately. Read queue views during traffic and stop, and check that restart begins a fresh total. |

#### Phase 5 verification and freeze

Build the configured `zpkt` targets, run `make -C zpkt/test test` and run the private network fixtures for all enabled backends. Complete the backend-specific test cases above, including the installed AFP loader check. Record software fixture results separately from native NIC measurements. Fix failures before closing Phase 5. [Zpkt integration fixtures](zpkt/itest/README.md) · [DPDK software drivers](zpkt/itest/README.md#dpdk-software-drivers)

Update `zpkt/README.md`, `zpkt/GUIDELINES.md`, `zpkt/test/README.md` and `zpkt/itest/README.md`. Update `zpkt/INTERFACE.md` once with the AFP configuration and ownership contract, AF_XDP publication schedule and DPDK return-driven retirement. Freeze `zpkt` after all enabled backends pass.

### Phase 6 · Zutcp integration

Begin after Phases 2, 3 and 5 on Linux.

Add `zutcp/itest/zutcpafptest.cc` and `zutcp/itest/zutcpafpfixture.sh` to `zutcp/itest/Makefile.am`. Exercise the public Env/allocator path over IPv4 and IPv6. Update `zutcp/bench/Makefile.am`, `zutcp/bench/zutcpbench.cc`, `zutcp/bench/run-compare.sh`, `zutcp/bench/private-veth.sh` and `zutcp/bench/README.md` for backend selection, software smoke tests and physical-endpoint runs.

Keep the benchmark’s positional `server|client BACKEND INTERFACE` convention. For a software run, the application queries the initialized Env and passes `_loop` when selecting backend loopback. Otherwise it passes the fixture’s host interface name. Remove the unconditional ifindex check in the runner. Where Zutcp needs Linux routes and neighbors, resolve them through the real routing interface provisioned for that endpoint. In the ring fixture, keep that private routing interface separate from the packet selector. Preserve the existing two-port software wire with a separately named fixture peer when the endpoint under test opens `_loop` in the shared Env. [Transport runner](zutcp/bench/zutcpbench.cc) · [Ring fixture](zpkt/itest/zpktdkfixture.cc)

Put each AFP endpoint on its own private veth in its own namespace. For IPv4 and IPv6, disable fixture offloads for checksum inspection. Opening each AFP Nif installs a socket-owned nftables netdev ingress drop policy for its entire interface. Verify exact payloads, valid peer-observed checksums and zero TCP resets through orderly close. Capture each direction at peer ingress or at the fixture’s intermediate bridge. A bypassed send can be invisible to packet sockets on the transmitting interface. Finalization releases the policy. AFP performance runs use the same backend lifecycle. [Fixture topology](zutcp/bench/private-veth.sh)

Build `zutcp` and run `make -C zutcp/test test`. Exercise the existing runtime, Tx recovery and integration cases with AF_XDP and with DPDK when enabled. Include the Ztcp and Ztls application drivers, then run `make -C zutcp/interop test` against the independent kernel TCP peer. Diagnose and repair failures before Phase 7. [Zutcp fixtures](zutcp/itest/README.md) · [Kernel TCP interoperability](zutcp/interop/README.md)

### Phase 7 · Managed FIX and hardware benchmarks

Build and test `zfix` after Phases 2 and 3 and, on Linux, Phase 6. Wire AFP selection into `zfix/bench/zfixbench.cc` and `zfix/bench/Makefile.am`, and document it in `zfix/bench/README.md`. Run `make -C zfix/test test` and, on Linux, `make -C zfix/bench zfixbench`. The DPDK-enabled benchmark links the fixture built during Phase 5. [Benchmark dependencies](zfix/bench/Makefile.am) · [Managed FIX benchmark](zfix/bench/README.md#managed-plain-fix-over-tcp)

When checking captures for the existing `BENCH_RECOVERY=reorder` benchmark, retain its evidence rule for classifying a bare kernel RST triggered by delayed duplicate data after both FINs have been acknowledged. [Recovery capture criteria](zutcp/bench/README.md#selected-recoverycontrol-runs)

#### Common comparison

For hardware comparisons launch one server process and one client process, each with its backend and local OS interface name in the role-based CLI. Supply native PMD/EAL settings in the DPDK configuration keyed by that name. Take MAC and MTU from the selected port when the PMD owns it. Provision the endpoint’s routes and neighbors for Zutcp before the run and verify they resolve to the intended peer. Measure CPU separately in the two processes. The single-process DPDK ring fixture reports combined CPU, including its wire worker. Compare kernel TCP, AFP, AF_XDP and DPDK when enabled. Run the same client/server workload over the same physical endpoint hardware and link speed with matched MTU, message sizes, concurrency and CPU budget. AFP uses its batched socket path on the kernel-managed interface. AF_XDP uses native zero-copy where supported. DPDK uses the NIC’s native PMD. Allow backend-specific queues, offloads and thread placement within that budget. Use the private veth and ring fixtures for separately labeled software-path results.

Document an invocation for each hardware configuration in the benchmark README. Record the interface or port, loaded module, requested and effective AFP bypass at each endpoint, actual XDP mode or DPDK PMD, queue and offload settings, and all assigned service cores including XDP’s sender. Verify peer exchange before the timed run and collect timing with capture disabled. Report client request/response p50 and p99 in nanoseconds and completed requests per second over the post-warmup interval. Report whole-process user and system CPU seconds per endpoint. For each available drop sample, name its backend-specific source and interval and treat it as best-effort telemetry. Use the measurements to evaluate future changes such as `PACKET_MMAP` or additional queues. [Current benchmark measurements](zutcp/bench/zutcpbench.cc)

#### Retain or reverse each performance change

Correctness is a prerequisite for retention. If a change introduces incorrect behavior at any point, fix it and rerun the affected checks or reverse the change. Apply the performance decision only to a candidate that passes its correctness and interoperability checks.

Use the existing managed FIX benchmark. Change one optimization at a time and repeat matched baseline and candidate runs on the same hardware. Compare post-warmup request/response latency (p50, p99 and p99.9) and completed requests per second. Record both values and their signed difference (candidate minus baseline) for each latency percentile and for throughput. Lower latency and higher throughput are improvements. Treat differences within ordinary run-to-run variation as unchanged. Retain the change when both metrics improve or stay unchanged in the tested workloads. Reverse the individual change if either latency or throughput reproducibly degrades, including when the other improves. Repeat an inconclusive comparison before deciding.

| Change | Matched comparison |
| --- | --- |
| AF_XDP Tx batching | Compare scalar publication with doubling groups. Use native zero-copy where supported. Record the effective AF_XDP mode for each build and compare runs with matching mode and sender placement, with `BENCH_TX_BATCH=1` on both. Run sparse pipeline-one requests and ready bursts. Confirm in a separate diagnostic run that the burst workload exercises vector sends. |
| DPDK Tx retirement | Compare the existing scan with retirement from returned mbufs on the same native PMD, with matched descriptors and pools. Use the Phase 5 fixtures to check exact retirement and zero slot visits on an empty poll. |
| AFP qdisc bypass | Compare bypass off with bypass on at both endpoints. Check the effective settings and run sparse requests and short bursts under the same egress load. Record the competing traffic parameters and replay them for both settings. If enabling bypass degrades performance, restore the qdisc-enabled default. If bypass is unsupported, report the comparison as unavailable. |

Report the new AFP backend alongside the existing backends for context. The AFP before/after decision concerns the bypass setting. Record the correctness and interoperability results with the hardware comparisons, and identify any hardware path that could not be measured.
