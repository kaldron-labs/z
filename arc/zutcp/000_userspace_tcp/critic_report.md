# Stage 7 Critic Review — Round 1

Target: [design_draft.md](./design_draft.md). Reviewed scope: lines 1–641, full feature specification; DetailedRange N/A. The reviewed revision is preserved in [the round-1 snapshot](../../review_context/stage7-round1-design.md). All three requested reviewers completed in fresh conversation contexts.

Result before fixes: **0 Blockers, 3 Majors, 4 Nits.** The author subsequently authorized the four style fixes; those are applied. After review, the author implemented the allocator null guard in ZiIOBufPluginAllocator; source inspection confirms alignment and the draft now records its failure path. design-1-1 is resolved by the source change. The author adopted design-1-2 as an adaptation of existing Zquic receive admission to bounded UMEM frame capacity; the draft now records it. The author also adopted design-1-3 as preservation of Zquic's default-off, application-authorized early-data policy; it is now documented. All round-1 findings have dispositions. No backend tests/builds were run for this check. This round is not clean because it raised three unsettled Major findings. No convergence or implementation-readiness claim is made.

## design-1-1 — Major: Fixed-pool exhaustion has no safe path through the allocator contract

Affected snapshot scope: lines 239–261, particularly 246, 255 and 261; application pools at 306–312.

The design requires fixed pools without heap fallback, reuses IOBufPluginAllocator unchanged, and says exhaustion causes bounded backpressure. The current adapter does not establish a compatible failure path.

[ZiIOBuf.hh](./zi/src/ZiIOBuf.hh:472) unconditionally constructs a non-null Buf around plugin->alloc(Size, true). The constructor at lines 105–111 does not mark null backing as failed. Thus returning null from the backing provider does not produce the empty/failed buffer recognized by [ZiTxStream::allocBuf](./zi/src/ZiTxStream.hh:163). Blocking can stall the Tx owner needed to process ACKs and release buffers; fatal failure contradicts ordinary exhaustion being distinct from fatal growth.

Recommendation: establish an admission/credit rule that prevents exhaustion from reaching unconditional allocation, or explicitly authorize a compatible initial-allocation failure contract in Zi. Define the caller-visible result and recovery behavior. Test another application allocation on Tx while all frames await acknowledgment: it must not expose backingless storage or block protocol progress.

This is a feature-level contract gap, not a demand for final declarations.

## design-1-2 — Major: Receive retention can consume the ingress capacity needed for recovery

Affected snapshot scope: lines 302–312, 386–390, and phase-4 receive windows at 539–545.

Reassembly/application slices may retain every received frame without a rule preserving reception of the packets that would release those frames. The separate control pool protects outgoing packets only. A missing leading segment followed by enough out-of-order packets can exhaust Rx. The application cannot consume the suffix until the hole is filled, while an empty FILL supply prevents receiving the retransmission. Incoming reverse-direction ACKs/window updates also require receive backing.

Snapshot line 386 prohibits returning retained frames to FILL; line 310 allows Rx exhaustion; line 390 requires backpressure without a recovery-capacity rule. The approved AF_XDP reference establishes that packet reception depends on FILL frames. Byte windows alone do not bound retained frame counts under small segments or multiple connections.

Recommendation: define a receive-admission invariant bounding retained frames while preserving ingress progress. For example, keep free/replenishable supply and drop/recycle additional out-of-order input before it consumes that supply, with window accounting tied to shared resources. Specify the effect of application retention and multiple connections. Test filling reassembly behind a hole and completing recovery without externally releasing the suffix or timing out the connection.

## design-1-3 — Major: Fast Open lacks an application replay-safety constraint

Affected snapshot scope: line 442, phase 7 at 563–569, and the short-FIX-order workload at line 24.

Fast Open is application-requested, but the target does not explain replay across connection incarnations. Connection-local duplicate suppression during retransmission/fallback does not establish once-only processing of a replayed request on a new connection. For order entry, transaction execution is distinct from byte delivery within one connection.

[design_options.md](./design_options.md:103), supplied to the reviewer, already identifies SYN-data replay and application control of eligible bytes. The target does not carry that constraint forward.

Recommendation: explain the replay boundary; require replay-safe data or application-level request deduplication before early delivery is enabled. Carry eligibility into native/plugin behavior without requiring Ztcp/Ztls modifications. Add a replay-across-connections test of the documented boundary rather than promising transport-level once-only transaction execution.

## Structural reviewer — No findings

The reviewer found coherent heading hierarchy, valid lists/tables/fences/links, identifiable alternatives and stable decision IDs. The feature-spec standard requires substantive alternatives and risks, not literal standalone headings; their distributed organization is acceptable. Deferred declarations/formulas/file inventories are appropriate to this scope.

## style-1-1 — Nit: Stale decision-status wording — Applied

Affected snapshot scope: lines 154, 181, 446.

Resolved choices retained wording from when they were open: the AF_XDP dependency remained described as unsettled, a heading called selected alternatives “remaining choices,” and OQ-4.B said “if this profile is selected.”

Author-authorized edits now name the direct AF_XDP/BPF implementation, rename the alternatives heading, and require timestamp-free sequence reuse treatment under the selected profile.

## style-1-2 — Nit: Untested behavior described as operational failure — Applied

Affected snapshot scope: line 446. Editorial classification: CALIBRATE.

Untested fallback establishes missing evidence, not observed operational failure. Replaced the claim with verification requirements for fallback recovery, RTT/sequence lifetime, and absence of SACK/PAWS assumptions.

## style-1-3 — Nit: Certification disclaimer has no decision in scope — Applied

Affected snapshot scope: line 621, final IxANVL comparison sentence. Editorial classification: DROP.

The unselected suite's certification disclaimer did not affect selection or acceptance. Deleted it while preserving concrete coverage, integration and cost considerations.

## style-1-4 — Nit: Repeated performance exclusion — Applied

Affected snapshot scope: lines 585, 589, 609.

Kept OQ-7's full policy excluding hard CPU/throughput/latency gates. Removed nearby repetitions from the phase-measurement cross-reference and acceptance paragraph, preserving measurable deliverables and the hypothesis status of improvement.

## Coverage and review limits

Each reviewer read the complete target and its assigned persona. Design and structural reviewers read the feature-spec standard; no additional standard was assigned to style. Each reports inspecting relevant portions of all 23 local files and 19 external readable snapshots in [the manifest](./review_context/manifest.json). No listed source was inaccessible or wholly unread. Context inspection was selective, not an exhaustive source/RFC audit; secondary links were not recursively followed. The actual Keysight PDF was retrieved behind its landing page and supplied as readable text.

Local coverage included the brief/options, QIR README, engineering/ownership/framework/build guidance, Zquic ownership/bootstrap/configuration, allocator/recycler/ring implementations, H3 layering, plugin/scheduler/log integration, telemetry, buffer tests and z.config. External coverage included QUIC/TCP RFCs, Yasukata references, kernel networking documentation/selftests, ring helpers, QIR, packetdrill, TLDK, packetimpact and IxANVL.

Reviewers made no edits and ran no builds/tests. They report no retrieval of conversation history or memory and no reading of previous or sibling reports. Fresh contexts were requested with fork_turns=none; host instruction-file exclusion remains unverified. The parent applied only the author-approved style edits after those findings arrived; the design reviewer retained snapshot-based references.

Architectural proposals and dispositions are in [goldfish_review_report.md](../../goldfish_review_report.md). No reviewer objected to packetdrill merely as a framework preference. File-level planning remains pending and was not graded as implementation readiness.
