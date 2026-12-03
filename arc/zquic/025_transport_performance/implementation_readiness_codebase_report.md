# Codebase details review — repair 4

Reviewer: `egm-codebase-details`; status: completed; round: 1.
Target: `zquic_repair4.md`, lines 125–350.

Mandatory reads confirmed: reviewer persona, implementation-readiness standard,
entire target, `docs/GUIDELINES.md`, `docs/AUDIT.md`, `docs/BUILD.md`,
`zquic/GUIDELINES.md`, approved RFC 9000 sections 5.1.1, 9.6, 18.2, and relevant
runtime, endpoint, adapter, and shared fixture sources. No edits, builds, or
writes performed. Proposed functionality was treated as proposed work.

## codebase-1-1 — Major — Exact implementation boundary

Target: lines 129, 152–153, 178, 210, 232, 251–252, 282–290, 348–350.

Partial filenames and open-ended owner phrases do not supply exact
repository-relative files with Create/Modify/Delete actions. Fixture families
do not identify every file requiring changes. Actual locations include
`zquic/src/Zquic_.hh`, `zquic/itest/zquictxqueuetest.cc`,
`zhttp/itest/zhttpqirtest.cc`, and `zhttp/itest/qir-script-test.sh`. Shared provider
infrastructure exists at `zquic/test/ZquicFiniteProvider.hh:21–71`.

Supply a complete write allowlist with actions, including whether shared fixture
headers and build manifests change. This is one boundary finding.

## codebase-1-2 — Major — Actual receiving endpoint for initial connection path

Target: lines 180–185, 196–199.

PA03 carries `packetBuf->local` through frame/control processing but does not
explicitly change initial path initialization or define server-wide `local()`
with several originals.

Evidence:

- `zquic/src/ZquicSrvLink.hh:859–861` initializes the path with `app()->local()`.
- `zquic/src/Zquic.hh:1262` exposes one `m_localAddr`; lines 1370–1372 overwrite
  it from the ready endpoint.
- `zquic/src/Zquic.hh:1457` constructs `InitialInfo` without local metadata.
- `zquic/src/Zquic.hh:1498–1514` logs creation using server-wide `local()`.

With IPv4 and IPv6 originals, a connection can inherit another listener's
address. Updating `consumeFrames_()` is too late for initial handshake selection
and fallback. Specify how initial metadata selects and freezes the connection's
original binding and how acceptance/logging and server/per-connection APIs change.

## codebase-1-3 — Major — Connectionless output endpoint selection

Target: lines 212–214, 226–228.

Version Negotiation, Retry, and Stateless Reset lack a connection's active/probe
path. Their existing APIs lose the receiving endpoint.

Evidence in `zquic/src/Zquic.hh`:

- Lines 1451–1452 pass only the remote to Version Negotiation.
- Lines 1458–1460 pass only the remote to Retry.
- Lines 1466–1476 allocate/send Stateless Reset through common helpers.
- Lines 1338–1354 use the single inherited endpoint in those helpers.
- Lines 1594–1601 and 1783–1799 have no local endpoint constructor argument.

Define local selection and immutable identity/generation propagation for these
replies, including allocation, source, admission, and diagnostics. Test more than
one original binding.

## codebase-1-4 — Major — PATH_RESPONSE can coalesce non-probing ACK traffic

Target: lines 190–199.

The plan keeps ordinary traffic on the original path while replying from the
preferred endpoint, but the reused builder can cross that boundary.

Evidence:

- `zquic/src/ZquicLink.hh:3062–3071`: `buildPathResponse()` defaults
  `includeAck = true` and appends pending ACKs.
- Lines 3088–3100 use that default for the primary response.
- `zquic/src/ZquicSrvLink.hh:410–418` reuses the builder.
- RFC 9000 sections 9.1 and 9.6.2 classify an ACK-bearing packet as non-probing
  and restrict early non-probing output from the preferred address.

Prohibit ACK/ordinary-frame coalescing in candidate probe responses before
promotion conditions hold. Retain pending ACK work for the active path. Test a
preferred-path PATH_CHALLENGE while an ACK is pending.

## codebase-1-5 — Major — Single-candidate arbitration

Target: lines 186–195, 200–202, 288.

“Start or advance” does not choose behavior for another path while a candidate
exists, including simultaneous rebinding and both advertised families.

Evidence in `zquic/src/ZquicLink.hh`: lines 2548–2552 preserve a remote-matching
candidate; lines 2583–2584 otherwise reach `startPathValid()`; lines 2592–2612
overwrite challenge, deadline, attempt ID, and path; lines 2691–2692 compare
responses against the one current challenge.

Full path comparisons distinguish more competing candidates but do not choose
retain/reject/replace behavior. Define arbitration for preferred paths and
rebinding, including challenge/control retirement, timer handling, peer-CID
cleanup, and stale-response fencing. Add competing-candidate tests.

## codebase-1-6 — Major — Congestion/recovery transition is not specified

Target: lines 196–199.

“Existing per-path PMTU/congestion/recovery rules” does not identify a reusable
RTT/congestion migration policy.

Evidence in `zquic/src/ZquicLink.hh`: lines 352–353 have one link RTT estimator
and PTO backoff; line 429 has one NewReno controller; lines 2785–2839 replace
and validate `Path` and invoke callbacks without resetting/transferring RTT or
congestion. `zquic/src/ZquicSrvLink.hh:1010–1012` changes only the peer.
`ZquicLink.hh:3554–3557` resets congestion within runtime reset, which also
discards state the plan requires preserving.

Prescribe preservation/reset for port-only and different-IP changes: RTT, cwnd,
bytes in flight, PTO/backoff, ECN, and old-path packet accounting. Name the owner
and explain how recovery survives without charging ACK/loss to the wrong path.

## codebase-1-7 — Major — Library and deployment configuration remain undecided

Target: lines 131–135, 254–262, 267–269.

Typed addresses/environment values lack names, shape, defaults, precedence,
and discovery selection rules. The preferred port is only an example.

Evidence:

- `zquic/src/Zquic.hh:616`: `ServerParams` aliases `HubParams`.
- Lines 1318–1319 expose one IP/port app callback.
- `zhttp/interop/zhttpqir.hh:64–76` lacks original/preferred address fields.
- `zhttp/interop/zhttpqirimpl.cc:964–966` parses only `ZHTTP_QIR_PORT`.
- `zhttp/interop/qir_endpoint.sh:10–12`, 27–28 depend on positional
  `hostname -I` output.

Specify library declarations, environment names, parsing/role requirements,
defaults, explicit override precedence, deterministic multiple-address selection,
duplicate normalization/rejection, and valid absent-family combinations.
