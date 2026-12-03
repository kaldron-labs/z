# codex plugin updates


## Sessions

- [2026-12-03 10-53-27](../../../transcripts/rollout-2026-12-03T10-53-27-01a23b89-ab51-7b02-8b51-12cc7a644f94.jsonl) — Yes. Your Codex CLI (0.173.0) checks configured Git marketplaces, including `egm`, in the background at startup. When a marketplace has changed, Codex refreshes the installed plugins from it. Startup code · Plugin refresh code To update EGM immediately, run `codex plugin marketplace upgrade egm`. Omit `egm` to refresh all configured Git marketplaces. CLI reference
