---
name: z-skills
description: Select a repository development skill when a user asks which Z workflow fits a task or where to find its instructions.
---

# Find a Z development skill

Match the requested outcome to a row and open that skill’s `SKILL.md`. Follow
its links as the work requires them. For a question about which skill to use,
give the matching file and explain when to use it. For a request to do the
work, follow the selected skill within the requested scope.

| When the user wants to… | Read |
| --- | --- |
| Trace current behavior or establish an EGM directory contract | [discovery](../discovery/SKILL.md) |
| Turn a goal into agreed requirements | [requirements](../requirements/SKILL.md) |
| Draft a plan or run a design review | [planning](../planning/SKILL.md) |
| Port a C library to C++ and vertically integrate it into Z in verified stages | [import-c-library](../import-c-library/SKILL.md) |
| Define slice boundaries, dependencies, and acceptance criteria | [project-constraints](../project-constraints/SKILL.md) |
| Resolve open questions or simplify an existing plan | [planning-clarification](../planning-clarification/SKILL.md) |
| Check an implementation plan for scope, API consistency, runtime costs, and acceptance criteria | [verify-plan](../verify-plan/SKILL.md) |
| Decide which protocol validations and interoperability checks belong in a plan | [protocol-validation](../protocol-validation/SKILL.md) |
| Implement an approved plan | [implementation](../implementation/SKILL.md) |
| Review a diff for API consistency, scope and runtime cost or audit an implementation against its plan | [verify-implementation](../verify-implementation/SKILL.md) |
| Run a task autonomously with authorized system and network access, out-of-sandbox execution, and `sudo` | [yolo](../yolo/SKILL.md) |
| Choose build and test milestones | [build-and-test](../build-and-test/SKILL.md) |
| Check code against repository policy or investigate a flagged violation | [audit](../audit/SKILL.md) |
| Simplify a completed implementation and correct regressions | [optimization](../optimization/SKILL.md) |
| Check for design drift or resume work after a goal changes | [maintenance](../maintenance/SKILL.md) |

If a sibling skill is missing from this table, check its frontmatter description.

When editing this index or adding a workflow, run
`scripts/zverify skills` to check maintained links and agent
discovery routes. On native Windows use `scripts/zverify.ps1`.
