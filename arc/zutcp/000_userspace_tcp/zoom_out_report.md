# Initial Zoom Out Review — Stage 5

Target: [design_draft.md](./design_draft.md), lines 1–605. Date: 2026-11-09.

Preset: interactive. FeatureRange: 1–605. DetailedRange: N/A; no detailed implementation section exists. The applicable review flow is stages 5–8. This is an architectural review, not implementation-readiness approval.

Two reviewers ran in separate fresh conversation contexts using the installed EGM personas. Both completed. The skeptical architect reported one Major finding and no Blockers. The inventive catalyst reported no false compromise. No draft/source edits, builds, or tests were performed.

## Author disposition after Stage 5

**ZO-1 resolved by author decision; design updated, not yet re-audited.** Zutcp owns a separately reserved pool of small control-packet buffers, with an independent free slist, alongside application payload pools supporting each requested allocator geometry. Application exhaustion cannot consume control backing. The design also requires control progress under shared descriptor pressure and end-to-end exhaustion verification from phase 1 onward. Concrete registered layout, capacities and arbitration remain implementation planning. No production implementation or tests were changed or run.

The findings below preserve the original review snapshot and its proposed remedy. The author's separate control-pool decision supersedes the narrower suggested admission-policy remedy; it is the adopted design.

## ZO-1 — Major: Fixed Tx storage lacks a control-progress guarantee

Reviewer: Skeptical Architect (egm-zoom-out).

Affected scope: Zero-copy buffer flow and existing layering, especially draft lines 271–287; OQ-3.2 buffer reserves, lines 300–302; independent verification, lines 420–421.

The design allocates application output directly from the bounded Tx reserve, retains that backing until both DMA and transport retirement, and prohibits borrowing from Rx. It describes bounded backpressure on exhaustion but does not state an admission invariant preserving capacity for protocol control packets.

Application-held or unacknowledged payload buffers can consume the entire Tx reserve even after every NIC completion arrives. The endpoint can then lack fresh backing for ACK-only packets, window updates, establishment/close output, or other progress traffic. Piggybacking does not generally solve this: application buffers may be constructed but unsent, sending may be window-blocked, and ACKs must work without outbound application data. Bidirectional traffic can therefore produce circular waiting rather than recoverable application backpressure.

Evidence:

- Draft line 271 places application output directly in registered Tx storage; lines 283–287 retain it through acknowledgment and DMA retirement.
- Draft lines 300–302 select separate fixed reserves without borrowing; capacity recovery is discussed primarily through delayed completions.
- [ZquicBuf.hh](./zquic/src/ZquicBuf.hh:58) distinguishes packet Tx allocation from retained stream Tx allocation. The proposed single-backing adaptation changes that resource relationship; copying the transport's allocation behavior does not automatically preserve control progress.
- [ZquicLink.hh](./zquic/src/ZquicLink.hh:8050) allocates packet backing when constructing output.
- The approved [AF_XDP snapshot](../../review_context/09-docs.kernel.org_networking_af_xdp.html.txt), lines 149–157, distinguishes completion ownership return from transport acknowledgment.
- The approved [RFC 9293 snapshot](../../review_context/14-www.rfc-editor.org_rfc_rfc9293.html.txt), lines 2120–2134, describes progress traffic for zero-window operation.

Simplicity rationale: Direct backing remains appropriate, but a fixed pool needs an explicit resource-progress invariant. Otherwise ordinary bounded exhaustion can force emergency copying, extra allocation paths, or deadlock recovery later.

Suggested remedy, not applied: State that application admission cannot consume the Tx resources needed for bounded control progress. A reserved portion of the existing Tx pool or equivalent owner-managed admission policy can provide that guarantee without a second configurable pool, Rx borrowing, or payload copying. Leave exact counts, declarations, and arbitration to Detailed Implementation.

Suggested verification: Exhaust application-data allowance with both held/unsent and unacknowledged buffers, complete DMA, and verify that the endpoints can still exchange ACK/window/close traffic and resume application progress.

This is a resource-liveness omission in the architecture, rather than a request to supply deferred descriptor formulas or allocator declarations now.

## Other skeptical-architect conclusions

The objective and motivation are sufficient. The proposal addresses the kernel-data-path hypothesis and treats improvement as measurable rather than assumed. It identifies substantial framework reuse: ZiMxPlugin, Zi::IOBufPluginAllocator, ZiTxStream/layer geometry, mx scheduler/wake integration, telemetry, ZmHeap recycling, and copied QUIC mechanisms. Code searches did not identify another existing component that clearly eliminates a proposed module.

Mechanical copying, the intermediate protocol, direct ABI implementation, optional extension support, and packet-buffer retransmission are explicit requirements in the supplied context. The reviewer did not treat them as speculative additions. Earlier TCP wire work is permitted where useful, and obsolete intermediate implementations must be removed; the staging does not inherently require permanent dual protocols.

Concrete BPF attachment declarations, ring-capacity mappings, retirement-event APIs, callback publication details, and exhaustive file inventories are explicitly deferred. Their absence alone is not a feature-design defect.

## Inventive-catalyst result

**No false compromise detected.** No advisory findings within this persona's remit.

The reviewer identified these architectural separations:

- Dedicated Rx/Tx ownership remains explicit. Phase 2 removes obsolete packet-to-protocol dispatch where owners coincide. Cross-direction handoffs preserve ownership instead of sharing mutable TCP state. Performance remains a measurement hypothesis.
- Byte acknowledgment bookkeeping is separate from packet backing and NIC ownership. Bracketing retransmission accepts duplicate edge bytes while retaining backing through partial acknowledgment, SACK reneging, and DMA retirement. No demonstrated need was found for arbitrary sub-buffer retransmission or staging copies.
- Separate reserves explicitly accept stranded-capacity costs. Exhaustion, completion pressure, scheduler fairness, wakeups, and asynchronous teardown have contracts and verification requirements; failures are not reduced to passive logging. This strategic conclusion does not dismiss ZO-1's narrower control-progress omission.
- Reserved ports, static neighbors, endpoint classification, and exclusion are deliberate deployment restrictions with stated limitations. The evidence did not establish a requirement for dynamic neighbors or per-flow tombstones in the selected topology.
- Temporary encodings support the required executable conversion sequence and are removed at final TCP conversion rather than becoming compatibility infrastructure.

Descriptor formulas, UMEM layout, BPF packaging/attachment calls, retirement events, handoff structures, option encoding, and the file inventory remain implementation work. Their absence does not itself demonstrate a false compromise.

## Reading coverage

Both reviewers report reading their assigned personas, the Zoom-Out Standard, the complete target, and the [context manifest](./review_context/manifest.json). Both inspected every one of the 22 local context files and relevant portions of all 14 approved external readable snapshots. Large source files and standards were inspected selectively, not exhaustively.

Local coverage:

- concepts_brief.md and design_options.md: requirements, selected/superseded decisions, sequence, and alternatives.
- ZquicStream.hh and ZquicLink.hh: shard ownership/assertions, establishment, retained data, packet output, recovery, timers, and state groups.
- Zquic.hh and Zquic.cc: HubParams, thread selection, bootstrap, Initial routing, acceptance, and shutdown.
- docs/IO.md, docs/FRAMEWORK.md, and docs/BUILD.md: ownership/handoffs, allocation/lifetime, teardown, timers, streams, build configuration, test roles, and acceptance.
- ZiIOBuf.hh, ZmHeap.hh, and ZiIOBufTest.cc: backing flags/callbacks, growth, canonical identity, recycling, and generic tests.
- ZhttpH3.hh: layered framing and prepend.
- ZmRing.hh: concurrency and waiting configuration.
- ZiMultiplex.hh/.cc, ZiEventLoop.cc, and ZiLog.cc: plugin hooks, factory, scheduler wake/re-entry, lifecycle, consumption/retirement, and draining.
- ZtcMx.hh and ZtcQueue.hh: telemetry, enumeration, and watch obligations.
- zquic/GUIDELINES.md: ownership and packet/stream-buffer contracts.
- z.config: Clang, release, and -pg settings.

The skeptical architect also searched/inspected ZquicBuf.hh for allocation/resource reuse. Reviewers consulted relevant repository engineering/audit guidance; the skeptical architect additionally inspected root-description/design-priority material in docs/README.md.

External coverage:

1. RFC 9000: handshake, transport parameters, and connection identifiers.
2. RFC 9001: TLS carriage/authentication of transport parameters.
3. bench-iip README: same-interface classifier, default-program inhibition, and XSK map registration.
4. iip-af_xdp main.c: setup/address queries, ring service, completion, wakeups, and copy-mode behavior.
5. iip main.c: link-layer address storage and active-open inputs.
6. ip-neighbour(8): static entries and use/managed behavior.
7. ip(7): binding and automatic allocation.
8. IP sysctl documentation: ip_local_reserved_ports.
9. AF_XDP documentation: UMEM, four rings, queue binding, shared UMEM, copying, and need-wakeup.
10. xdp-tools xsk.h: cursor caching and acquire/release publication.
11. Linux v6.12 test_xsk.sh: veth fixture and test modes.
12. RFC 8985: RACK-TLP and SACK/local timing requirements.
13. RFC 7323: scaling, timestamp negotiation, and PAWS.
14. RFC 9293: options, sequence/connection lifetime, and window progress.

All 14 approved pages were saved successfully as unchanged raw snapshots and accompanying readable extracts. No listed source was inaccessible. Raw pages were available to investigate extraction ambiguity; neither reviewer independently compared every extract against its raw page.

## Limits and next checkpoint

The reviewers report no retrieval of conversation history, memory, or each other's reports. Fresh conversation contexts were requested with fork_turns=none. Host instruction-file exclusion remains unverified. These are actual completed reviewer reports; the parent did not simulate the reviewers in its authoring context.

The original Stage 5 review left the draft unchanged. The subsequent author-directed update resolves ZO-1 as recorded above; no re-audit has run. Stage 6 will test document comprehension in a separate fresh context using only the updated target, without this context list or the authoring conversation. Awaiting the interactive checkpoint: proceed to Stage 6, re-audit Stage 5, or pause the review.
