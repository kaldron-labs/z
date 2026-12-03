# Stage 8 Intermediate Zoom Out — Skeptical Architect, Mode REVIEW

Result: **Pass within this architectural review’s scope. No findings.** Counts: 0 Blockers, 0 Majors, 0 Nits. No intermediate-1-N IDs assigned.

Reviewed [design_draft.md](./design_draft.md), complete FeatureRange 1–653; DetailedRange N/A. The target and preserved [Stage 8 snapshot](../../review_context/stage8-design.md) have identical SHA-256 hashes: c4f48edc51dafab139bcde58a6d2f2a7d1e95e2c2872a556a569cb2d18da9807.

## Architectural assessment

- The objective remains clear: evaluate a user-mode transport for short FIX messages against a comparable kernel path. Performance improvement remains a measured hypothesis.
- The added control pool fits the fixed-buffer design. Lines 306–310 protect backing and descriptor progress separately; lines 320 and 520 require exhaustion verification from the first working slice. This addresses the architectural omission identified in initial finding ZO-1 without adding an emergency heap or copying path.
- Receive-admission mitigation at lines 312–316 extends existing credit/reassembly mechanisms to account for finite packet backing. It requires admission before acknowledgment commitment, protects recovery/control ingress, and preserves retained application backing. It does not introduce a parallel flow-control engine. Concrete frame allowances and accounting formulas are appropriately deferred.
- Early-data mitigation at lines 575–577 preserves existing default-off application authorization. Source inspection confirms Hub::earlyData() and allowEarlyStream() return false and maxEarlyData() returns zero (zquic/src/Zquic.hh:982–995). This is reuse of application policy rather than new transaction-deduplication infrastructure.
- Per-allocator counts and independent geometries fit the actual mx factory/provider interface. The draft reuses Zi::IOBufPluginAllocator, existing backing identity and flags, and allocator callbacks. Generic growth support remains separate from the backend’s fixed-capacity policy.
- Packetdrill is the selected framework. Lines 625–643 correctly confine adaptation to test infrastructure, distinguish its application-side socket assumptions from Zutcp callbacks, and retain the actual Zpkt packet path. Packetimpact and IxANVL are comparison context, not additional required implementations. Independent kernel-peer testing complements controlled packet scripts.
- The staged intermediate protocol, direct ABI implementation, copy/rename starting point, and packet-granularity retransmission are explicit supplied requirements. Their presence is not evidence of speculative complexity. Obsolete intermediate state and codecs are explicitly removed.
- The ownership boundary remains coherent: phase 2 removes redundant protocol-to-I/O dispatch where owners coincide while preserving necessary Rx/Tx handoffs. No additional scheduler, production socket-emulation layer, backend registry, or duplicate packet wrapper is proposed.

## Reuse verification

Inspected existing allocator/backing, heap recycling, stream framing, scheduler integration, telemetry, QUIC ownership/recovery, and early-data facilities. Code searches for AF_XDP/BPF implementation equivalents in the relevant source modules did not identify an existing component that eliminates Zpkt. The design’s named reuse candidates are supported by the inspected code. No demonstrated missed reuse opportunity warrants a finding.

Deferred implementation details—including exact registered layout, descriptor arbitration, pool budgets, concrete handoff declarations, classifier attachment packaging, and exhaustive file inventory—remain necessary implementation work. Their absence does not constitute a feature-design defect under this review’s assigned scope.

## Reading coverage

- Read the assigned zoom_out.md persona and Zoom-Out Standard.
- Read the complete 653-line target, context manifest, and supplied initial zoom_out_report.md. No other review reports were read.
- Inspected relevant sections of all **23 local-context files**: concepts and options; Zhttp interop documentation; Zquic stream/link/bootstrap and guidelines; I/O/framework/build guidance; ZiIOBuf, ZmHeap, H3 framing, ZmRing; mx/plugin, event loop, logging, telemetry interfaces; generic buffer tests; and build configuration.
- Inspected relevant portions of all **19 external readable snapshots**, covering QUIC parameter transport, Yasukata backend/coexistence mechanisms, kernel endpoint/neighbor rules, AF_XDP ownership/wakeup/rings, ring helpers and veth selftests, TCP recovery/options/lifetime, QIR, packetdrill, TLDK, packetimpact, and IxANVL.
- Large sources and standards were inspected selectively, not exhaustively. Raw snapshots were available but were not separately read; readable extracts were used. TLDK’s supplied snapshot documents --so_filename; its deeper adapter implementation was not independently fetched.
- No supplied source was inaccessible. Host instruction-file exclusion remains unverified, as stated in the assignment.

No document edits, source edits, builds, or tests were performed.
