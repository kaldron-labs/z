# Zutcp design options and AF_XDP precedents

* **Author:** hrogers-kaldron
* **Date:** 2026-11-08
* **Purpose:** Historical alternatives and implementation precedents for [the finalized plan](zutcp_plan.md). Architecture and detailed planning are complete. The selected contracts in that plan supersede earlier proposals, pending-selection wording and superseded decisions retained here; this document defines no outstanding implementation-planning task.

## Existing implementations to study

The author directs that Yasukata's work receive more weight than the other references. Use `iip`, `iip-af_xdp`, and `bench-iip` as the primary implementation precedents when evaluating backend boundaries, buffer handling, receive-loop progress, and kernel-stack coexistence. Use libxdp and Linux documentation to check API requirements and the other examples/selftests to cross-check behavior and test coverage. This priority does not replace the required Zquic copy-and-rename starting point or the accepted Z framework ownership and scheduler rules. It does not select an external dependency or authorize copying an external TCP stack.

| Reference | Verified mechanism | Relevance and limit |
| --- | --- | --- |
| [libxdp](https://github.com/xdp-project/xdp-tools/blob/main/lib/libxdp/README.org), [ring helpers](https://github.com/xdp-project/xdp-tools/blob/main/headers/xdp/xsk.h) | UMEM/socket lifecycle, producer reserve/submit, consumer peek/release, wakeup checks, and XDP program attachment | A candidate dependency inside Zpkt. It does not supply TCP, ZmScheduler integration, or a complete routing/neighbor policy. |
| [xdpsock example](https://github.com/xdp-project/bpf-examples/blob/main/AF_XDP-example/xdpsock.c), [instructions](https://github.com/xdp-project/bpf-examples/blob/main/AF_XDP-example/README.org) | Receive/drop, transmit, L2 forwarding, completion recycling, polling and busy-poll configurations | Concrete packet-path and measurement examples. Its queue-level redirect program is not a per-connection kernel-coexistence policy. |
| [iip AF_XDP backend](https://github.com/yasukata/iip-af_xdp/blob/master/main.c) | Separate packet backend, ring servicing, buffer references, need-wakeup handling, and a receive/stack/application loop with timed waiting | A reference for separating the TCP implementation from packet I/O. Its thread and macro interfaces are not the Z framework API. |
| [bench-iip, kernel sharing section](https://github.com/yasukata/bench-iip/blob/master/README.md#optional-sharing-a-network-interface-with-the-kernel-space-network-stack) | An XDP classifier directs a chosen TCP destination port to AF_XDP and passes other packets to the kernel; instructions connect sockets to its XSK map | A direct precedent for same-NIC coexistence. The example's fixed IPv4 offsets and single selected port are insufficient as a general production parser or active-client endpoint policy. |
| [Linux v6.12 veth fixture](https://github.com/torvalds/linux/blob/v6.12/tools/testing/selftests/bpf/test_xsk.sh), [xskxceiver](https://github.com/torvalds/linux/blob/v6.12/tools/testing/selftests/bpf/xskxceiver.c) | AF_XDP tests on paired veth interfaces, ring behavior, polling, busy-poll and packet validation | A reproducible starting topology for independent Zpkt tests. Version-pinned links avoid depending on the current location of moving kernel selftests. |

These sources provide mechanisms, not evidence that their performance or correctness transfers automatically to Zutcp. No external code has been built or run for this investigation. Selecting a library dependency and copying source are separate decisions; any copied source needs license review and attribution.

## 1. Intermediate establishment and demultiplexing

**Decision:** The author selected OQ-1.A in the plan: transport parameters directly in plaintext Initial payloads, with Initial/ACK-bearing Initial response/ACK establishment. The options below are historical alternatives; Option B is not selected.

The first deliverable stays neither QUIC nor TCP. Remove encryption and TLS completely; do not replace them with a null cipher or retain a TLS dependency disguised as an unencrypted mode. The copied server currently calls `initTLS_()`, `startHandshake_()`, and `markEstablished_()` in [ZquicSrvLink.hh](../../../zquic/src/ZquicSrvLink.hh). Deleting these requires a replacement establishment trigger.

### Option A: Minimal plaintext setup exchange

Keep the copied packet/frame structure, connection IDs, packet-number ACKs, and one stream. Carry a small plaintext setup exchange through the existing Initial/bootstrap path, conveying connection identity and only the transport parameters still needed by the copied implementation. Retransmit setup through the retained timers. Exchange data in the existing UDP-shaped envelope carried by Zpkt; generate and verify a nonzero UDP checksum rather than relying on removed packet authentication for accidental-corruption detection.

This exercises connection acceptance and the copied recovery machinery without introducing SYNs or TCP sequence numbers. It requires a small intermediate control format that will later be deleted. It fails if removed TLS state still gates packet processing, parameter delivery, or transmission; enumerate and eliminate those gates. Packet numbers, header lengths, and integrity coverage also need an explicit plaintext format after header protection and authentication tags disappear.

### Option B: Fixed setup parameters with implicit acceptance

Configure matching transport limits in the two test applications. Send an unencrypted initial packet using retained connection IDs; the server accepts it and replies, establishing the connection without parameter negotiation. Retain ordinary packet ACKs, stream transport, and the same checksummed UDP envelope.

This reduces temporary negotiation code but tests less of setup behavior. It fails when peer parameters differ, so mismatches must be diagnosed rather than silently interpreted. Define the client completion event and duplicate-initial behavior explicitly. Neither option is TCP Fast Open; Fast Open arrives in the TCP conversion stages.

## 2. Traffic selection and kernel coexistence

**Decision:** The author selected alignment with Yasukata's work: kernel-configured addressing on the same NIC and selective XDP redirection, passing other traffic to the kernel. The separate-address alternative is not required by the selected model. Concrete endpoint reservation, active-open neighbor handling, and lifecycle behavior remain to be specified; the options below must not be read as approval of an unchosen reservation mechanism.

**Subsequent decisions:** Shutdown follows the Z framework's three-phase asynchronous I/O teardown. OQ-2.1.B selects operator-reserved server ports and a client-port range, excluded from kernel automatic allocation with `ip_local_reserved_ports`; explicit binds and overlapping user-mode assignments are prohibited by deployment policy. Placeholder bound sockets are not selected. See the stable OQ-2 sub-IDs in the plan for remaining choices; these supersede the earlier broad alternatives below.

**Further selections:** OQ-2.2.B uses static kernel neighbor entries; OQ-2.3.A classifies local address/protocol/port endpoints and leaves connection demultiplexing in Zutcp; OQ-2.4.A retains endpoint-level discard exclusion during teardown. Earlier dynamic-neighbor, per-flow-classifier, and tombstone alternatives are not selected.

Both options use an XDP classifier to redirect owned data traffic and pass other traffic, including kernel neighbor discovery, to the kernel. Build on bench-iip's demonstrated classification mechanism, extended for actual header lengths, supported address families, listener addresses, active-client tuples, and NIC queue mapping. A listener policy must handle new peers; an exact established-flow map alone cannot accept connections.

### Option A: Share an IP address with endpoint reservations

Maintain listener and active-flow ownership maps. Reserve selected local ports against kernel allocation using a deliberately specified control-plane mechanism; a non-listening bound kernel socket is a candidate to evaluate, not a complete answer by itself. Install steering before publishing the endpoint or sending the first packet. On close, keep the required late-packet policy through transport retirement before releasing the reservation.

Read routes and neighbors from the kernel and monitor changes. Provide an explicit way to request kernel neighbor resolution; merely querying a neighbor table does not populate it. [Rtnetlink](https://man7.org/linux/man-pages/man7/rtnetlink.7.html) exposes route and neighbor management.

This preserves shared addressing and normal host services but adds coordination. It fails if kernel and Zutcp can claim the same endpoint or if steering gaps send live user-mode packets to kernel TCP. BPF-map misses and XSK unavailability need a lifecycle policy; passing an owned connection's packet to kernel TCP can produce an unwanted response.

### Option B: Separate kernel-configured local IP for Zutcp

Use another address on the same NIC, with normal kernel address/neighbor services retained. Redirect the owned transport traffic for that address while leaving other traffic on the kernel path. Allocate its application ports within the Zutcp ownership domain.

This simplifies classification and operational separation. It still requires ownership enforcement: the kernel knows the address and must not independently allocate conflicting endpoints. It fails where an extra address is unavailable or software assumes a single local source address. Neither option requires a separate NIC.

## 3. AF_XDP rings, ownership, waiting, and scheduler integration

The author selected OQ-3.1.B: implement AF_XDP socket setup, mappings, ring access, memory ordering, and driver wakeups directly inside Zpkt without libxdp `xsk_*` lifecycle/ring helpers. OQ-3.2.A selects separately sized Rx and Tx frame reserves, potentially within one UMEM, with explicit cross-shard returns and no shared-reserve borrowing. BPF loading remains a separate choice. The proposed packet API, scheduler wakeups, and byte-to-descriptor size mapping are subject to author review. ZmRing's `cpuset` is a memory-placement control; worker affinity is configured separately through the scheduler.

Library choice remains open: wrap libxdp's lifecycle and inline ring helpers inside Zpkt, or implement the same kernel ABI directly with libbpf for program loading. The former reduces AF_XDP setup code and adds a library dependency; the latter gives direct control but makes this repository responsible for more setup and compatibility work. Neither replaces the accepted ZmRing configuration or ZmScheduler integration.

The common proposed ownership contract is Rx owns RX/FILL; Tx owns TX/COMPLETION. Retained receive buffers return frames through an explicit recycler after their final use. Consuming an RX descriptor does not make its payload reusable. A TX completion permits DMA backing retirement but does not acknowledge TCP bytes; retransmission data remains owned until the transport releases it. Use bounded pools and report exhaustion without an unbounded overflow queue.

### Option A: Separate receive and transmit buffer reserves

Partition UMEM storage into Rx and Tx reserves, with clear ring owners and cross-shard return paths. Preserve retained payload owners; packet construction writes final output into the Tx reserve. Refill receives only from frames actually returned.

This isolates receive capacity from outstanding transmission work. It can fail through a poorly sized partition even when the other reserve has free capacity. Size and test each reserve under retained receive data and stalled Tx completions.

### Option B: Shared buffer reserve with explicit quotas

Use a shared free-frame allocator with bounded per-direction quotas and cache ownership. Keep AF_XDP ring access single-owner despite sharing storage.

This improves capacity flexibility but adds allocator contention and quota logic. It fails if long-lived receive slices or retransmissions consume the frames needed for ingress progress. Prove a minimum receive reserve under the worst retention case.

For either option, follow [ZiEventLoop](../../../zi/src/ZiEventLoop.cc) for scheduler-slot ownership and wake-function registration and [ZiLog](../../../zi/src/ZiLog.cc) for consuming, retiring, and draining queued work. Process bounded packet batches, check scheduler wake requests even under continuous traffic, and return through a continuation so queued work and timers run. The same bounded servicing applies in `ll(true)` mode; spinning is not permission to monopolize scheduler execution.

Use `size`, `ll`, `cpuset`, `spin`, and `timeout` consistently with ZmRing. In ordinary mode, wait only after the configured spins, with a race-safe readiness recheck and a wake mechanism that interrupts the wait. Distinguish application spinning from driver progress: AF_XDP need-wakeup and NAPI busy-poll requirements still apply. Request zero-copy without obstructing supported NIC-driver operation; actual kernel-side copying is out of scope. Do not force copy mode for veth or impose an additional hardware-capability gate. [AF_XDP documentation](https://docs.kernel.org/networking/af_xdp.html) describes ring and wakeup requirements.

## 4. Required versus optional extensions

**Decision:** The author selected OQ-4.B. Negotiate peer extensions optionally; do not refuse establishment for absent SACK/timestamps. Implement cumulative-ACK recovery without SACK and timestamp-free handling without timestamps. Use RACK-TLP with SACK, scale-zero windows when scaling is absent, and ordinary establishment when Fast Open is unavailable. The mandatory-extension profile below is a considered, unselected alternative.

### Option A: Require SACK and timestamps

Offer window scaling and negotiate ECN and Fast Open when supported; accept their absence. Generate and process DSACK without expecting every peer to generate it. Use RACK-TLP for SACK connections, retaining the required timeout and persist mechanisms.

This narrows recovery behavior and supplies PAWS on every accepted connection. It fails to connect to peers that disable or lose either required option; these are deliberate profile exclusions that must have actionable diagnostics.

### Option B: Negotiate all extensions without mandatory peer options

Use the same modern mechanisms when negotiated. Add cumulative-ACK recovery when SACK is unavailable and timestamp-free RTT handling when timestamps are absent.

This supports a broader peer population but adds implementation and test paths. It fails if fallback behavior is treated as an untested slow path. RACK-TLP itself requires SACK; it cannot simply be enabled on every connection. [RFC 8985](https://www.rfc-editor.org/rfc/rfc8985.html).

Fast Open must have ordinary-handshake fallback in either profile. Its inclusion does not mean every FIX order should be submitted as early data: applications must control which bytes are eligible. [RFC 7413](https://www.rfc-editor.org/rfc/rfc7413.html) describes possible SYN-data replay.

## 5. Ztcp/Ztls interface and callback order

**Superseded by OQ-5 decision:** Do not modify ztcp or ztls. Zutcp implements the new ZiMxPlugin interface in zi/src/ZiMultiplex.hh/.cc and is installed on mx before start. Use its existing allocator, lifecycle, listen/connect/UDP, connection-context/send, rx/wake/rxQuantum, and inherited telemetry contracts. The two adapters proposed below and earlier Hub::utcp switch are historical alternatives, not the selected plan. Exact internal native stream publication is implementation work under those existing contracts.

Retain the author's native Zutcp link/stream API. Adapt it beneath Ztcp/Ztls rather than moving application parsing to a new interface. Existing Ztcp and Ztls connection wrappers derive from `ZiConnection`; their assumptions about contexts, socket identity, ownership, and error delivery require an explicit backend contract.

### Option A: Common connection operations with backend objects

Define the narrow operations used by the upper layers: connect/listen, owned receive delivery, retained send, completion/error reporting, half-close, and teardown. Select the implementation once at Hub initialization. Map the sole Zutcp stream into that contract.

This centralizes lifecycle behavior but may add indirect calls and change existing connection types. It fails if the abstraction assumes every backend owns a kernel socket or collapses local send completion and remote acknowledgment.

### Option B: Separate adapters selected at Hub initialization

Keep concrete kernel and Zutcp connection adapters in a tagged representation or selected operation table. Preserve concrete backend behavior while presenting the same upper callbacks. Fix selection for the Hub lifetime.

This permits specializing hot operations but risks duplicate lifecycle logic. It fails when error, reconnect, or buffer-lifetime behavior diverges between adapters. Measure any dispatch cost before broadening the abstraction.

For ordinary establishment, either publish `streamed()` before `connected()` so sends are available in the established callback, or call `connected()` first and publish `streamed()` immediately afterward, requiring applications to wait for the latter before sending. The first exposes stream existence before connection readiness; the second complicates established-callback sends. In both cases the stream must be usable on its owning shards before advertised use. The already accepted Fast Open exception permits stream/data callbacks before `connected()` and is unchanged.

## 6. Conversion stages and file inventory

Both routes begin with independently tested Zpkt, then the mandatory verbatim Zquic copy and global case-preserving rename, excluded-feature deletion, and working intermediate-protocol veth client/server. No TCP mechanisms belong before that acceptance point.

### Option A: Convert internal state before switching the wire

Introduce TCP byte-sequence accounting, receive-window state, and a SACK scoreboard incrementally behind the intermediate protocol. Keep an explicit temporary translation from its packet ACKs. Switch packet encoding and establishment together when the TCP state is testable; then add the selected recovery and option behaviors.

This tests internal changes on the working peer pair but incurs temporary translation code. It fails if translation masks TCP-specific ambiguity, SACK reneging, or retransmission behavior. Require independent TCP state-machine tests before wire conversion and remove the translation at the switch.

### Option B: Establish a minimal TCP wire slice after the intermediate milestone

Add TCP header/checksum handling and establishment with basic reliable delivery, testing against the paired client/server and a kernel peer. Extend it with window scaling, timestamps/PAWS, SACK/DSACK, RACK-TLP, ECN, and Fast Open. Each step includes the fault behavior and option combinations it introduces; timeout recovery and zero-window progress cannot be deferred past a milestone claiming reliable delivery.

This obtains real-peer feedback earlier but changes more at the first TCP step. It fails if mixed QUIC/TCP assumptions survive the switch. Keep the previous intermediate milestone reproducible in version history rather than supporting it as a permanent second protocol.

For either route, derive the exact copied file list from the source tree at implementation planning time. Inventory Zquic source, test, example, documentation, and module build inputs before renaming. List top-level `Makefile.am`, `configure.ac`, `z.config`, any necessary `m4` additions, Zutcp's ZiMxPlugin implementation, and external fixtures validating unchanged Ztcp/Ztls applications separately. OQ-5 excludes changes within ztcp/ztls. Determine the actual location of QIR-owned inputs before proposing deletions; do not delete unrelated Zhttp functionality. Assign each file to a milestone and its verification. A complete file-by-file inventory belongs in Detailed Implementation after architecture choices are settled.

## 7. Performance criteria and measurement

Both options use kernel and user-mode runs through the same Ztcp/Ztls-facing workload, equal message sizes, the same offered load and connection counts, documented core/IRQ placement, and recorded NIC/kernel/backend mode. Measure actual application round trips and delivered message rate, including p50, p99, p99.9, retransmissions, drops, and CPU consumption. A request/response echo is a transport benchmark, not a claim to measure a venue's business processing time. Use open-loop load as well as ping-pong so overload is visible. Veth establishes functionality; two-host Ethernet establishes physical-path performance.

### Option A: Set numeric acceptance thresholds before implementation

Measure the current kernel path first, then agree maximum tail latency, minimum sustained message rate, and CPU budget for selected workloads. Judge the final implementation against those numbers.

This makes acceptance explicit but requires access to representative hardware now. It fails if selected thresholds describe an unrepresentative host or omit burst and saturation behavior.

### Option B: Establish the benchmark first, then set thresholds after baseline runs

Approve the harness, message distribution, resource accounting, and run protocol first. Record repeatable kernel baseline distributions and variability, then agree required improvement before optimizing the TCP implementation.

This avoids inventing numbers but leaves numerical acceptance pending. It fails if thresholds are chosen after seeing final Zutcp results. Fix them before optimization and retain baseline raw data.

## Decisions still required

OQ-3 is architecturally resolved. OQ-3.7 requires requesting zero-copy and ensuring our implementation does not obstruct it when the driver supports it. Actual kernel-side copying/capability selection is out of scope. The earlier mandatory capability check and fail-initialization policy is withdrawn as an over-interpretation. Keep the veth milestone without forcing copy mode. Earlier OQ-3 gates are historical and superseded; capacity/default/binding declarations belong in Detailed Implementation.

OQ-3.6 is resolved by ZiEventLoop integration with `rxQuantum`, the configurable maximum Rx packet count per servicing turn before scheduler re-entry, analogous to epollQuantum in ZiMultiplex.cc. This supersedes earlier references to wake/re-entry mechanics as an architectural choice. Apply rxQuantum across batches and retain servicing progress in low-latency mode. Only OQ-3.7 remains architecturally open within OQ-3; the default, validation, and code declarations belong in Detailed Implementation.

The author specifies 1:1 Zutcp buffer/packet granularity and packet-buffer retransmission from wire skip=0, including headers; length may truncate a resend. This supersedes earlier suggestions of arbitrary skip-based interior retransmission. Packet-level ACK/loss details remain in OQ-6 without reopening that granularity.

The author also selects bracketing-packet recovery for byte intervals that do not align with original packets: retransmit the retained covering buffers and permit duplicate edge bytes. Byte-range ACK/SACK accounting and backing retirement remain necessary; they do not require byte-range transmission. Zquic's splitting/repacketization behavior is not selected for Zutcp.

OQ-3.4 is now resolved: fixed UMEM backing, no builtin Zi::IOBuf payload storage, ZiTxStream rollover within capacity, fatal internal error on attempted Tx growth beyond initial capacity, and no Rx packet growth. Earlier descriptions of adapter architecture as unresolved are superseded; concrete allocator/recycler declarations remain for Detailed Implementation. OQ-3.5 is resolved by dependent use of ZiTxStream's existing allocation/submission/flush/failure contracts; backend hooks and completion retirement are implementation details. Only OQ-3.6 and OQ-3.7 remain open within OQ-3.

Reuse Zi::IOBuf's existing per-buffer metadata and allocator contract; no duplicate metadata wrapper or placement decision is required. The UMEM allocator derives frame identity from the backing address and owns reserve/free-frame accounting.

The author selected the non-sharded ZmHeapCache alloc_()/free_() intrusive free-slist algorithm for recycling, overlaying its next pointer on unused payload backing. Separate Rx/Tx reserves retain separate contended heads. Cross-shard final release publishes directly to the original reserve's slist, superseding suggestions of separate return queues; AF_XDP rings remain single-owner. Do not introduce an extra per-frame node or heap-growth fallback.

Subsequent OQ-3.4 clarification selects existing compile-time IOBuf geometry and mx rxBufSize/txBufSize for user-mode reserve counts, and requires mx for both zpkt and zutcp scheduler integration. This supersedes proposals for independent UMEM geometry or pool-count configuration. The draft distinguishes user-mode count interpretation from existing kernel socket-buffer byte semantics. Adapter/recycler declarations and descriptor-capacity mapping remain implementation details.

The author also selected OQ-3.3.B: direct BPF syscall loading/map setup and kernel attachment/lifecycle handling. This supersedes earlier references to the loading mechanism as unselected. Subsequent decisions resolve OQ-3.4 and OQ-3.5 as recorded above.

For each remaining decision, first explain how Yasukata's implementation addresses the issue, then identify the changes required for ZmScheduler, separate Rx/Tx ownership, retained Z buffers, and the single-stream Zquic-derived transport. Present other approaches where they resolve a concrete limitation of that precedent. Do not treat an illustrative port classifier or benchmark configuration as a complete production policy without examining its limitations.

OQ-1.A, OQ-2.1.B/OQ-2.2.B/OQ-2.3.A/OQ-2.4.A, and OQ-3.1.B/OQ-3.2.A are selected, as recorded in the plan. Other options remain unselected. Complete remaining choices one at a time and incorporate them into the Technical Plan.
