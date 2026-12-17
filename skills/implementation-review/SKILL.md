---
name: implementation-review
description: Review a Z implementation or diff for API consistency, scope creep, redundant work, performance regressions, naming, and excessive handling of API misuse.
---

# Review an implementation

Establish the intended behavior from the request, contract, or approved plan.
Identify the comparison baseline and isolate the changes under review. If the
scope is unclear, state what you can establish and flag any assumptions.
Follow [AGENTS.md](../../AGENTS.md) and [Z's engineering principles](../../docs/guidelines.md).
Trace representative calls through the changed code and check the relevant
tests. Report findings without editing files unless the user requests fixes.

## Review questions

1. **Does the API evolve consistently?** Compare declarations and call sites
   before and after the change. Check that new operations, defaults, ownership
   and error semantics fit related APIs. Look for overlapping entry points,
   exposed implementation details and callers left behind by a breaking change.
2. **Did the scope grow?** Tie each new behavior, option, abstraction or
   refactor to a requirement or a necessary consequence. Account for dependent
   caller updates and tests. Flag speculative features and unrelated cleanup.
3. **Can validation or processing be removed?** Identify where each invariant
   is established and whether it can change before use. Look for repeated
   checks, parsing, conversions or scans. Explain what makes reuse or removal
   safe across all affected entry points.
4. **What costs did the change add?** Compare the old and new paths at realistic
   call rates and input sizes. Prioritize latency. Check for extra copies,
   allocations, contention, round trips and worse scaling. Separate measured
   regressions from costs inferred from code and identify what to measure
   when the impact is uncertain.
5. **Are names clear and consistent?** Read names at the point of use. Compare
   them with the module's vocabulary and [style guide](../../docs/style.md).
   Flag synonyms for the same concept or names that mislead callers about
   units, side effects, ownership or lifetime.
6. **Is the response to misuse proportionate?** Trace invalid arguments and
   out-of-order or repeated calls. A deterministic error or failure suffices
   when it preserves safety, bounds resource use and leaves state consistent.
   Question retries, bookkeeping or attempts to infer caller intent beyond
   that contract. Keep safeguards needed to prevent corruption, leaks or
   crashes. For example, a second `commit()` can return an invalid-state error
   without caching the first result unless the API promises replay.

## Report

Lead with findings in descending order of impact. For each, cite the file and
line, show the triggering call or condition, explain the consequence and
recommend the smallest correction. Combine overlapping findings. If none are
substantiated, say so. Note any unverified assumptions or gaps in test or
benchmark coverage that affect the conclusions.
