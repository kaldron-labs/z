# test residue diagnosis


## Sessions

- [2026-10-18 08-51-09](../../../transcripts/rollout-2026-10-18T08-51-09-01a14e35-2aee-76a1-ac2a-aeb3160cc1b4.jsonl) — Investigate ZiTestResidue residue. `ZiTestResidue` is retaining most of this residue by design. On a failed test it leaves registered directories in place; on a later run, `dir()` renames each old directory to `.1`, `.2`, and so on, keeping up to eight per fixture name. You were right—I missed the rotated test logs. I removed 74 `*.log.1`–`*.log.8` files and verified that none remain. The only log-named files left in the repository root are `config.log` and `ChangeLog`.
