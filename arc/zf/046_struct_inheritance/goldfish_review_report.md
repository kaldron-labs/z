# Goldfish Annotated Review Report

**Target** [ZfDerive and ZfStructRenderWith plan](plan.md), full file.
The numbering follows the [consolidated review](consolidated_review_report.md).
**Status** Resolved in the design. All four findings have draft edits.
Implementation and integrated verification remain pending.

## Prioritized Findings & AI Suggestions

### 1 · Prevent accidental inheritance of unregistered facets [Design critic and inventive catalyst] — Blocker

**Affected scope** [Registration and facets](plan.md#registration-and-facets).

**Discrepancy and rationale.** A query for a facet registered only on B
can select B's overload by pointer conversion. The field factory then builds
descriptors whose callbacks expect a B address. A runtime setter given the
complete C address can corrupt a different member. Matcher lookup can also
pick B's matcher. With two base registrations the call can be ambiguous.

**PROPOSE FIX — applied.** Derived declarations now specify exact-object
fallbacks for both field and matcher lookup. Missing facets yield an empty
list and a miss. Explicit registrations retain precedence. The
[implementation plan](plan.md#detailed-implementation-plan) covers
both a secondary-only facet and a facet shared by two bases.

**Evidence.** A Clang 21 probe using the [existing registration macros](../../../zf/src/ZfStruct.hh#L4151)
confirmed both missing-facet cases and precedence for Core, an explicit
render and a custom pair. The [runtime matcher](../../../zf/src/ZfStruct.hh#L4352)
returned a miss for `bar` on the secondary-only facet. This tests overload
selection. The adapted runtime write still requires the implementation.

### 2 · Specify how a base qualifies [Architecture and design reviewers] — Major

**Affected scope** [Compile-time requirements](plan.md#compile-time-requirements).

**Discrepancy and rationale.** Invalid declarations must fail even when the
application never instantiates an accessor. A per-field check cannot decide
whether an empty list belongs to a Zf declaration.

**PROPOSE FIX — applied.** Require a public unambiguous base conversion and
an exact Core matcher declaration while forming the list. Use a deleted
overload local to the registration check so an inherited matcher cannot
satisfy it. This relies on C++ overload resolution and adds no per-object
registration, per-field eligibility scan, hierarchy walk or runtime check.

**Evidence.** A Clang 21 scratch probe accepted ordinary, namespaced and
empty Zf registrations. The constraint failed for unrelated, private and
ambiguous bases, an unknown type, a type with only inherited reflection
and a plain Zu declaration with or without a Zf ancestor. Ordinary inherited
lookup outside the check still worked. Testing the full macro remains open.
GCC 15 could not parse the
unchanged staged header alone, reporting errors in
[ZuVArray.hh](../../../zu/src/ZuVArray.hh#L314) and
[ZfStruct.hh](../../../zf/src/ZfStruct.hh#L2932). GCC verification remains open.

### 3 · Define compatibility and cost [Comprehension, structure and style reviewers] — Major

**Affected scope** [Non-Goals](plan.md#non-goals),
[Declaration and field order](plan.md#declaration-and-field-order),
and [Cost and verification boundaries](plan.md#cost-and-verification-boundaries).

**Discrepancy and rationale.** The reviewed version promised unchanged
lookup while changing ordinary macro expansion. It left compile cost
workloads and acceptance criteria unspecified.

**PROPOSE FIX — revised in the draft.** The author requires a
[breaking migration](plan.md#breaking-change-and-dependent-migration).
Update all callers of private generated names and removed render macros.
Verify field identity, qualified lookup, active indices and wire order.
The direct active-ID lookup now returns `ZuUnsigned<I>`. Migrate any
consumers that rely on the previous wrapper type. Backwards compatibility
is outside the contract.

**Verification.** The [revised milestones](plan.md#verification-milestones)
require traces for the changed paths and paired timings for ordinary and
derived consumers. Investigate repeatable regressions. The earlier 5% cutoff
was a suggestion and has not been adopted. Integrated verification is pending.

### 4 · Record the trade-offs [Design and structural reviewers] — Major for completion

**Affected scope** After [Technical Plan](plan.md#technical-plan).

**Discrepancy and rationale.** The planned alternatives section is absent.
The design should explain the pointer adjustment, lookup scope and cost of
duplicate detection so later maintainers can evaluate the choices.

**PROPOSE FIX — applied.** The
[alternatives section](plan.md#alternatives-considered) covers
raw concatenation, local-only lookup, first-match resolution, eager
name-table construction and recursive mapping and selection. The
measurements below support the duplicate-detection comparison.

## Supporting evidence for findings 3 and 4

Clang 21 syntax-only comparison, three runs per cell. Each cell gives median
user CPU seconds and median peak resident memory in KiB.

| Field layout | Concatenation only | Direct ID bases | Existing uniqueness table |
| --- | ---: | ---: | ---: |
| 2 × 8 | 2.24 / 332852 | 2.22 / 333112 | 2.23 / 333220 |
| 2 × 64 | 2.35 / 423816 | 2.30 / 426808 | 2.35 / 426884 |
| 4 × 64 | 2.57 / 465968 | 2.55 / 471788 | 2.60 / 472524 |

Use ordinary ZfStruct declarations for A through D as needed, with distinct
Int32 IDs a0, a1, …, b0, b1, … and so on. Concatenate the Core lists.
For the direct-base case, apply a helper inheriting the ID pack and access
its nested list alias to force completion. For the table case, assert
`ZuFieldNames<ZuFieldIDs<Combined>>::unique`. Run the three variants in
rotating order with the following command, changing the source each time.

```sh
/usr/bin/time -f '%U %M' clang++ -std=gnu++23 -Ibuild/clang-debug/include \
  -Ibuild/clang-debug/include/zof -w -fsyntax-only -ferror-limit=1 probe.cc
```

For negative controls, reuse a0 in B, once as a member and once as a skipped
ID. Both direct-base cases must fail. Repeating a0 in A alone must fail at
ordinary field declaration. These probes omit field adaptation and public
lookup. Some runs overlapped other compiler work. The timings do not
establish a speed advantage. The proposed 5% trigger is a review suggestion,
not an existing repository requirement.
