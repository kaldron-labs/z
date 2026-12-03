# Stage 9 Implementation Readiness — Solarflare

**Target:** [zpkt_sf.md](../zpkt_sf.md), lines 1–102  
**Reviewers completed:** Implementation readiness, codebase details, style  
**Context:** [Workspace files and 16 approved source snapshots](../.egm_context/zpkt_sf/manifest.txt)

## Blockers

### SF-02 — CTPIO can reach the wire before a fallback error determines the result

Plan lines 71–77, 86–87. Raised by readiness and codebase details.

The CTPIO operation returns void and may transmit before the ID-bearing fallback returns. The plan requires an exact accepted prefix and says a refused entry keeps no submission lease. Reporting an uncertain send as refused can place a transmitted frame in the retryable suffix. The [X4 migration guide](../.egm_context/zpkt_sf/13.txt#L585) describes the fallback and completion IDs. It separately [assigns TX_ERROR recovery to the application](../.egm_context/zpkt_sf/13.txt#L1688).

Define the byte, request ID, and ledger credits required before CTPIO. Specify each outcome, including a definite refusal, an uncertain wire outcome, and a TX_ERROR event. A conservative failed-run policy can keep an uncertain submission in the accepted prefix, gate further sends, and retain its lease to a defined quiescence boundary. Test the accepted prefix and exact-once retirement.

## Resolved after review

### SF-01 — Whole-wire capture

The earlier plan offered all-unicast and all-multicast ahead of promiscuous sniff. The requirement is unfiltered inbound Ethernet on the selected wire. All-unicast is a link-layer traffic class and can lose to more specific filters. The revised plan specifies promiscuous Rx port sniff through `ef_filter_spec_set_port_sniff(&spec, 1)`, which AMD documents as copying all ingress to the VI. It keeps the host ingress guard for Linux delivery, requires a dedicated capture domain, and rejects configurations that cannot provide the full capture. [ef_vi guide, §12.18.3.16](../.egm_context/zpkt_sf/01.txt#L16875)

This settles the capture policy in the plan. An absent-hardware TAP skip exits successfully and counts as a pass for this environment’s acceptance. The wire fixture exercises real capture when hardware is configured.

## Major findings

| ID | Plan lines | Finding and required decision |
| --- | --- | --- |
| SF-03 | 15, 85–94 | List the exact repository-relative files to create, modify, or delete. Include build wiring, backend files, test sources and targets, and guides. |
| SF-04 | 13–94 | Define intermediate states that build and have a test exit. The REBUILD phases describe dependency verification. Add checkpoints for Env loading and the software loop, physical service and failure cases, then Zutcp and wire acceptance. |
| SF-05 | 19, 57–69 | Define the datapath configuration key and values, capability query outcomes, SDK environment override policy, and effective mode verification. Specify the VI allocation arguments and recognize all nonnegative successful queue IDs. Report effective datapath, Rx buffer model, and Tx mechanism separately. |
| SF-06 | 19, 53, 63–79 | Assign handles and native resources to open, allocation, start, stop, and finalization. Decide whether first start reuses the geometry VI. Show how each VI and registration uses matching PDs and how handle cleanup preserves retained backing. Choose a retry owner and callback boundary when filter removal, flush, or free fails. State caller quiescence before stop, followed by backend cleanup. Retain the Env child and publish the failure through the existing Nif error contract. |
| SF-07 | 49, 53, 57, 63–69 | Define depth rounding or rejection, readiness minima, and restart when held buffers prevent reaching them. Distinguish posted descriptor granularity from provider capture capacity. Define the usable frame extent from MTU, supported VLAN tags, and FCS handling. Include registration alignment and length rules and test boundary cases. |
| SF-08 | 9–17 | Make the pinned SDK fallback executable. Specify the required build packages and a PIC build recipe or verified artifact, the SDK override variables, and the exact shared-module probe and provider symbol visibility policy. |
| SF-09 | 85–94 | Put both fixture names, exact TAP targets and invocation prerequisites together. Define peer setup and all three selectors. Keep the default hardware-free skip successful and fail malformed or unusable configured fixtures. |

## Nits

- **SF-10 — Lines 47–49 and 61.** Separate the label for steering that makes a host copy from receive that copies packet backing.
- **SF-11 — Lines 71 and 87.** State which caller-provided bytes to compare in peer captures and how to treat FCS and padding.
- **SF-12 — Lines 88, 90 and 98.** Name the performance reference for the physical Solarflare fixture separately from the existing Phase 7 benchmark checks.
- **SF-13 — Line 102.** Replace the earlier review recap with the current decision once the readiness findings are resolved.

## Verdict

The plan is **not implementation-ready**. Settle CTPIO ownership and the outstanding implementation decisions before implementation. The software loopback and successful skip rules give a hardware-free acceptance path. Physical verification is not a readiness or acceptance blocker when hardware is absent. Successful hardware skips satisfy the fixture requirement for this environment. This was a document review.
