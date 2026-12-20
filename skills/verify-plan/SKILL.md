---
name: verify-plan
description: Review an implementation plan before coding for scope creep, API and naming consistency, validation, runtime costs, and verifiable acceptance criteria.
---

## Review questions

Key implementation plan questions:
1. Is there any scope creep?
2. Is this a clean and consistent evolution of the API surfaces and internal design?
3. Is the naming clean, consistent and aligned with guidelines?
4. Is any unnecessary validation or processing introduced?
5. Are any performance impairments introduced?
6. Is any O(N) (or worse) processing introduced that could be O(log(N)) or O(1)?
7. Is any excessive, repeated or over-elaborated validation or contingency handling introduced?
8. Is any unnecessary copying or dynamic memory allocation introduced?

APIs must prevent exploitation, however the following are prohibited:
- Elaborate complex code for exceptional, unintended, malicious or byzantine contingencies
- Conformance policing (rejecting valid intelligible inputs for purely technical non-conformance)
All genuinely invalid API uses should result in rapid and deterministic error/failure

## Acceptance criteria

All implementation plan acceptance criteria must include successful verification.
