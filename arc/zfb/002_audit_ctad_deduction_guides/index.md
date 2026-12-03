# audit ctad deduction guides


## Sessions

- **2026-10-18 11:47:12** — Audit CTAD deduction guides. Audited the codebase and simplified all 45 matching declarations to `T y{x};`. Added the needed deduction guide for Zfb::Builder; the other types can already deduce their template arguments. The remaining-pattern search and `git diff --check` are clean. The selective rebuilds passed: `make -C zfb/src -j2` and `make -C zhttp/src -j2` both completed successfully. No test or integration directories were rebuilt.
