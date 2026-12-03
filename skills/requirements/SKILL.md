---
name: requirements
description: Turn goal.md and existing feedback into an agreed Z concepts brief using EGM.
---

# Requirements analysis

Follow the [shared EGM guidance](../EGM.md).

```text
$egm-brainstorm Use goal.md as the goal. Apply skills/project-constraints/SKILL.md's project constraints and record the agreed requirements in concepts_brief.md.
```

Read `goal.md` fully. Bring existing `requirements.md`, `requirements.new.md`, and
`requirements.feedback.md` into the brief when present, preserving decisions and
important detail. Use EGM for clarification, alternatives, feasibility, scope,
and concept review; do not maintain a second requirements workflow alongside it.
Research comparable implementations and underlying API behavior as needed.

Keep numbered questions stable: append new numbers, record answers against their
original numbers, and never renumber resolved questions. Carry these records
forward into the design. Raise highly complex or infeasible requirements with
their technical reasons so the author can resolve them.

Run `scripts/zverify check --path PATH_TO_DOCUMENT` on the plan or requirements
document before handing it back. On native Windows use `scripts/zverify.cmd`.
