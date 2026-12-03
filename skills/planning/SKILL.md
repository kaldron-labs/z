---
name: planning
description: Draft, revise, or review plan.md from a Z concepts brief and resolve EGM design findings.
---

# EGM drafting, review, and resolution

Follow the [shared EGM guidance](../EGM.md).

```text
$egm-draft concepts_brief.md
```

Use EGM's design template and section-by-section drafting workflow. Supply the
[project constraints](../project-constraints/SKILL.md), `goal.md`, relevant code, and any existing plan and
feedback as context. EGM normally writes `design_draft.md`. Once drafted, move
that document to `plan.md` before review and keep `plan.md` as the single working
design and implementation plan thereafter. When revising an existing `plan.md`,
target it explicitly rather than creating a competing draft. Do not overwrite an
existing plan without incorporating its decisions and details.

```text
$egm-review plan.md
$egm-resolve
```

Run EGM's software design review: initial zoom-out, comprehension, design critique,
intermediate zoom-out, and implementation readiness. Resolve the resulting
reports in the drafting conversation with `$egm-resolve`, identifying `plan.md`
and the actual report paths. Apply the author's resolutions, then re-review as
needed. Read `plan.feedback.md` if present. Preserve stable question numbers and
resolved answers through every revision.

For a focused review against selected standards, use:

```text
$egm-review-loop Review plan.md against the applicable repository guidelines and the project constraints in skills/project-constraints/SKILL.md; select the relevant reviewers and standards.
```

Use the installed skill's convergence and approval rules. Document review does
not replace the [implementation audit](../implementation-audit/SKILL.md). Before implementation, obtain approval
of `plan.md`, with requirements, design, phased work, tests, acceptance criteria,
and resolved blocking questions all recorded in the document.

Apply the [planning and clarification workflow](../planning-clarification/SKILL.md) and, for protocol work, the [protocol requirements](../protocol-validation/SKILL.md).

Run `scripts/zverify check --path PATH_TO_DOCUMENT` on the plan or requirements
document before handing it back. On native Windows use `scripts/zverify.cmd`.
