# Verify audit flag migration

Compared `docs/audit.md` from the parent of migration commit `f2a4a4d6b`
with the four references linked by the [audit skill](../../../skills/audit/SKILL.md).
Each flag matches verbatim, including its severity, detection criteria,
rationale, and repair guidance. The comparison allowed only the relative
Markdown link paths to differ. The error representation permitted-use note
also matches verbatim.

| Reference | Red | Amber |
| --- | ---: | ---: |
| [Code structure](../../../skills/audit/references/code-structure.md) | 16 | 3 |
| [Memory](../../../skills/audit/references/memory.md) | 13 | 8 |
| [Control flow](../../../skills/audit/references/control-flow.md) | 11 | 5 |
| [Framework](../../../skills/audit/references/framework.md) | 6 | 3 |
| Total | 46 | 19 |
