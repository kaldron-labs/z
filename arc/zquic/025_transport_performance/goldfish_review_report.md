# Goldfish Annotated Review Report

Status: resolved.

**Target:** `zquic_repair4.md`, implementation sequence through end.

The user authorized resolving all findings. All ten findings are categorized
PROPOSE FIX and their document edits have been applied. No additional approval
gate was introduced. No feature code, build, or QIR execution was authorized
by this document-remediation step.

All three fresh-context reviewers completed the single permitted re-audit.
All ten original findings are resolved; no material residual issue was found.
See [re-audit evidence](implementation_readiness_reaudit_report.md).
Accepted fixes: 10; contested: 0; escalated: 0; declined: 0; unaddressed: 0.

## Prioritized Findings & AI Suggestions

### IR-01: Define the complete file boundary — Severity: Major

**Scope:** lines 129, 152–153, 178, 210, 232, 251–252, 282–290, 348–350.
**Lenses:** implementation readiness, codebase details.

Open-ended owner descriptions and fixture families do not identify the exact
edit boundary. Enumerate repository-relative source, fixture, test, build, and
documentation paths with Create/Modify/Delete actions. Include the shared
provider fixtures if affected. Known concrete paths include
`zquic/itest/zquictxqueuetest.cc`, `zhttp/itest/zhttpqirtest.cc`, and
`zhttp/itest/qir-script-test.sh`.

**AI Suggestion:** PROPOSE FIX.

**Justification:** The missing execution decision or claim qualification is
needed by an implementer and can be resolved from current source and the
selected protocol contract.

**Applied edit:** See `Edit boundary and activation checkpoint` in the revised plan. The original
finding text above retains its pre-edit line references.

### IR-02: Specify the library configuration API and normalization — Severity: Major

**Scope:** lines 131–135. **Lenses:** implementation readiness, codebase details.

The plan leaves the public configuration type, app accessor signatures, storage,
and relationship to `localIP()`/`localPort()` undecided. Specify those declarations
and rules for absent families, zero ports, duplicate bindings, identical
original/preferred endpoints, and no effective alternative. Explain which
duplicates reuse sockets and which configurations fail.

Evidence: `zquic/src/Zquic.hh:616`, 1318–1319 currently expose the shared
parameter alias and one-IP/port app pattern.

**AI Suggestion:** PROPOSE FIX.

**Justification:** The missing execution decision or claim qualification is
needed by an implementer and can be resolved from current source and the
selected protocol contract.

**Applied edit:** See `PA01 / Configuration and endpoint storage contract` in the revised plan. The original
finding text above retains its pre-edit line references.

### IR-03: Initialize each connection from its receiving binding — Severity: Major

**Scope:** lines 180–185, 196–199. **Lenses:** implementation readiness,
codebase details.

Passing `packetBuf->local` during frame processing does not fix earlier initial
path setup. Specify how received local metadata selects and freezes the
connection's original binding, and define server-wide versus connection-local
address access and creation logging.

Evidence: `zquic/src/ZquicSrvLink.hh:859–861` initializes using `app()->local()`;
`zquic/src/Zquic.hh:1262`, 1370–1372 expose/update one server address;
`InitialInfo` construction at line 1457 lacks local metadata.

Acceptance should cover both original families, handshake source selection, and
fallback to the connection's actual original endpoint.

**AI Suggestion:** PROPOSE FIX.

**Justification:** The missing execution decision or claim qualification is
needed by an implementer and can be resolved from current source and the
selected protocol contract.

**Applied edit:** See `PA03 / Original path and receive observation` in the revised plan. The original
finding text above retains its pre-edit line references.

### IR-04: Select an endpoint for connectionless replies — Severity: Major

**Scope:** lines 212–214, 226–228. **Lenses:** implementation readiness,
codebase details.

Version Negotiation, Retry, and Stateless Reset have no active connection path.
Specify how receiving endpoint identity/generation propagates through reply
allocation, admission, send, and diagnostics. Test those replies on multiple
original bindings.

Evidence: `zquic/src/Zquic.hh:1451–1476` and 1338–1354 currently route these
operations through helpers tied to the single endpoint.

**AI Suggestion:** PROPOSE FIX.

**Justification:** The missing execution decision or claim qualification is
needed by an implementer and can be resolved from current source and the
selected protocol contract.

**Applied edit:** See `PA04 / Connectionless allocation and replies` in the revised plan. The original
finding text above retains its pre-edit line references.

### IR-05: Keep candidate responses free of ordinary frames — Severity: Major

**Scope:** lines 190–199. **Lens:** codebase details.

`buildPathResponse()` defaults to including a pending ACK
(`zquic/src/ZquicLink.hh:3062–3071`); its primary send uses that default
(3088–3100), and the server reuses it (`ZquicSrvLink.hh:410–418`). Routing that
packet to a candidate socket can send non-probing traffic before promotion.

Require probe-only composition before the promotion conditions hold, retaining
ACK and ordinary control work for the active path. Add a pending-ACK plus
preferred PATH_CHALLENGE test. RFC 9000 sections 9.1 and 9.6.2 supply the packet
classification and output restriction.

**AI Suggestion:** PROPOSE FIX.

**Justification:** The missing execution decision or claim qualification is
needed by an implementer and can be resolved from current source and the
selected protocol contract.

**Applied edit:** See `PA03 / Candidate transitions and output composition` in the revised plan. The original
finding text above retains its pre-edit line references.

### IR-06: Define candidate arbitration and promotion observations — Severity: Major

**Scope:** lines 186–202, 288. **Lenses:** implementation readiness,
codebase details.

Choose retain/reject/replace behavior when a different preferred family or
client tuple arrives during validation. Specify challenge/control cleanup,
timer cancellation, peer-CID association cleanup, and attempt fencing.

Also identify exactly which receive packet-number maximum qualifies non-probing
input and when that qualification is recorded relative to receive bookkeeping.
Define proof/input latch reset and both arrival orders in a transition table.
Test competing candidates and stale/reordered packets.

Evidence: `zquic/src/ZquicLink.hh:2548–2612` can overwrite the one candidate;
`onPathResponse()` promotes immediately on token match at 2744. These existing
mechanisms need explicit extension decisions.

**AI Suggestion:** PROPOSE FIX.

**Justification:** The missing execution decision or claim qualification is
needed by an implementer and can be resolved from current source and the
selected protocol contract.

**Applied edit:** See `PA03 / Candidate transitions and output composition` in the revised plan. The original
finding text above retains its pre-edit line references.

### IR-07: Prescribe congestion and recovery behavior on promotion — Severity: Major

**Scope:** lines 196–199. **Lens:** codebase details.

“Existing per-path” rules do not resolve how link-level RTT, NewReno, PTO, and
old-path packets behave. Specify preservation/reset for port-only and different-IP
changes, including cwnd, bytes in flight, ECN, and late ACK/loss accounting.
Name the transition owner and preserve retained records without full runtime reset.

Evidence: `zquic/src/ZquicLink.hh:352–353`, 429 hold link-level state;
2785–2839 promotes `Path` without an RTT/congestion transition; runtime reset at
3554–3557 discards more state than this repair permits.

**AI Suggestion:** PROPOSE FIX.

**Justification:** The missing execution decision or claim qualification is
needed by an implementer and can be resolved from current source and the
selected protocol contract.

**Applied edit:** See `PA03 / Promotion, congestion and retained recovery` in the revised plan. The original
finding text above retains its pre-edit line references.

### IR-08: Define an executable QIR environment contract — Severity: Major

**Scope:** lines 254–269. **Lenses:** implementation readiness, codebase details.

Name environment variables and typed `Env` fields. Decide original/preferred
port defaults, explicit-value precedence, interface/family discovery, selection
among multiple addresses, and missing-family behavior. Assign usage/runtime
outcomes to malformed configuration and discovery failure.

Evidence: `zhttp/interop/zhttpqir.hh:64–76` lacks these fields;
`zhttpqirimpl.cc:964–966` parses the existing port; `qir_endpoint.sh:10–12`,
27–28 derives addresses using positional `hostname -I` output.

**AI Suggestion:** PROPOSE FIX.

**Justification:** The missing execution decision or claim qualification is
needed by an implementer and can be resolved from current source and the
selected protocol contract.

**Applied edit:** See `PA06 / QIR environment and discovery contract` in the revised plan. The original
finding text above retains its pre-edit line references.

### IR-09: Define a safe activation checkpoint — Severity: Major

**Scope:** lines 138–141, 155–163, 176–228, 303–311.
**Lens:** implementation readiness.

PA02 can publish preferred transport parameters before PA03 validation and PA04
physical selection are integrated. Keep advertisement inactive until the entire
path works, or combine PA01–PA04 into one phase with an explicit activation
checkpoint. Specify focused checks establishing stable intermediate states.

This follows the standard's requirement for buildable, testable phases; it does
not require expensive full builds after every small task.

**AI Suggestion:** PROPOSE FIX.

**Justification:** The missing execution decision or claim qualification is
needed by an implementer and can be resolved from current source and the
selected protocol contract.

**Applied edit:** See `Edit boundary and activation checkpoint` in the revised plan. The original
finding text above retains its pre-edit line references.

### IR-10: Calibrate startup reachability wording — Severity: Nit

**Scope:** lines 146–148. **Lens:** style. **Action:** CALIBRATE.

Binding success proves local readiness, not client reachability. Replace
“exposes only reachable, ready bindings” with “advertises only successfully
bound, ready endpoints.” Keep client reachability in interoperability acceptance.

**AI Suggestion:** PROPOSE FIX.

**Justification:** The missing execution decision or claim qualification is
needed by an implementer and can be resolved from current source and the
selected protocol contract.

**Applied edit:** See `PA01 acceptance criterion` in the revised plan. The original
finding text above retains its pre-edit line references.
