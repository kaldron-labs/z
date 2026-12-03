# fix unnecessary casts


## Sessions

- **2026-11-02 14:38:50** — Fix unnecessary casts. Stopped rebuilding/testing. The cleanup is applied across the codebase, including `zprotoc` output, using built-in conversions in place of redundant casts and pointer/length reconstruction. Unrelated edits remain untouched.
