# zutcp improvements


## Recovered documents

- [zquic_speed2.md](recovered_zquic_speed2.md)

## Sessions

- **2026-11-26 15:52:40** — Assess zutcp improvements for zquic. Yes. The first change I’d make in `zquic` is to stop reinstalling server CID routes after every successfully processed datagram. The first change I’d investigate below `zquic` is how native UDP handles a transient transmit refusal. Committed and pushed `cd46103e5` to `origin/main`. The commit includes the CID routing and native UDP changes and their tests. The staged documentation rename remains staged, and the ignored plan remains local.
- **2026-11-26 16:17:04** — Implementation readiness fails on two blockers. CID binding and cleanup lack ownership rules for collisions and stale callbacks. Native UDP needs a provider result that distinguishes a leased slot from an invalid slot before the adapter writes headers. Major gaps cover failed CID issuance, waking parked endpoints when a provider stops, exact file boundaries and phase checkpoints, deterministic deferred-send fixtures, and reproducible performance decisions. The review covered lines 5–56, the implementation-readiness standard, and all 22 linked local files. No files were changed.
- **2026-11-26 16:17:10** — The plan falls short of implementation readiness in four areas. - Major, lines 11–21. The router can overwrite another link’s active CID, and teardown tombstones the original DCID even when publication failed. Issuance also publishes the Tx validity snapshot before the route-binding hook. Specify ownership checks, partial-setup rollback, and the disposition of a failed issuance. Preserve the runtime stateless-reset fixture that overrides `installRoutes()`. - Major, lines 30–37. Both providers use the same pre-framing `txReady()` result for an unknown slot and a leased slot.
- **2026-11-26 16:17:15** — Reviewed lines 5–56 against all 22 linked sources. The two material clarifications concern what the existing CID issuance hook guarantees and how to distinguish local UDP acceptance from peer delivery. Sent the line-specific findings and source references to the coordinating agent. No files changed.
