# dispatch complexity


## Sessions

- **2026-10-31 12:33:26** — Explain ZfixDispatch complexity. `ZfixDispatch` is complex because it does substantially more than the legacy dispatcher: it resolves a message type while also managing schema-aware parsing and conversion into the selected C++ object. Implemented the plan: removed schema merging and projection, added allocation-free selector inspection, and migrated Tx/restore checks. Zfix builds cleanly; unit, TCP/TLS integration, ASan/LSan, and scoped Valgrind checks pass. The top-level build fails in unrelated ZhttpTLS code.
