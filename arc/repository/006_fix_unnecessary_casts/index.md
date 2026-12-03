# fix unnecessary casts


## Sessions

- [2026-11-02 14-38-50](../../../transcripts/rollout-2026-11-02T14-38-50-01a19cb2-dc97-71c2-9abd-fc741787dabd.jsonl) — Fix unnecessary casts. Stopped rebuilding/testing. The cleanup is applied across the codebase, including `zprotoc` output, using built-in conversions in place of redundant casts and pointer/length reconstruction. Unrelated edits remain untouched.
