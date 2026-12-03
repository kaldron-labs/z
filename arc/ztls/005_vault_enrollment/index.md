# vault enrollment

## Artifacts

- [age.md](age.md) — `ZtlsAge` precursor implementation plan (formerly `arc/ztls3/age.md`)
- [goal.md](goal.md) — ZtlsVault design and implementation plan (formerly `arc/ztls3/goal.md`)
- [hpke.md](hpke.md) — Reusable `ZtlsHPKE` base-mode precursor (formerly `arc/ztls3/hpke.md`)
- [kem.md](kem.md) — `ZtlsKEM` implementation plan (formerly `arc/ztls3/kem.md`)
- [kem2.md](kem2.md) — `ZtlsKEM` hybrid precursor for `ZtlsAge` (formerly `arc/ztls3/kem2.md`)
- [plan.md](plan.md) — ZtlsVault implementation plan (formerly `arc/ztls3/plan.md`)
- [x25519.md](x25519.md) — `ZtlsPK` X25519 implementation plan (formerly `arc/ztls3/x25519.md`)

## Sessions

- [2026-11-25 21-51-04](../../../transcripts/rollout-2026-11-25T21-51-04-01a214b0-d9e4-73c3-9014-eeff1b9977c4.jsonl) — Search repo for private keys. I searched the 2,585 files checked into `HEAD`. I found private key material in six test files under `ztls/test`. I found no indication of a production private key. Removed the embedded private keys from all six flagged test files. Ztls now generates the keys on first run and reuses them from a Git-ignored cache. First-run setup requires Go 1.25+ to produce the independent reference fixtures. All 126 checks across 21 Ztls test programs passed.
