# zof extension rename


## Sessions

- [2026-12-02 19-30-19](../../../transcripts/rollout-2026-12-02T19-30-19-01a2383c-8267-7d80-8c50-898faa77db8c.jsonl) — Renamed the PostgreSQL extension from `libz` to `zof` and pushed commit `b84b1f1` to `origin/main`. In new databases, run `CREATE EXTENSION uint;` followed by `CREATE EXTENSION zof;`. Verified on PostgreSQL 16.3. Updated the PostgreSQL extension guide with build and installation instructions, SQL examples for `zdecimal`, `ztime`, and `zbitmap`, and guidance for databases that still use `libz`. Corrected the dependency guide to identify the dedicated PGXS install component.
