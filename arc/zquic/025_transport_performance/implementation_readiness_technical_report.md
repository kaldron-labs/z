# Implementation readiness review — repair 4

Reviewer: `egm-implementation-readiness`; status: completed; round: 1.
Target: `zquic_repair4.md`, lines 125–350.

Mandatory reads confirmed: reviewer persona and implementation-readiness
standard in full; entire target; supplied RFC 9000 sections 9.6, 5.1.1, 18.2;
repository `docs/GUIDELINES.md`, `docs/AUDIT.md`, `zquic/GUIDELINES.md`; relevant
server, path, and QIR source. No edits, builds, or writes performed.

The implementation range does not yet pass the zero-decision standard.

## readiness-1-1 — Major — Exact file boundary is incomplete

Target: lines 129, 152–153, 178, 210, 232, 251–252, 282–290, 348–350.

Owner lists use basenames and open-ended phrases such as “applicable endpoint
declarations,” “existing path/migration types,” “existing tests/documentation,”
and “relevant supplementary guidance.” The verification table names targets or
directories rather than exact files. The document cannot supply the standard's
required Phase 5 write allowlist.

Required decision: enumerate repository-relative paths for every permitted
source, test, build-input, and documentation change, including files to create.
Resolve open-ended owner references against that list.

## readiness-1-2 — Major — The server configuration API remains undesigned

Target: lines 131–135.

“Add server-owned configuration” does not specify its type, public accessor
signatures, storage location, or exact normalization/rejection rules. The
existing app configuration pattern still leaves the API to the implementer.
Duplicate handling is ambiguous: context permits reuse of identical physical
bindings, whereas the step says to validate duplicates and avoid pointless
migration.

Required decision: specify the typed configuration shape and app accessors;
define interaction with `localIP()`/`localPort()`; give exact rules for omitted
families, identical original/preferred pairs, cross-role duplicates, zero ports,
and configurations with no effective alternative.

Evidence: `ServerParams` aliases `HubParams`, while `Server` supplies
app-overridable `localIP()` and `localPort()` defaults. Choosing the new entry
point is a public API decision.

## readiness-1-3 — Major — Endpoint selection before an active connection path

Target: lines 180–185 and 212–214.

The path step covers frame/control processing; the output step selects from a
Tx-owned active or probe path. Neither specifies how the receiving endpoint
reaches initial path initialization or connectionless responses. Multiple
original bindings cannot use one server-wide address or default endpoint.

Required decision: carry the receiving local address and physical endpoint
identity into initial setup and Version Negotiation, Retry, and stateless-reset
allocation/submission. Define the connection's original endpoint; test replies
on the receiving binding.

Evidence: `SrvLink::receivedRouted()` initializes the path using `app()->local()`
(`zquic/src/ZquicSrvLink.hh:861`). `Server::routeLong()` passes only the peer to
`sendVerNeg()` and `sendRetry()` (`zquic/src/Zquic.hh:1452–1460`). Stateless reset
also uses common allocation/send helpers. This is a missing extension
requirement, not a defect attributed to an already implemented feature.

## readiness-1-4 — Major — Candidate arbitration and promotion transition rules

Target: lines 186–202.

The plan keeps one candidate and requires proof plus fresh non-probing input.
It does not decide what happens when another eligible path arrives while a
candidate is active: preferred IPv6 during IPv4 validation, or a new client
tuple during an existing attempt. It does not identify the packet-number
maximum used for qualification or the observation point relative to receive
bookkeeping.

Required decision: specify candidate reuse/replacement/refusal, attempt fencing,
reset of proof/input latches, and exact packet-number comparison and observation
point in a transition table. Add deterministic competing-path/reordering tests.

Evidence: `observePathRxTx()` reuses a remote-matching candidate, otherwise can
replace it through `startPathValid()` (`zquic/src/ZquicLink.hh:2549–2585`).
`onPathResponse()` currently promotes immediately on token match (line 2744).
RFC 9000 section 9.6.2 requires non-probing input with a new largest packet number.

## readiness-1-5 — Major — QIR configuration contract is not executable

Target: lines 254–269.

Environment names, representations, defaults, precedence, and address selection
remain undecided. The preferred port is an example. Implementers must design
the contract between the shell entrypoint, `Env`, `loadEnv()`, and `HQServer`.

Required decision: name variables and typed fields; specify defaults/override
precedence; define discovery by interface/family and behavior for multiple or no
eligible addresses; assign usage/runtime exit outcomes to malformed inputs and
discovery failures.

Evidence: `loadEnv()` parses `ZHTTP_QIR_PORT`
(`zhttp/interop/zhttpqirimpl.cc:964–966`); the entrypoint derives addresses from
positional `hostname -I` output. A replacement needs an explicit contract.

## readiness-1-6 — Major — Safe intermediate activation checkpoints are absent

Target: lines 138–141, 155–163, 176–228, 303–311.

PA01 permits advertisement after bindings are ready; PA02 publishes the parameter
before PA03 validation and PA04 endpoint output selection. The plan does not
keep incomplete support inactive or combine the work into one activation phase.
Deferring an expensive build does not define stable, testable phase boundaries.

Required decision: combine PA01–PA04 into one phase with an activation checkpoint,
or state how incomplete phases remain inactive and which focused checks establish
stability. Advertise only after routing, validation, and endpoint output integrate.

Rationale: the standard requires stable, buildable, testable incremental phases.
Early advertisement exposes incomplete protocol behavior.
