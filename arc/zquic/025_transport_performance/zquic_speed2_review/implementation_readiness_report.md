# Implementation readiness review of zquic_speed2.md

**Decision: resolve two blockers before implementation.** The CID change requires explicit ownership rules for binding and cleanup. The UDP change requires a way to classify a slot before modifying its backing. Both affect observable behavior and cannot safely be left to individual call sites.

Stage 9, round 1. The target was [the implementation plan](../zquic_speed2.md), lines 5–56. Three fresh-context reviewers completed the implementation-readiness, codebase-details and style reviews. The approved baseline comprised the 22 distinct files linked from the plan. The technical reviewers also traced declarations, callers and test registrations. Findings below combine reports about the same decision. The review examined the plan and source. Runtime behavior and performance were not measured.

| ID | Severity | Plan lines | Reviewers |
| --- | --- | --- | --- |
| readiness-1-1 | Blocker | 11–19 | Readiness, codebase |
| readiness-1-2 | Blocker | 29–36 | Readiness, codebase |
| readiness-1-3 | Major | 13, 19–21 | Readiness, codebase, style |
| codebase-1-1 | Major | 11–12, 18–21 | Codebase |
| readiness-1-4 | Major | 32, 36–42 | Readiness, codebase |
| codebase-1-2 | Major | 38–43 | Codebase, readiness |
| readiness-1-5 | Major | 18–49 | Readiness, codebase |
| readiness-1-6 | Major | 49–56 | Readiness, codebase, style |
| style-1-1 | Nit | 7, 32–35, 53–56 | Style |

## Blockers

**readiness-1-1 · Define who may bind and remove a CID.** The router's add operation can replace the owner and reset token of an existing active entry. Tombstoning takes only an ID and can create a tombstone for an absent ID. Server teardown always tombstones the bootstrap original DCID, while the deferred local retirement callback captures the application and ID. The plan promises that failed setup and delayed cleanup preserve other links, but supplies no ownership check that establishes this. Specify same-link idempotence, original/local alias handling, the disposition of a different live owner, and how cleanup identifies entries actually acquired by this link and runtime. Test a partial setup failure against another live link and exercise a stale retirement across restart. Check the surviving owner and token. [Router](../zquic/src/Zquic_.hh) · [Server retirement](../zquic/src/ZquicSrvLink.hh)

**readiness-1-2 · Decide slot status before framing and send status afterward.** The UDP adapter calls `txReady()` before writing headers. Both providers return false for an unknown slot and for a device-held slot. At this point the cases need different actions, and a reason returned by a later send is too late to distinguish them. Specify the pre-write query, the scalar submission result, and the exact mappings for AF_XDP and DPDK, including shutdown, invalid frame, busy backing and ring pressure. Identify the impact on existing scalar TCP callers, the accepted-prefix batch interface and test providers. Verify that busy backing is untouched until retirement and an invalid slot reaches terminal completion without timed retries. [Native adapter](../zutcp/src/ZutcpUDP.cc) · [Provider interface](../zpkt/src/Zpkt.hh) · [AF_XDP](../zpkt/xdp/ZpktXDP.cc) · [DPDK](../zpkt/dpdk/ZpktDpdkNif.cc)

## Major findings

**readiness-1-3 · Define failed issuance after local CID state has changed.** The existing call order does put the notification before NEW_CONNECTION_ID is queued. However, `addLocalCID_()` has already inserted an active slot, advanced the local sequence and posted Tx validity. The notification takes no arguments and returns void. Simply skipping advertisement on failure leaves an active, unadvertised slot counted toward future issuance. Specify when binding, local publication and advertisement commit, how a failure settles the slot and Tx snapshot, and how earlier successful issues in the same loop are treated. Include the client hook and a deterministic failure test. [Local CID publication and issuance](../zquic/src/ZquicLink.hh) · [Server hook](../zquic/src/ZquicSrvLink.hh)

**codebase-1-1 · Map the existing hook consumers.** Preferred-address setup and first-Initial processing each have a startup refresh. Account for both when choosing where bootstrap binding occurs. The runtime stateless-reset test overrides `installRoutes()` and asserts that its hook ran. Identify its replacement observation point and verify the wire behavior it exercises. Otherwise the refactor can lose coverage even if basic server dispatch passes. [Startup paths](../zquic/src/ZquicSrvLink.hh) · [Runtime regression](../zquic/test/ZquicRuntimeTest.cc)

**readiness-1-4 · Identify the wake source after provider failure.** The plan requires parked sends to terminate if completions stop. In the current plugin, `pollTx()` removes polling service when the provider is down, `reconcileTx()` returns before scheduling waiters, and the resume path has plugin-readiness guards. Name the Tx-owner transition that observes provider failure and drains or terminally completes waiters, including timer-backed heads, exactly once. Test loss of provider readiness while the application remains running and no further CQ event occurs. A test that explicitly stops the multiplexer exercises a different path. [Completion service and retirement](../zutcp/src/Zutcp.cc)

**codebase-1-2 · Specify a fixture that can hold the planned queue.** The existing lease fixture has one physical slot, one pair of ownership flags and a pool request of one. Giving its adapter a longer lifetime alone cannot represent A, B and a separately outstanding lease. Specify multi-slot ownership, an ordered submit log, scripted refusals and retirements, and how the test advances timer and owner turns with finite deadlines. Name the integration target that exercises native UDP through the real QUIC queue. The existing kernel queue target does not link Zutcp or Zpkt. Specify its optional build dependencies or use a suitable native target. [Lease fixture](../zutcp/test/ZutcpUDPLeaseTest.hh) · [Lease test registration](../zutcp/test/ZutcpIPTest.cc) · [Queue integration build](../zquic/itest/Makefile.am)

**readiness-1-5 · Identify the edit and build boundaries for each change.** The links mix reference material with implementation targets. The two changes are independently measurable, but the plan gives one final build procedure. Name the declarations, concrete providers, fixtures and build files affected by each chosen interface. Add an executable checkpoint after each change, including all implementations of a changed virtual method. Useful existing entry points include `ZquicCIDTest`, `ZquicRuntimeTest`, `ZutcpIPTest` and `zquictxqueuetest`. [Shared adapter declarations](../zutcp/src/Zutcp.hh) · [Provider declarations](../zpkt/src/Zpkt.hh) · [Build guidance](../docs/BUILD.md)

**readiness-1-6 · Make the performance decision reproducible.** Identify the baseline revision plus pending diff, H3 driver invocation, offered load, backend prerequisites, pressure injection and release procedure, run count, and minimum sample window for the quiet connection. Distinguish provider acceptance, Zi completion, receipt of the original datagram and an H3 exchange completed after QUIC recovery. Define each clock interval and unit. State how to decide whether to land the change if local discards fall but quiet-flow tail latency rises, or mark that comparison exploratory. A workload that produces zero refusals estimates the no-refusal overhead for that workload. It cannot validate retry latency. [Plan verification section](../zquic_speed2.md)

## Wording

**style-1-1 · Scope three statements to their observation points.** Line 7's matched DCID output applies to short-header routing. Line 35's instruction to withhold `sent()` applies while the head is parked, since a subsequent terminal decision still needs the error path. Lines 53–56 should name the operation behind each latency percentile and limit no-refusal claims to the measured workload. [Server dispatch](../zquic/src/Zquic.hh) · [Plan](../zquic_speed2.md)
