---
name: maintenance
description: Check Z design documents for drift and route follow-up work when a design, goal, or implementation changes.
---

# Maintenance

Follow the [shared EGM guidance](../EGM.md).

For follow-up corrections and optimization, use the [optimization](../optimization/SKILL.md) and [implementation audit](../implementation-audit/SKILL.md)
prompts against the relevant `plan.md` work. For changed goals, return to [discovery](../discovery/SKILL.md),
[requirements](../requirements/SKILL.md) and [planning](../planning/SKILL.md) before implementation.

Use `$egm-drift-report <design-document-directory>` to compare maintained design
documents with current code. Scope it to the relevant directory and resolve
reported differences deliberately. Use `$egm-review plan.md` for revised designs
and the full [implementation audit](../implementation-audit/SKILL.md) for code changes.

Run `scripts/zverify --json --change BASE` once for a mixed repository change.
Review the applicable C++, Markdown, and skill findings together with any
coverage gaps. On native Windows use `scripts/zverify.cmd`.
