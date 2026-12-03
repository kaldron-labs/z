# audit ctad deduction guides


## Sessions

- [2026-10-18 11-47-12](../../../transcripts/rollout-2026-10-18T11-47-12-01a14ed6-56ce-7f91-9e4e-ab00b4b84b25.jsonl) — Audit CTAD deduction guides. Audited the codebase and simplified all 45 matching declarations to `T y{x};`. Added the needed deduction guide for Zfb::Builder; the other types can already deduce their template arguments. The remaining-pattern search and `git diff --check` are clean. The selective rebuilds passed: `make -C zfb/src -j2` and `make -C zhttp/src -j2` both completed successfully. No test or integration directories were rebuilt.
