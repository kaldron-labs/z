# explain codex mcp miss


## Sessions

- [2026-11-22 11-33-05](../../../transcripts/rollout-2026-11-22T11-33-05-01a20307-ffb6-7a20-97db-c1a2c5fc222c.jsonl) — Explain Codex MCP miss. The strongest explanation is Codex’s explicit `rg`-first instruction, combined with skipping MCP discovery. I checked the original session behind the trace: - Its base instructions say: “When you search for text or files, you reach first for `rg` or `rg --files`.” - `mcp__gtags_mcp` was listed as an available deferred tool namespace, but Codex never inspected its tools. - It immediately ran `rg` for `netmask`, found the declaration and use, then continued with shell searches. See trace.md:13. - There was no MCP search attempt or MCP error in that session.
