# send commit callback


## Sessions

- [2026-11-16 20-10-34](../../../transcripts/rollout-2026-11-16T20-10-34-01a1e5fb-9dfa-7101-a2d1-c36b467c77a3.jsonl) — The current `zutcp` implementation already avoids heap allocation for `commitFn`. - ZutcpConnection.hh:4421 stores the context on the stack and binds `&context` to a captureless lambda. Not with that signature: `bool (*)()` cannot carry the per-send context. You could use a function pointer plus a separate context argument: ```cpp using CommitFn = bool (*)(void *); ``` Then pass both `commitFn` and `void *context` to `send`.
