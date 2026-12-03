# Implementation readiness of the repair plan

**Disposition: changes needed.** F17 and F08 have been resolved in the working tree. The F12 allocator decision is also settled. F10, F15 and F20 can proceed with their accepted designs.

Reviewed [repair.md, lines 17–72](../repair.md#accepted-repairs), starting at “Accepted repairs.” The implementation-readiness, codebase-details and style reviewers completed independent read-only reviews. Findings below use the current source and existing test fixtures. No builds or tests ran during this review.

## Resolved blockers

1. **F17 — Resolved after review.** A connected unicast endpoint seeds slot zero and starts its next insertion at slot one. The accepted minimum cache size is two. The header now enforces that minimum and a positive route notification budget with `ZuAssert`. [Build limits](../zutcp/src/ZutcpUDP.hh#L22) · [Initialization](../zutcp/src/ZutcpUDP.cc#L60)

2. **F08 — Resolved after review.** QUIC transfers the retiring stream’s registry ownership to a later AppTx turn. UDP closes route admission on Rx, cancels retries on Tx, and posts a Tx continuation before final Rx release. Queued work runs ahead of the release continuation on its own queue. The stream regression case drops the last caller reference while a producer notification is pending. [Repair](../repair.md#L19) · [Queue-order test](../zquic/test/ZquicStreamTest.cc#L2602)

## Major findings

3. **F14 — Specify the setting and preserve receiver lifetime during delivery.** The default of 64, hard cap, stack storage and traversal order are decided. Name the setting, its owning header or configuration object, and its supported range. Keep an owning reference to each captured endpoint until delivery finishes. Recheck receive eligibility at delivery, since an earlier callback can close or rearm a later recipient. Extend the two-recipient fixture to check the identities of the first 64 out of 65 matches, a configured limit, and correct return of copied and original frames when a captured receiver becomes ineligible. [Plan](../repair.md#L23) · [Delivery](../zutcp/src/ZutcpUDP.cc#L522) · [Fixture](../zutcp/test/ZutcpRuntimeTest.cc#L585)

4. **F12 — Resolved after review.** The completion array will use a named Z heap. The framework handles allocation failure through `ZmHeapFail`. This settles the allocator policy and removes the proposed completion-specific failure injection test. [Repair plan](../repair.md#additional-repairs-from-the-audit) · [Heap policy](../zm/src/ZmHeap.hh#L52)

5. **Map each accepted repair to its edit sites and verification checkpoint.** The module rebuild scope and phase selection are already specified. Identify the production and test files within each batch and which existing assertions cover the repair. For F10, list the seven owner-written counters and reuse the reset-on-read and restart checks. For F15, reuse the decoded coalesced Handshake, short-backing/refusal and standalone 0-RTT cases. For F20, identify declaration-order-sensitive initializers and reuse the existing owner-layout checks. [Rebuild scope](../repair.md#rebuilding-impacted-modules) · [AF_PACKET counters](../zpkt/afp/ZpktAfpNif.hh#L105) · [Statistics fixture](../zpkt/test/ZpktAfpInstanceTest.cc#L601) · [Coalescing](../zquic/test/ZquicStreamTest.cc#L3226) · [0-RTT](../zquic/test/ZquicStreamTest.cc#L5663) · [Owner-layout checks](../zquic/test/ZquicLayoutTest.cc#L65)

6. **Give the grouped investigations individual decision criteria.** The F03 row covers the UDP loop but omits the endpoint disconnect and QUIC early-data cases. F22 and F23 share a row with unrelated investigations and have no stated check of their own. Carry over the reviewed criteria for QUIC callback and packet-accounting order, CRTP overload selection, fatal-output visibility, and the fixture summary reader’s line bound. These are open investigations outside the accepted repair batches. [Evidence table](../repair.md#evidence-needed-before-choosing-a-repair) · [Original dispositions](../../../build/006_configuration_script/consolidated_review_report.md#disposition-of-each-original-finding)
