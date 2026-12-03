# Zutcp: user-mode TCP starting from Zquic

* **Author:** hrogers-kaldron
* **Date:** 2026-11-08
* **Status:** Working hypothesis; clarification in progress. Goldfish review has not started.

## Overview

Create `zutcp`, starting from `zquic`, to provide user-mode TCP for short FIX order, execution, and market-data messages. The target workload is streams of messages individually small enough to fit in one Ethernet packet. The performance hypothesis is that bypassing the kernel TCP data path reduces syscall and stack overhead, improving latency and throughput. Measurements must establish the benefit; fitting a message in a packet does not remove TCP byte-stream framing requirements.

Applications continue to use unchanged `ztcp` and `ztls` through ZiMultiplex. Zutcp implements the new ZiMxPlugin interface in zi/src/ZiMultiplex.hh/.cc and is registered on mx while stopped, before start and I/O use. An mx with the Zutcp plugin supplies user-mode transport; without it, mx uses its regular kernel transport. This OQ-5 decision explicitly supersedes the earlier Hub::utcp proposal and planned Ztcp/Ztls changes. Selection remains fixed for the active mx lifetime.

## Analysis

Preserve the Zquic link/stream model and explicit Rx/Tx ownership, with exactly one bidirectional stream per TCP connection. Remove encryption, the TLS handshake, and connection migration from the transport. Applications requiring TLS continue to use `ztls` above the selected TCP backend.

The required starting point is a verbatim copy of `zquic` into `zutcp`, followed by a global rename of all Zquic identifiers and names to their Zutcp equivalents while preserving case, including `zquic` to `zutcp`, `Zquic` to `Zutcp`, and `ZQUIC` to `ZUTCP`. Complete that mechanical starting point before deleting QIR and the excluded QUIC features, including encryption, the TLS handshake, connection migration, and multiple-stream facilities. Do not substitute a selective port or a new implementation assembled from selected Zquic components for this copy-and-rename sequence.

Adapt the copied buffer, reassembly, scheduling, timer, RTT, congestion-control, and recovery structures where applicable. TCP packet encoding, sequence arithmetic, establishment, close, acknowledgment, recovery, and window handling require TCP-specific implementations. QUIC packet acknowledgment and retransmission semantics cannot be carried over unchanged.

The very first Zutcp deliverable is a working client and server communicating over a single-host `veth`/`zpkt` loopback path after the verbatim copy, case-preserving rename, and deletion of the excluded features. Make no TCP-specific protocol changes for this milestone. Wiring the copied transport to `zpkt` and making the remaining protocol work without the deleted features are necessary parts of bringing it up. The resulting intermediate protocol is deliberately neither QUIC nor TCP; TCP interoperability is not an acceptance condition for this milestone. Preserve this working client/server baseline and incrementally modify it towards TCP, validating communication at each step.

Create `zpkt` as a dependency of `zutcp` to encapsulate AF_XDP behind a normalized packet-I/O API. Provide Rx and Tx ring-buffer abstractions; integrate Rx with `ZmScheduler` following the `ZiEventLoop` integration model. Keep the transport boundary suitable for future packet-I/O implementations such as DPDK or vendor-specific facilities. Implementing those additional backends is not part of the current scope.

Build and test `zpkt` independently before integrating it into Zutcp. Its tests must exercise packet I/O without depending on the TCP implementation. Zutcp then depends on this separately validated module.

Give Yasukata's `iip`, `iip-af_xdp`, and `bench-iip` work greater weight than other external implementation references. Prioritize their backend separation, buffer handling, packet-loop progress, and kernel-coexistence mechanisms when evaluating solutions. Adapt these precedents to the accepted Z framework rules; retain Zquic as the mandatory source of the initial Zutcp copy. External API documentation and kernel selftests remain supporting references.

Use the configuration model of `ZmRing_::Params` for packet rings: `size`, `ll`, `cpuset`, `spin`, and `timeout`. Low-latency mode spins on the ring head. Preserve the familiar tuning controls rather than introducing an unrelated polling configuration model. The existing parameter defaults are size 0, low-latency mode false, an empty CPU set, spin count 1000, and timeout 1 millisecond; these describe the current ZmRing parameters, not yet an approved set of AF_XDP defaults. Backend-specific waiting and wakeups must fit scheduler execution; copying ZmRing's futex implementation is not implied.

The author identified `ZiLog.cc` as the ring-consumer precedent. Its current `work_()` acquires an entry with `shift()`, invokes the stored work, and retires it with `shift2()`; shutdown uses EOF and drains the consumer. In the inspected source it runs on a dedicated `ZmThread`, not a `ZmScheduler`. Use that consumer/lifecycle precedent together with the previously selected `ZiEventLoop` scheduler integration, which installs a scheduler wake function and runs its event loop on the configured scheduler slot. AF_XDP descriptor consumption and retirement must follow the packet-ring ownership contract rather than treating descriptors as logger function entries.

Keep ordinary kernel networking available alongside AF_XDP. Applications continue to use `ZiResolver`, `ZiIP`, and ordinary address configuration. DNS resolution does not itself settle packet steering, neighbor handling, routing, or ownership of traffic between the kernel and AF_XDP; those details remain to be specified.

Adopt Postel's Law as the input-handling posture: do not reject input solely for conformance policing. Retain checks needed for message integrity and safe protocol operation. Intentionally omit legacy or unused facilities outside the supported deployment profile. The exact required peer-negotiation profile remains open; implementing an extension does not automatically make it a connection requirement.

## Goals vs. Non-Goals

### In-Scope Goals

* Improve short-message latency and throughput relative to kernel TCP, with comparable benchmark conditions.
* Implement SACK, TCP timestamps with PAWS, window scaling, DSACK, RACK-TLP, ECN, and TCP Fast Open.
* Interoperate with kernel TCP peers within the eventual supported feature profile.
* Support two hosts connected over Ethernet and a single-host `veth`/`zpkt` loopback topology. The single-host topology is required for the first Zutcp deliverable; the exact interface/namespace arrangement remains to be specified.
* Implement Zutcp as ZiMxPlugin behind ZiMultiplex, preserving existing Ztcp/Ztls contracts without modifying those modules.
* Provide the AF_XDP packet backend in `zpkt` with scheduler integration and ring abstractions.
* Preserve repository rules for shard ownership, retained-buffer lifetime, bounded memory, and asynchronous teardown.

### Out-of-Scope Non-Goals

* MPTCP, TCP-MD5, and TCP-AO.
* Transport-level encryption or TLS handshake inside Zutcp.
* Connection migration and multiple application streams per connection.
* Changing the selected transport during the active mx lifetime.
* Modifying ztcp or ztls or adding the superseded Hub::utcp switch.
* Initial implementation of DPDK or vendor-specific packet backends.
* QIR in the adapted Zutcp module.

## Alternatives Weighed

* A Ztcp-shaped direct link/parser API was suggested. The author instead selected the Zquic link/stream model with one stream per connection.
* Deferring TCP Fast Open was suggested. The author explicitly included it in implementation scope.
* Deferring ECN was suggested, then revised after examining the existing Zquic ECN foundation. The author explicitly included ECN.
* MPTCP, TCP-MD5, and TCP-AO were explicitly excluded by the author. This is a scope choice, not a claim that these protocols are unused.
* A mandatory SACK/timestamps peer profile was suggested but has not been approved. No peer rejection policy is settled yet.
  Subsequent drafting decision: the author selected OQ-4.B, so the mandatory profile is not adopted. Negotiate the agreed extensions optionally and accept connections without them, implementing cumulative-ACK recovery and timestamp-free handling where needed.

## Key Decisions & Staging for Next Steps

### Accepted Connection and Stream Model

The application accepts a connection by returning a link from `App::accepted(...)`. The transport automatically creates its single bidirectional stream and notifies the link through `streamed(...)`; bytes are delivered to the stream's `process(RxStream &)`. The concrete TCP accept-information type remains to be designed.

Preserve the existing Zquic early-data ordering model: with accepted TCP Fast Open data, `streamed()` and `process()` may occur before `connected()`. `connected()` signals completion of connection establishment. The exact ordinary-path stream notification order remains to be specified.

### Remaining Clarification

Drafting decisions: OQ-1.A is selected, placing the surviving encoded transport parameters directly in plaintext Initial payloads and using Initial/ACK-bearing Initial response/ACK establishment. For OQ-2, follow Yasukata's kernel-configured same-NIC addressing and selective XDP redirection, passing other traffic to the kernel. Concrete endpoint ownership and neighbor/lifecycle details remain to be specified within that selected model. See [the design draft](./design_draft.md).

OQ-2 shutdown follows the three-phase asynchronous I/O teardown in `docs/IO.md` and timer teardown in `docs/FRAMEWORK.md`: stop new work, drain Rx, then drain Tx and release ownership only after dependent work and backing are retired. Endpoint ownership, active-open neighbor handling, classifier granularity, and late-packet exclusion remain separately identified choices in the draft.

OQ-2.1.B is selected: operator-reserved server ports and a client-port range, excluded from kernel automatic allocation through `ip_local_reserved_ports`. Deployment policy prohibits explicit kernel binds or overlapping user-mode ownership of those ports. Zutcp does not use placeholder bound sockets for reservation. Existing sysctl reservations must be preserved when configuring the selected ports.

OQ-2.2.B, OQ-2.3.A, and OQ-2.4.A are selected: read static kernel neighbor entries for the connected host/veth topology, classify local address/protocol/reserved port endpoints in XDP and demultiplex connections inside Zutcp, and retain endpoint-level discard exclusion during owner teardown. No implicit dynamic-neighbor fallback, per-connection BPF classifier, or per-connection BPF shutdown tombstone is selected. The draft supersedes the earlier open alternatives for these questions.

OQ-3.1.B is selected: Zpkt implements the AF_XDP socket, registration/mapping, ring access/publication, and driver-wakeup ABI directly, without libxdp `xsk_*` lifecycle/ring helpers. Yasukata's work remains the primary mechanism reference. BPF classifier loading is a separate unresolved implementation choice.

OQ-3.3.B subsequently selects direct BPF syscalls for classifier loading and map setup, with direct kernel attachment/lifecycle handling. No libbpf loader dependency or required external provisioning is selected. This resolves the earlier open loading choice; instruction packaging and resource-ownership checks remain implementation-planning details.

OQ-3.2.A is selected: separately sized Rx and Tx packet-frame reserves, with Rx owning RX/FILL and Tx owning TX/COMPLETION. Final releases across shards return frames to their owning reserve. The reserves may partition one UMEM; no shared-reserve borrowing is selected. Size and test receive retention and transmit-completion pressure independently.

The author requires zero-copy Zi::IOBuf payload flow between application and NIC. Use registered packet storage (UMEM for AF_XDP), allocate application output directly with cumulative ZiRx/ZiRxStream/ZiTx/ZiTxStream headroom/tailroom, and add framing without moving payload bytes. Current H3 already prepends its own frame header through ZiTxLayer, but current Zquic transmit protection gathers retained plaintext into a separate encrypted packet buffer. The unencrypted Zutcp adaptation must remove that separate-output requirement and submit the same payload backing, preserving DMA and retransmission lifetimes. The draft records this distinction and tests for hidden fallback copies.

The author clarified and adopted the rationale: H3 buffers precede QUIC stream packetization, and QUIC's separate output backing appropriately serves encryption and consolidation of several streams into one packet. Direct source-to-destination encryption need not introduce a meaningful penalty versus in-place encryption; no relative performance result has been measured here. Zutcp's removal of encryption and multiple streams motivates direct submission of application backing. Preserve that distinction rather than describing the QUIC implementation as having a redundant staging copy.

For OQ-3.4, inherit the existing compile-time IOBuf payload geometry and layered headroom/tailroom specification. User-mode reserve counts use ZiMxParams rxBufSize/txBufSize; no separate UMEM geometry or reserve-count scheme is selected. Current kernel socket-buffer byte semantics remain distinct from the author's selected user-mode count interpretation. Both zpkt and zutcp require mx for its scheduler and lifecycle even without using kernel UDP/TCP data-path I/O. Reuse that scheduler rather than creating another.

Header/trailer budgets are deterministic consequences of the protocol stack, not independent configuration or open architectural choices: zpkt contributes Ethernet geometry, and zutcp adds IP and TCP geometry. Accumulate these through the existing layers before allocating application output. Derive the surviving intermediate transport's framing similarly until conversion to TCP.

OQ-3.4 is resolved: UMEM-backed Zi::IOBuf instances have no builtin payload storage and retain their initial fixed registered backing. ZiTxStream bounds and rolls over jumbo output; attempting to grow an individual Tx buffer beyond its initial capacity is a fatal internal error, with no heap-growth, replacement-frame, payload-copy, or recoverable fallback. Rx buffers receive Ethernet packets as-is, have capacity derived from MTU/link geometry, and never grow. Reassembly retains packet ranges. Concrete metadata/allocator/recycling declarations remain implementation details.

Reuse the existing Zi::IOBuf metadata and allocator contract directly. No duplicate per-buffer metadata structure or separate metadata-placement decision is needed. Derive the UMEM frame identity from its backing address and registered layout; reserve/free-frame accounting belongs in the allocator. Only concrete allocator/recycling declarations remain for implementation planning.

Recycling uses ZmHeapCache's non-sharded alloc_()/free_() protocol: a contended intrusive free slist with next pointers overlaid on unused payload backing. Maintain one free list per Rx/Tx reserve, preserve the head-marker/CAS atomic ordering, and omit the sharded fast path and outer heap-growth fallback. Final release from any shard returns directly to the original reserve's free list; no separate return queue or per-frame node is needed. AF_XDP ring operations remain owner-only. A frame becomes free only after all payload references and kernel/NIC ownership retire.

OQ-3.5 is answered by dependent use of ZiTxStream: reuse its allocation, buffer submission/adoption, flush, layering, and failure contracts. Backend hook declarations and AF_XDP completion retirement are implementation work, not a separate application API decision. Keep TCP segmentation/retransmission design in OQ-6. Only OQ-3.6 and OQ-3.7 remain open within OQ-3.

OQ-3.6 is subsequently resolved: use the ZiEventLoop scheduler-integration reference, with `rxQuantum` as the configurable maximum number of packets read on Rx before re-entering the scheduler loop so other work can run. The name follows epollQuantum in ZiMultiplex.cc; rxQuantum counts packets. Count across batches per servicing turn, including low-latency continuous traffic, and resume pending reception through the established integration. The default, validation, declarations, and wake/re-entry code belong in implementation planning. Only OQ-3.7 remains open within OQ-3.

OQ-3.7 is resolved by the author's clarified scope: zpkt and zutcp must request zero-copy from the kernel and must not obstruct it, so supported NIC-driver zero-copy can occur. Actual kernel-side copying/capability selection belongs to the kernel and NIC driver and is out of scope. The earlier force-XDP_ZEROCOPY, verify-capability, and fail-initialization policy was an over-interpretation and is withdrawn. Do not force copy mode for veth; keep the required functional milestone under the same request-without-obstruction contract. Capacity mapping/defaults and device bindings are implementation details. OQ-3 has no remaining architectural choices.

Retransmission clarification: the buffer-to-packet relationship is 1:1. Retain and retransmit whole packet buffers, with wire skip=0 so headers are included and can be updated before resubmission. Length may truncate a resend if needed, with matching headers/checksums. Do not introduce arbitrary interior-subrange retransmission, advance skip into payload for resend, or add a separate range API. Preserve the same backing and stable in-flight headers/address/length through NIC retirement. This supersedes the earlier skip/length sub-range suggestion.

The author selects bracketing-packet retransmission: map missing TCP byte intervals onto their retained covering packet buffers and resend those packets, allowing duplicate edge bytes. Keep byte-range ACK/SACK/retirement bookkeeping distinct from packet-buffer transmission granularity. Retain whole backing while any bytes or NIC use still require it. Do not require Zquic's stream-range splitting/repacketization mechanism, and do not rely on an intermediary to satisfy recovery.

* Scheduler execution details under the accepted ZmRing parameter model: backend waiting and wakeups, thread allocation, and fairness between packet work, timers, and queued continuations.
* Packet steering and coexistence with kernel TCP, including address/port ownership, neighbor handling, routing, and prevention of conflicting kernel responses.
* Required versus optional extension negotiation and behavior when peers omit an extension.
* AF_XDP device/queue selection, memory ownership, ring capacity, backpressure, and teardown.
* TCP-specific changes and complete implementation inventory. The initial copy/rename and OQ-5 ZiMxPlugin boundary are settled; ztcp/ztls changes are out of scope.
* Quantified performance targets, CPU budget, message distributions, offered load, connection counts, and latency percentiles.
* Fault and interoperability tests, including loss, reordering, duplicate delivery, sequence wrap, zero windows, and Fast Open behavior.
* Intermediate protocol bring-up after removing encryption and TLS, including minimal connection establishment and packet demultiplexing without introducing TCP-specific mechanisms.

Continue clarification, then present the anchored hypothesis for explicit readiness confirmation before launching parallel Goldfish reviews. This document contains accepted discussion points and open issues, not reviewer findings or a finalized design.

### Required Implementation Sequence

1. Implement and independently test `zpkt`, including its ring configuration, scheduler integration, buffer lifetime, and shutdown behavior.
2. Establish `zutcp` by copying `zquic` verbatim and globally renaming identifiers and names with case preserved.
3. Delete QIR and the excluded QUIC features from that renamed copy.
4. Deliver the first working Zutcp client/server over `veth`/`zpkt` loopback using the remaining copied protocol, without TCP-specific modifications. This intermediate protocol is neither QUIC nor TCP. Demonstrate connection establishment and application-data exchange; do not make TCP interoperability a prerequisite for this deliverable.
5. Incrementally modify the working client/server towards TCP, implementing the agreed TCP extensions and verifying communication at each step. Keep the intermediate protocol's test expectations distinct from the eventual kernel TCP interoperability checks.
6. Implement Zutcp's ZiMxPlugin integration using existing mx registration, allocator/lifecycle, connection/context, rx/wake, rxQuantum, and telemetry contracts; validate through unchanged Ztcp/Ztls applications.
7. Validate TCP interoperability, fault behavior, and the short-FIX-message performance hypothesis.
