# Style review — repair 4

Reviewer: `egm-style`; status: completed; round: 1.
Target: `zquic_repair4.md`, lines 125–350.

Mandatory reads confirmed: reviewer persona, entire target, and supplied RFC
9000 sections 9.6 (including subsections), 5.1.1, and 18.2. No additional style
standard assigned. Review was read-only.

## style-1-1 — Nit — Startup reachability claim

Affected scope: lines 146–148. Action: CALIBRATE.

The startup acceptance criterion says preferred-enabled startup “exposes only
reachable, ready bindings.” Successful socket binding and readiness accounting
establish local readiness; they do not establish network reachability from
clients. This wording conflates the startup check with the later interoperability
check.

Change this criterion to “advertises only successfully bound, ready endpoints,”
and retain client reachability as a verification requirement in PA06 and the
interoperability gates.

No Blocker or Major style findings.
