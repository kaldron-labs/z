# zxdp refactor


## Recovered documents

- [concepts_brief.md](recovered_concepts_brief.md)

## Sessions

- **2026-11-22 12:23:22** — Refactor zxdp $egm:egm-brainstorm. The main unresolved boundary is interface ownership: `zxdp_plugin.md` makes the plugin create named interfaces during `Env::init(cf)`, while the current contract has TCP take ownership of each device and drive its lifecycle. Updated zxdp_plugin_plan.md to use `REBUILD.md` for every rebuild, restricted to `zutcp`, `zfix`, and their dependencies. The plan excludes unrelated modules and everything beyond `zfix`, preserves the current configuration, and requires one shared eight-job jobserver. No rebuilds were run.
- **2026-11-22 12:28:48** — Updated concepts_brief.md with all seven reviews, preserved decisions, alternatives, and open risks. All seven reviewers completed; no failures or retries. Reviewer status and read evidence. Primary unresolved issue: deriving DPDK port and Linux routing identities from one configuration key. No production code changed or builds run.
