# Code repairs for zpkt, zutcp and zquic

| Author | Status | Date | Code baseline |
| --- | --- | --- | --- |
| hrogers-kaldron | Ready for implementation | 2026-11-26 | `ba0c24664` |

## The Problem

During normal XDP service, the mux receive thread owns the receive ring and the mux transmit thread retires transmit completions. During ordinary stop, a third thread, the dedicated sender, runs both drains. Callers must already have quiesced service. That limits the opportunity for a race, but leaves a concrete discrepancy with the teardown contract. A repair must account for all three threads and preserve any outstanding kernel loan across a failed stop and restart. [XDP retirement](./zpkt/xdp/ZpktXDP.cc#L254) · [Packet stop contract](./zpkt/INTERFACE.md#stop-and-finalization) · [I/O teardown](./docs/IO.md#teardown)

## Detailed Implementation Plan

F08 and F17 are implemented in the working tree above the listed baseline. Start with their outstanding runtime checks. F10, F14, F15 and F20 have accepted designs. Group their implementation and verification by module as described below. The final sections give the scope of the other audit items and the decisions still needed for each open investigation. [Audit](findings.md) · [Reviewed dispositions](../../build/004_configuration_script/consolidated_review_report.md#disposition-of-each-original-finding)

### Accepted repairs

**F08 · Owner-drained callback lifetimes.** The working tree uses staged continuations. On ordinary QUIC stream reap, AppTx marks the stream retired, removes it from the index and transfers the index’s owning reference to a later AppTx turn. Previously queued producer notifications see retirement before that turn releases the stream. Link disconnect closes admission and uses the existing AppRx → AppTx drain before completing disconnect. For UDP, Rx marks the endpoint retiring so later route requests cannot post replies. Replies already posted precede the Tx teardown. Tx disables sends, cancels the retry timer, clears its rearm condition and posts another Tx turn. Once earlier timer callbacks have run, that continuation posts final endpoint and connection release to Rx. The notification, timer and route callbacks use raw owner pointers. [Teardown rule](./docs/IO.md#teardown) · [Stream reap](./zquic/src/ZquicLink.hh#L10689) · [Link disconnect](./zquic/src/ZquicLink.hh#L3836) · [UDP retirement](./zutcp/src/Zutcp.cc#L894)

**F10 · AF_PACKET telemetry.** Use primitive counters for AF_PACKET’s owner-written Rx and Tx statistics. Keep the serialized accumulator shared by status and queue views because reading `PACKET_STATISTICS` resets the kernel drop count. [Telemetry rule](../../zfix/000_session_repair/audit.md#L302) · [AF_PACKET contract](./zpkt/INTERFACE.md#L314)

**F14 · UDP multicast receive scratch.** Add a guarded build default, `ZutcpUDPMcastMatchMax`, near the other UDP limits in `ZutcpUDP.hh`, with default 64. In the multicast branch of `MxPlugin::receivedUDP`, use a local `ZuArray<ZmRef<UdpCxn>, ZutcpUDPMcastMatchMax>`. Its inline storage holds only the captured references and its compile-time capacity must be 1–65,534, the range supported by `ZuArray`. Each build must allow for that storage on its Rx stack. Collect the first matching endpoints in binding traversal order and stop when the array is full. End the iterator scope before dispatch. Hold the captured endpoints through delivery and recheck readiness at each recipient. Copy the frame for each earlier ready recipient when a buffer is available. Offer the original frame to the final captured recipient and preserve the existing raw-packet or free path if it declines. [UDP defaults](./zutcp/src/ZutcpUDP.hh#L12) · [Multicast receive](./zutcp/src/ZutcpUDP.cc#L520) · [Inline array limits](./zu/src/ZuArray.hh#L71)

**F15 · Direct QUIC header construction.** In `sendProtLongPkt`, size the header with `Pkt::longHdrLen`, select the Tx backing, and call `Pkt::writeLong` at the packet offset with the remaining capacity. Remove the temporary header and its copy. Verify Handshake output both standalone and after a coalesced Initial, along with standalone 0-RTT output. [Long packet assembly](./zquic/src/ZquicLink.hh#L9340)

**F17 · Build-time bounds.** The working tree exposes all seven bounds with their existing defaults. Each owning header declares a module-prefixed `#define` near the top, guarded by `#ifndef`, so the build can supply an override with `-D`. Use the same definitions throughout the build because some bounds affect object layout. The UDP path cache requires at least two slots, and the route notification budget must be positive. The header enforces both limits with `ZuAssert`. The passive-cache index derives from the configured capacity. Both netlink paths retain their oversized-reply checks.

| Bound | Header macro | Default |
| --- | --- | ---: |
| UDP peer paths per endpoint | [`ZutcpUDPPathCacheSize`](./zutcp/src/ZutcpUDP.hh#L12) | 8 |
| Passive TCP route cache entries | [`ZutcpPassiveCacheSize`](./zutcp/src/Zutcp.hh#L16) | 32 |
| UDP route notifications per service turn | [`ZutcpUDPRouteRxBudget`](./zutcp/src/ZutcpUDP.hh#L16) | 16 |
| TCP rtnetlink reply bytes | [`ZutcpRouteReplySize`](./zutcp/src/ZutcpIP.hh#L16) | 4096 |
| XDP generic-netlink reply bytes | [`ZpktXDPGenlReplySize`](./zpkt/xdp/ZpktTx.hh#L16) | 8192 |
| QUIC ordinary peer ACK ring slots | [`ZquicAckPubSlots`](./zquic/src/ZquicLink.hh#L13) | 64 |
| QUIC stream Tx admission default | [`ZquicStreamDefltTxQueueMax`](./zquic/src/ZquicStream.hh#L13) | 4096 |

**F20 · Field layout and declaration alignment.** In `PathSend`, put the three 64-bit fields before `bytes` and `accepted`, and update constructor initializer order. In `AckSnapshot`, move `level` after the wider members and adjust any order-dependent initializers. In `UdpCxn`, use a local timer type alias to align `m_retryTimer` with the surrounding Tx declarations. Preserve owner grouping and cache-line alignment. [PathSend](./zquic/src/ZquicLink.hh#L3265) · [AckSnapshot](./zquic/src/ZquicLink.hh#L75) · [UDP members](./zutcp/src/ZutcpUDP.hh#L62)

### UDP routing and withdrawn findings

- Multicast Tx uses the selected Nif and requires a concrete source IP from the bind address or multicast-interface option. A wildcard source (`0.0.0.0` for IPv4) cannot supply the packet source. Direct frame construction is in `ba0c24664`. [Multicast path](./zutcp/src/ZutcpUDP.cc#L28)
- **A2 is withdrawn.** On a live unicast cache miss, Tx asks Rx to query the OS for the route and next hop, then resumes on Tx. This lookup is accepted. The working tree sets the socket receive timeout to **1 ms per netlink receive**. [Unicast handoff](./zutcp/src/ZutcpUDP.cc#L200) · [Receive timeout](./zutcp/src/ZutcpIP.cc#L222)
- **F02 is withdrawn.** Dequeue returns credit and resumes the pending TCP send at its original offset. **F04 is withdrawn.** Zutcp is the only current production AF_PACKET transport caller and already bounds pending work between polls. [F02 and F04](../../build/004_configuration_script/consolidated_review_report.md#disposition-of-each-original-finding)
- **F03 is withdrawn.** The UDP callback measurements are recorded as historical evidence. [Verification record](./repair-results.md#withdrawn-finding)
- The multicast receive scheduling concern is withdrawn. F14 covers recipient snapshot storage and its configured limit. [F14](findings.md#L43)

### Implementation batches and checkpoints

**QUIC · F08, F15, F17 and F20.** F08 and F17 are present in `ZquicLink.hh` and `ZquicStream.hh`. For F15, change `sendProtLongPkt` in `ZquicLink.hh`. Compute the required packet size before selecting the backing. Preserve the selected CID values and packet length across allocation, the runtime-generation check after allocation, and the capacity available after the coalescing offset. Encode the header once at that offset, then encode the packet number and protect the payload using the encoded header length. Apply the F20 field and initializer ordering in that same header. [Assembly](./zquic/src/ZquicLink.hh#L9340) · [Header sizing and encoding](./zquic/src/ZquicPacket.cc#L270)

Run the stream producer-credit tests, including ordinary reap with the last caller reference dropped. Check decoded standalone and coalesced Handshake and standalone 0-RTT output, preservation of the preceding Initial, and short-buffer refusal. Run the ACK publication tests for ring pressure and reset and the owner-layout tests after reordering the fields. Reuse the existing cases and extend the stream fixture only for missing wire assertions. [Stream and packet tests](./zquic/test/ZquicStreamTest.cc) · [ACK publication](./zquic/test/ZquicAckPublishTest.cc) · [Layout](./zquic/test/ZquicLayoutTest.cc)

**Packet providers · F10 and F17.** In `ZpktAfpNif.hh` and `ZpktAfpNif.cc`, use owner-written `uint64_t` values for `m_rxPackets`, `m_rxBytes`, `m_rxDiscard`, `m_txAccepted`, `m_txBytes`, `m_txRetired` and `m_txRetiredBytes`. Update initialization, increments, and reads in both telemetry views. Preserve synchronization for `m_pending`, which controls completion handling, and for `sampleDrops()`, which accumulates reset-on-read kernel statistics. F17’s XDP generic-netlink receive buffer already uses its guarded byte limit. [AF_PACKET declarations](./zpkt/afp/ZpktAfpNif.hh#L105) · [Queue and status views](./zpkt/afp/ZpktAfpNif.cc#L554) · [XDP reply](./zpkt/xdp/ZpktTx.cc#L90)

Check per-direction packet and byte totals after Rx delivery, Tx acceptance and Tx retirement. Read the queue and status views successively and verify a kernel drop is counted once. Verify per-run software counts reset on restart. Run the XDP netlink decoder cases. [AF_PACKET instance fixture](./zpkt/test/ZpktAfpInstanceTest.cc#L594) · [XDP offload fixture](./zpkt/test/ZpktOffloadTest.cc)

**Native UDP · F08, F14, F17 and F20.** F08’s route and timer callbacks are in `ZutcpUDP.cc`, with the retirement sequence in `Zutcp.cc`. Implement F14 in `ZutcpUDP.hh` and `ZutcpUDP.cc`. For F20, declare a private `Timer` alias for `ZmScheduler::Timer` and align `m_retryTimer` with its Tx peers in `ZutcpUDP.hh`. The cache, route-monitor and reply-buffer limits in the F17 table are already wired into these paths. [UDP header](./zutcp/src/ZutcpUDP.hh) · [Receive dispatch](./zutcp/src/ZutcpUDP.cc#L500) · [Retirement](./zutcp/src/Zutcp.cc#L894)

Extend the two-endpoint multicast fixture to create a limit-plus-one case. At the default, compare the identities and order of the first 64 captured endpoints with the delivered sequence when all are ready. Exercise one match, exactly the limit, and an earlier recipient closing or rearming a later recipient. Check original-frame disposition, copy exhaustion and frame returns using the existing counters. Drive expected counts from the configured cap so the fixture can run with an override. For F08, exercise close with a retry already posted to Tx and with a unicast route request or reply in flight. Queue a continuation on the owning shard to establish ordering and check that disconnect completes once without another send or rearm. [Multicast fixture](./zutcp/test/ZutcpRuntimeTest.cc#L540) · [UDP lease and timer fixture](./zutcp/test/ZutcpUDPLeaseTest.hh) · [UDP integration fixture](./zutcp/itest/zutcpudptest.cc)

**Verification status at handoff.** Syntax checks passed for the F08 sources and QUIC fixture. The F17 header checks accepted cache size 2 with route budget 1 and separately rejected size 1 and budget 0. All seven overrides were exercised by syntax checks. The packet suite passed 31 tests during F17 work. The transport rebuild was stopped, so the native TCP and QUIC runtime suites remain pending for the current tree. Record the actual module and fixture results after each implementation batch.

### Additional repairs from the audit

| Finding | Implementation scope and checkpoint |
| --- | --- |
| F01 · XDP stop | In `beginStop`, close admission and fence the dedicated sender. Post ingress quiescence and the bounded Rx drain to mux Rx. When Rx drains, post completion retirement to mux Tx. Resume each bounded drain on its owner. Route the already-exited sender and failed-start paths through the same owner sequence. Preserve callback completion, deadline, outstanding loans and the restart check against the retained completion queue. Exercise idle stop, partial start, an outstanding loan and restart with the same backing. [Lifecycle](./zpkt/xdp/ZpktXDP.cc#L254) · [Contract](./zpkt/INTERFACE.md#stop-and-finalization) · [Packet fixture](./zpkt/itest/zpktpackettest.cc) |
| F12 · Completion storage | **Ready for implementation.** Replace the raw completion array in `PoolSet` with named Z heap storage (`Zpkt.Afp.Completions`). Allocate it once after pool preparation, using the validated completion capacity. Delegate exhaustion to `ZmHeapFail` and remove the completion-specific null check and `ENOMEM` return. Release the storage in `final()` after outstanding slots retire. Verify capacity, completion retirement, finalization and reuse. [PoolSet](./zpkt/afp/ZpktAfpPool.hh#L127) · [Provisioning](./zpkt/afp/ZpktAfpPool.cc#L239) · [Heap failure policy](./zm/src/ZmHeap.hh#L52) · [Pool fixture](./zpkt/test/ZpktAfpPoolTest.cc) |
| F16 · DPDK completion scheduling | Replace the module-owned `scheduled` word with a cache-line-aligned, zero-initialized `ZmAtomic<unsigned>` and its acquire/release exchanges with `xch`. Preserve DPDK placement construction, ring publication, clear/recheck ordering and exactly-once rescheduling. Run the return-race fixture across the clear and recheck points when DPDK is enabled. The standalone sequentially consistent fences belong to separate protocols. [DPDK pool](./zpkt/dpdk/ZpktDpdkPool.cc#L47) · [Atomic operations](./zm/src/ZmAtomic.hh#L356) · [Race fixture](./zpkt/itest/zpktdkpackettest.cc#L650) |
| F18 · Naming and declarations | Apply the four identifier renames, macro naming fixes, dispatch-helper renames, and template-independent declaration moves at the sites listed in F18. Update each definition and its callers together. Verify fixture registration, macro call arity and CRTP dispatch with the owning module’s build and tests. [Exact declarations and fixture paths](findings.md#L53) · [Style rules](./docs/STYLE.md) |
| F19 · Traversal scope | Narrow the AF_PACKET pool iterator to validation and each QUIC control iterator to its own traversal. Cache invariant lengths in the cited DPDK/XDP loops and decode the UDP destination port once. Preserve QUIC control emission order, pool publication order and UDP parse failure behavior. [Five source sites](findings.md#L55) |

### Evidence needed before choosing a repair

These investigations can proceed independently of the implementation batches. The reviewed dispositions describe the source and affected callers for each item. [Disposition table](../../build/004_configuration_script/consolidated_review_report.md#disposition-of-each-original-finding)

| Finding | Decision criterion |
| --- | --- |
| F05 | For each no-progress stop retry, identify the external event that permits progress and the notification or deadline that can resume the owner. |
| F06 | Identify who releases each QUIC link and AF_PACKET resource, who owns final application notification, and when the last writer drains. |
| F07 | Identify the packet API caller that consumes synchronous native error detail. Preserve scalar statuses and vector accepted-prefix semantics. |
| F09 | Check the callers of stream `fin()`, the packet backend entry contracts, and which readiness transition publishes the route monitor’s initialized state. |
| F11 | Establish whether a consumer needs structured native loader errors and which formatting belongs at the presentation boundary. |
| F13 | Preserve the unique Env name index, identity-based removal and concurrent external references. Check the example handoff queues separately. |
| F21 | Establish the allowed lifetime of the deferred TCP log label and whether the existing QUIC owned-capture pattern satisfies that contract. |
| F22 | Check byte-span construction against the actual ALPN pointer type, overload selection for the server’s CRTP disconnect call, and the narrow Tx-owned query needed for UDP route validity. |
| F23 | Preserve synchronous fatal output and fixture standard streams. Compare the summary reader’s buffer with the longest line its producer emits. |
| F24 | For the pool fixture, identify a signal that observes both lease returns. For ACK and persist tests, distinguish owner progress from elapsed protocol time. |
| F25 | Verify that the presence representation accepts all-zero token bytes and that invalid input or generation failure preserves the previous valid value. |
| F26 | Consider sharing pool recycling only if fixed backing, overlay layout and exhaustion semantics survive. Check netlink reply types and wire-reader contracts separately. |

## Rebuilding impacted modules

Batch changes by directly modified module, use the current build configuration, reuse build artifacts, and share one eight-job make jobserver across concurrent builds. Follow phase 4 for `zquic`, phase 5 for `zpkt`, and phase 6 for `zutcp`. When both packet and native transport modules change, complete phase 5 before phase 6. Rebuild a downstream dependent only when the batch changes that module directly. [Rebuild procedure](./REBUILD.md)

For each selected phase, run its module build and unit suite. Phase 5 also runs the packet integration fixtures. Phase 6 runs the native integration fixtures and independent kernel TCP interoperability suite. Include DPDK coverage when enabled in the current configuration. Record the module, fixtures and any failures against the finding IDs before calling the batch complete. [Packet integration](./zpkt/itest/README.md) · [Native transport integration](./zutcp/itest/README.md) · [Kernel interoperability](./zutcp/interop/README.md)
