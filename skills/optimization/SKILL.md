---
name: optimization
description: Simplify and correct the diff for a Z plan, remove duplication, and check for regressions.
---

# Optimize and Correct Design and Implementation

## Act as a principal software engineer who is the leading global expert in the field

Task Steps:
1. Read `plan.md`
2. Use version control to understand the code changes associated with implementing `plan.md`
3. SCRUTINIZE the modified modules, functions and logic
4. AUDIT code against `docs/guidelines.md`, checking all [audit flags](../audit/SKILL.md): repair any findings
5. UNIFY repeated code/logic by factoring out common code:
  - move common code to the most appropriate source file based on the structure and conventions of the existing codebase
6. SIMPLIFY and shorten redundant/complex logic such as:
  - highly nested if statements
  - repeated code blocks that are near-identical
7. DELETE legacy and redundant code that is no longer needed
8. Ensure test coverage of the new code
9. Correct any regressions introduced

Run `scripts/zverify --json --change BASE` before and after the repair,
passing target files or directories to narrow the check as needed. Review the
source evidence before changing behavior, and use `--apply` for authorized
repairs. On native Windows use `scripts/zverify.cmd`.
