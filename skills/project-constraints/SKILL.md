---
name: project-constraints
description: Apply Z design constraints when scoping dependencies, vertical slices, and acceptance criteria in a brief or plan.
---

# Project constraints for EGM

Carry these constraints into the brief, draft, and reviewer reading lists:

- Explain how existing behavior will change. Identify impacted files, APIs,
  components, data flows, threads, timers, network behavior, and storage as relevant.
- Verify the actual behavior of every newly depended-on API against its intended
  use. Reuse and enhance existing Z utilities and test frameworks; factor shared
  requirements into common code. Use succinct names consistent with the repository.
- Sequence vertically sliced features and sub-features by their dependencies.
  Complete each sub-feature end to end within a phase rather than sequencing
  strictly by architectural layer. Identify any skeletons needed by later slices.
- Include implementation details, necessary code snippets, refactoring, new and
  modified files, and planned tests. Each slice must have handoff acceptance
  criteria, including guideline audits and repair of findings before proceeding.
- Include the [build and test constraints](../build-and-test/SKILL.md) in the plan.
  Align verification milestones with slice handoffs and defer dependent rebuilding
  to the final milestone.
- Intentional breaking changes propagate throughout dependent code, tests, and
  documentation. Do not add compatibility shims or retain legacy APIs to reduce
  the change's reach. Carry this explicit non-goal into EGM's migration review.
