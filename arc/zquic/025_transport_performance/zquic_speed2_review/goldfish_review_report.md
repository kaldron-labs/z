# Goldfish Annotated Review Report

Status: resolved

**Target** [zquic_speed2.md](../zquic_speed2.md). The original review covered lines 5–56. All nine findings received decisions and the agreed edits have been applied. The [Stage 9 report](implementation_readiness_report.md) preserves the original findings.

## Decisions applied

| Item | Agreed edit |
| --- | --- |
| 1 | Client connect and server listen/accept own setup. Publish server routes before first delivery. Preserve an existing live owner at insertion and use the existing CID association state for cleanup. |
| 2 | Name the existing Zi-compatible result enum. Return it from both scalar provider calls. Use `Zi::NotReady` for transient refusal, `Zi::IOError` for provider failure, and `ZmAssert` for a bad internal backing address. |
| 3 | Bind on Rx before committing the slot and sequence, publishing Tx validity or advertising a new CID. |
| 4 | Publish bootstrap routes before TLS advertisement, and move the stateless-reset fixture to that lifecycle hook. |
| 5 | Terminally drain completion waiters on provider-down. Timer-backed heads observe failure at expiry. |
| 6 | Use a published endpoint and a multi-slot scripted provider. Verify the refused head and its successor through the native QUIC physical queue. |
| 7 | Verify CID, provider enum and UDP retry changes at separate executable checkpoints. |
| 8 | Use deterministic UDP refusal, ordered completion, close and provider-down tests as acceptance. Drop the proposed UDP benchmarking campaign. Retain the independent CID CPU comparison. |
| 9 | Scope the matched DCID statement to short headers and specify the parked head’s success and provider-down completion rules. Item 8 supersedes the percentile edits. |

The original proposals below are retained as the review record. The decisions above and the revised plan incorporate the user's amendments.

## Original findings and proposals

### 1. CID route ownership · readiness-1-1 · Blocker

**Scope and finding.** Lines 11–19, bootstrap, issuance and cleanup. An active router entry can be overwritten, and ID-only tombstoning can affect an entry the caller never bound. A failed setup or deferred retirement can therefore disturb another link. [Router](../zquic/src/Zquic_.hh) · [Server retirement](../zquic/src/ZquicSrvLink.hh)

**PROPOSE FIX.** Replace the binding and cleanup rules with an Rx-owned operation. An absent CID may be bound. A bind for the same link, sequence and metadata succeeds idempotently. A different owner, incompatible sequence or conflicting valid token fails without mutation. Tombstones continue to exclude new bindings. When the original DCID equals the local CID, publish one entry with the local sequence and reset token. Record successful bootstrap publication on the server link and reuse each local CID's association bit. Retire on Rx in the same turn and tombstone only an active entry still owned by that link. Partial failure walks only successful bindings. An absent, foreign or already retired entry needs no cleanup. Test two links, failure after the first bind, alias metadata, and old-runtime work after restart. Keep ownership checks off the established lookup path.

### 2. Slot status before framing · readiness-1-2 · Blocker

**Scope and finding.** Lines 29–36. Both `txReady()` implementations lose the distinction between an invalid address and busy backing before the caller writes IP/UDP headers. A richer send return value alone cannot settle this branch. [Provider API](../zpkt/src/Zpkt.hh) · [AF_XDP](../zpkt/xdp/ZpktXDP.cc) · [DPDK](../zpkt/dpdk/ZpktDpdkNif.cc)

**PROPOSE FIX.** Specify typed scalar results at the existing provider entry points. Pre-write outcomes are writable, busy, invalid and down. Submission outcomes are accepted, busy, invalid and down. AF_XDP maps unknown pool/slot or invalid extent to invalid, pending slot or ring capacity refusal to busy. DPDK maps unknown slot, invalid extent or MTU to invalid, a caller-held slot with a device lease, a full pending list or zero PMD acceptance to busy. A slot lacking caller ownership is invalid. Inactive providers return down. Only writable permits framing. In TCP update existing predicates to test for writable and accepted while preserving the existing retry policy for valid output. Preserve vector prefix-count semantics and test every affected concrete/test implementation. Confirm exact invalid/busy classification with provider lease tests before enabling UDP parking.

### 3. Failed local CID issuance · readiness-1-3 · Major

**Scope and finding.** Lines 13, 19–21. The call to `localCIDsIssued()` precedes advertisement, but the slot, sequence and Tx validity are already published and the hook returns void. A failure at that hook would leave an active CID the peer never received. [Issuance](../zquic/src/ZquicLink.hh)

**PROPOSE FIX.** For newly generated migration CIDs, prepare a candidate and identify a usable local slot on Rx. Validate the slot, sequence and generation before binding. Change the issuance hook to take that candidate and return success synchronously. The client hook succeeds without server routing. On the server, bind under item 1's ownership rules. Commit the slot, advance the sequence, publish Tx validity and queue NEW_CONNECTION_ID only after success, in that order. Complete fallible slot preparation before binding. A generated CID collision consumes one attempt in the existing bounded loop and leaves the sequence and slot available. If the attempts are exhausted, propagate issuance failure to its caller, retain earlier committed CIDs, and suppress the ready notification. Test a forced collision followed by success and exhaustion after one successful issuance.

### 4. Bootstrap and stateless-reset fixture · codebase-1-1 · Major

**Scope and finding.** Lines 11–12 and 18–21. There are two bootstrap refreshes, and the runtime stateless-reset fixture overrides the hook proposed for removal. [Server bootstrap](../zquic/src/ZquicSrvLink.hh) · [Fixture](../zquic/test/ZquicRuntimeTest.cc)

**PROPOSE FIX.** Put a single fallible server bootstrap publication hook after sequence zero has its token and the optional preferred CID is prepared, before TLS setup. Remove the refresh from the preferred-address branch and the later refresh after crypto initialization. Move the fixture override to the successful bootstrap hook, call the base implementation first, then install the fixture's retired CID with its reset token. Keep its assertion that installation ran and the existing wire reset check.

### 5. Wake source when the provider goes down · readiness-1-4 · Major

**Scope and finding.** Lines 32, 36–42. Completion polling stops when the provider goes down and an outstanding-credit waiter can lose its only wake source. Explicit plugin stop alone exercises a different path. [Tx service](../zutcp/src/Zutcp.cc)

**PROPOSE FIX.** In the Tx poll turn that first observes provider-down while device submissions are outstanding, start a bounded terminal drain of completion waiters before removing the polling service. Unlink before notifying, cap a turn at the existing waiter-service budget and post the remainder. Give the connection callback an explicit unavailable outcome so UDP terminally completes its parked head and a TCP waiter follows its existing provider-failure lifecycle. Idle UDP waiters already have a backoff timer. Its next turn observes down and completes terminally. Close cancels either path before releasing the context. Test both wake sources with the plugin running, no CQ event and no explicit application stop.

### 6. Deferred-send fixtures · codebase-1-2 · Major

**Scope and finding.** Lines 38–43. The current fixture has one backing slot and its send helper uses a stack-local adapter. The kernel queue test does not link native transport libraries. [Lease fixture](../zutcp/test/ZutcpUDPLeaseTest.hh) · [Queue build](../zquic/itest/Makefile.am)

**PROPOSE FIX.** Publish a normal UDP connection on the test multiplexer. Use a fake TxUDP pool with at least four distinct slots, per-slot caller/device ownership, a scripted result for each attempt, an ordered accepted-frame log, and explicit completion release on mx Tx. Observe each park/accept transition before advancing the script. Use a controllable retry expiry in the deterministic tests plus one real-timer liveness case with a finite watchdog. Run these through ZutcpIPTest. Add a Linux-only native QUIC queue integration target alongside zquictxqueuetest, with target-local Zutcp/Zpkt linkage and the deterministic provider. Preserve the existing kernel driver as an independent comparison.

### 7. Edit boundaries and phase checkpoints · readiness-1-5 · Major

**Scope and finding.** Lines 18–49. The plan lists source references but gives one final build procedure for two independently shippable changes.

**PROPOSE FIX.** Add a per-phase edit and verification table. CID changes touch Zquic.hh, Zquic_.hh, ZquicLink.hh and ZquicSrvLink.hh plus CID, runtime and API tests. Build from the top with `make -j8`; run ZquicCIDTest, ZquicRuntimeTest and ZquicAPITest before changing native UDP. For the provider change list Zpkt.hh, ZpktXDP.cc, ZpktDpdkNif.hh/.cc and scalar callers/test doubles discovered by the signature change. Build all configured providers and run zpkt/test before parking any UDP head. Then change Zutcp.hh/.cc, ZutcpUDP.hh/.cc, lease fixtures, native integration build inputs and contract docs. Rebuild, run ZutcpIPTest, native UDP integration and both QUIC queue drivers, then the affected suites. Keep the existing clean release, sanitizer and Memcheck requirements.

### 8. Repeatable benchmark and decision · readiness-1-6 · Major

**Scope and finding.** Lines 49–56. The plan conflates local acceptance with end-to-end delivery. The experiment needs a recorded baseline, specific workloads, evidence of pressure, and a decision rule. [H3 workload](../zhttp/bench/README.md)

**PROPOSE FIX.** Record the baseline commit, the pending patch plus build-relevant untracked inputs, build configuration, driver arguments and topology. Use `./zhttp/itest/zhttpmatrix --case=zhttp-zhttpd/h3/j3n10000` as the existing control. Add a persistent depth-one quiet client and three bulk clients sharing the same server endpoint; record exact replay commands and verify distinct links. For each backend alternate five baseline/change pairs. Collect at least 10,000 overlapping quiet requests per arm per pair for p99.9. For reproducible pressure use a diagnostic provider submission gate that temporarily returns busy for otherwise valid frames on a scripted schedule, then opens on a recorded deadline independently of new traffic. Include separate unmodified-provider runs for natural pressure. Measure first refusal to provider acceptance in microseconds, successful Zi completion count, peer observation of distinct datagrams in the fixture, and quiet request issue to response completion in microseconds. Keep a tail-performance claim exploratory if the samples, observed refusals or paired deltas are inconclusive. A consistent quiet-flow regression calls for revising the retry policy before recommending it for latency.

### 9. Wording and observation points · style-1-1 · Nit

**Scope and finding.** Lines 7, 32–35, 53–56. Several statements omit the packet type, the duration of a state, or the operation being timed.

**PROPOSE FIX.** Say “For a short header the router passes the matched DCID to the link.” Replace the parked-head instruction with “While the head is parked, withhold the Zi completion and success count.” Label request RTT and refusal-to-accept latency separately, with units. Replace the final no-refusal claim with “A run with zero observed refusals estimates the change in cost for that no-refusal workload.”
