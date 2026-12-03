---
name: planning-clarification
description: Resolve numbered questions in an existing Z plan and simplify its implementation against goal.md.
---

# Planning and clarification workflow

`plan.md`: iterate and append numbered open questions and/or ambiguities to clarify requirements; question numbering is final - no renumbering when the document is further edited and questions are subsequently resolved

Resolve the numbered open questions with the user; retain their numbers and record the answers.

`plan.md`: update to prescribe implementation

`plan.md`: iterate and append numbered open questions and/or ambiguities to clarify implementation; question numbering is final - no renumbering when the document is further edited and questions are subsequently resolved

Resolve the numbered open questions with the user; retain their numbers and record the answers.

`plan.md`: act as a skeptical principal software engineer; scrutinize the intended implementation against the original `goal.md`; your goal is to simplify and delete redundant functionality, data structures, modules, algorithms and validations:
1. pressure test the need for every element
  - delete unnecessary elements
  - simplify the design as much as possible
  - do not overengineer
  - do not redundantly over-validate
2. align each implementation element with `docs/guidelines.md`
  - align all names to naming rules
  - check intended implementation against all [audit flags](../audit/SKILL.md)
  - add references to specific guidelines that apply in each case
  - prescribe correct use of Z framework, e.g. `ZtScratch`
3. do not hand-code or reimplement Z framework capabilities, particularly:
  - do not hand-code formatting or parsing (e.g. JSON, numbers)
  - do not redundantly cast between convertible types
  - do not heap-allocate unnecessarily (use stack-allocated heap-fallback scratch capabilities)

`plan.md`: update for sliced phases, with interim acceptance criteria between each phase

`plan.md`: perform final review and update for internal consistency

`plan.md`: intentional breaking change:
- propagate to all dependents
- do not retain legacy compatibility

Run `scripts/zverify check --path PATH_TO_DOCUMENT` on the plan or requirements
document before handing it back. On native Windows use `scripts/zverify.cmd`.
