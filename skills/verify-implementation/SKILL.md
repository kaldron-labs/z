---
name: verify-implementation
description: Review a Z implementation or diff for API consistency, scope and performance, or audit a plan's implementation for repository violations, storage costs and thread ownership.
---

# Verify a Z implementation

Choose the scope from the request.

- **Review a diff or implementation.** Use the request, contract or approved
  plan to establish the intended behavior. Report findings without editing
  files unless the user asks for fixes.
- **Audit a plan or slice.** Read `plan.md` and restrict the audit to the
  planned work under review. Apply the review questions below and complete
  [change verification](#change-verification). Repair demonstrated violations
  within scope unless the user requests a report only.

Follow [AGENTS.md](../../AGENTS.md) and [Z's engineering principles](../../docs/guidelines.md).
Identify the baseline, isolate the changes and state any scope assumptions.
Trace representative calls through the changed code and check the relevant tests.

## Review questions

Key implementation verification questions:
1. Was there any scope creep?
2. Is this a clean and consistent evolution of the API surfaces and internal design?
3. Is the naming clean, consistent and aligned with guidelines?
4. Was any unnecessary validation or processing introduced?
5. Were any performance impairments introduced?
6. Was any O(N) (or worse) processing introduced that could be O(log(N)) or O(1)?
7. Was any excessive, repeated or over-elaborated validation or contingency handling introduced?
8. Was any unnecessary copying or dynamic memory allocation introduced?

APIs must prevent exploitation, however the following are prohibited:
- Elaborate complex code for exceptional, unintended, malicious or byzantine contingencies
- Conformance policing (rejecting valid intelligible inputs for purely technical non-conformance)
All genuinely invalid API uses should result in rapid and deterministic error/failure

### Evidence for each question

1. Tie each new behavior, option, abstraction or refactor to a requirement or
   a necessary consequence. Account for dependent caller updates and tests.
   Flag speculative features and unrelated cleanup.
2. Compare declarations and call sites before and after the change. Check that
   new operations, defaults, ownership and error semantics fit related APIs.
   Look for overlapping entry points, exposed implementation details and
   callers left behind by a breaking change.
3. Read names at the point of use. Compare them with the module's vocabulary
   and [style guide](../../docs/style.md). Flag synonyms for the same concept
   or names that mislead callers about units, side effects, ownership or
   lifetime.
4. Identify where each invariant is established and whether it can change
   before use. Look for repeated checks, parsing, conversions or scans.
   Explain what makes reuse or removal safe across all affected entry points.
5. Compare the old and new paths at realistic call rates and input sizes.
   Prioritize latency. Check for extra copies, allocations, contention, round
   trips and worse scaling. Separate measured regressions from costs inferred
   from code and identify what to measure when the impact is uncertain.
6. Trace invalid arguments and out-of-order or repeated calls. A deterministic
   error or failure suffices when it preserves safety, bounds resource use and
   leaves state consistent. Question retries, bookkeeping or attempts to infer
   caller intent beyond that contract. Keep safeguards needed to prevent
   corruption, leaks or crashes. For example, a second `commit()` can return
   an invalid-state error without caching the first result unless the API
   promises replay.

## Change verification

For a plan audit, check every [audit flag](../audit/SKILL.md#find-the-applicable-flags)
within the plan or slice. Compare the implementation and tests with the
acceptance criteria. From the checkout root, run
`scripts/zverify --json --change BASE PLAN_PATH` with the plan's baseline
and the relevant files or directories. On native Windows use
`scripts/zverify.ps1`. Inspect the source evidence and coverage gaps against
the plan, including the following checks.

### Storage and processing

- For each new in-memory container, consider whether a simpler algorithm can
  remove it, reduce its size or consolidate it with another container.
- Trace parsing, transformation, building, formatting and marshalling in both
  directions. Look for repeated evaluation of stable expressions and outputs
  that can be retained and reused. Check for Z facilities that replace manual
  conversions, printing, scanning or byte swapping.
- Account for every copy and heap allocation. Check whether ownership permits
  in-place mutation or copy elision and whether stack scratch space with heap
  fallback such as `ZtScratch` fits the workload.

### Link, session and connection state

- Identify counters or values already maintained by dependencies or lower
  layers. Simplify or consolidate duplicate state.
- Check that each member is clearly marked immutable after initialization,
  Rx-owned or Tx-owned (only the named thread mutates it after initialization),
  or shared (protected by a lock or atomic). Minimize contention by moving
  shared state to an owning shard where possible.
- Verify shard assertions. Treat cross-shard access to Rx-owned or Tx-owned
  state as a fatal error. Allow inconsistent snapshots for telemetry and logging.
- Check that Rx-owned, Tx-owned and shared fields form separate cache-line
  aligned groups, ordered largest to smallest within each group. Inspect all
  bases, including multiple inheritance, and contained objects. A class with
  its own aligned groups must flatten and consolidate any such groups it
  inherits or contains, using CRTP where appropriate.

### C++ declarations

Check logical parameter groups and template layout in
[wrapped declarations](../audit/references/code-structure.md#multiline-declarations)
and declarator columns in [nested structs and classes](../audit/references/code-structure.md#nested-data-members).
Verify that explicit template arguments cannot bypass
[function template constraints](../audit/references/code-structure.md#sfinae-parameter-constraints)
and that predicate-only `decltype` probes enforce the intended participation condition.

## Repairs and report

Follow the [repair procedure](../audit/SKILL.md#repair-procedure) for each
finding. When making fixes, verify the affected behavior and rerun the
relevant checks. Report what changed and what remains unverified.

Lead with findings in descending order of impact. For each, cite the file and
line, show the triggering call or condition, explain the consequence and
recommend the smallest correction. Combine overlapping findings. If none are
substantiated, say so. Note any unverified assumptions or gaps in test or
benchmark coverage that affect the conclusions.
