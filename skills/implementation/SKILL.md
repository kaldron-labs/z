---
name: implementation
description: Implement an approved Z plan phase by phase, including dependent changes and planned tests.
---

# Implement New Feature

Work autonomously within the access granted for the task.

## Act as a principal software engineer who is the leading global expert in performance-oriented C++ systems and network programming

Task: Execute the design and implementation plan in `plan.md`.

IMPORTANT
- READ `plan.md` FULLY
- FOLLOW the "Detailed Design and Implementation Plan" section in `plan.md`
  - execute the plan phase by phase
- Think deeply when executing the plan
- Read `AGENTS.md`, `docs/guidelines.md` and relevant EGM contracts to understand the existing codebase
- Align with `AGENTS.md` and `docs/guidelines.md`
- Group related parameters on their own lines where practical when wrapping
  C++ function, constructor, or template declarations. Start a wrapped template
  declaration with `template <` on its own line and close `>` after the final
  parameter group. [Multiline layout](../../docs/style.md#multiline-layout)
- Carry the data-member declarator column across inline struct and class
  definitions, shifting it two spaces right per nesting level.
  [Nested data members](../../docs/style.md#nested-data-members)
- Put constraint-only SFINAE in the type of an unnamed template parameter
  defaulted to zero. Preserve expression detection where participation
  depends on well-formedness.
  [SFINAE parameter constraints](../../docs/cpp.md#sfinae-parameter-constraints)
- This is an intentional breaking change: do not retain legacy compatibility
  - propagate API changes to dependent code
- Re-use existing utilities, implementations, libraries and code modules as needed
  - Search the codebase for relevant implementations and patterns
  - Examine existing similar features and related code
  - Prefer re-use and enhancement of common code to duplicative new code and bloat
  - Prefer cascading breaking API changes throughout the codebase to shims and backwards compatibility
  - Enhancing and refactor existing code as described in the plan
- IMPORTANT - include new tests as specified in the plan
- CRITICAL - DO NOT deviate from the plan in `plan.md`
- If uncertain, stop and output open questions so the user can amend the plan with clarifications

At each planned slice handoff, run the
[change-scoped implementation audit](../implementation-audit/SKILL.md#change-verification)
for the slice. Use [build-and-test](../build-and-test/SKILL.md) for the
framework suites specified by the plan.
