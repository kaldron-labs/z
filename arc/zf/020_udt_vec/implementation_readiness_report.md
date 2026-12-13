# Implementation readiness review for UDT vectors

**Review complete.** The [resolution report](goldfish_review_report.md)
records the decisions on all 16 findings. The original observations
below predate the decision to [scan mutable vectors in place](plan.md#scanning-into-owned-values).
The [final plan](plan.md) governs implementation.

Stage 9, round 1, covers [Detailed Implementation](plan.md#detailed-implementation),
lines 573–855 before the delimiter revision. Earlier sections supply
context for decisions referenced by the six steps. This review does not
evaluate the feature specification independently.

| Reviewer | Standard | Status |
| --- | --- | --- |
| implementation-readiness | EGM implementation readiness | Completed |
| codebase-details | EGM implementation readiness | Completed |
| style | EGM style persona | Completed |

All three reviewers read the plan in separate fresh contexts and consulted
the 38 linked workspace files. The 18 observations below are grouped by
issue. Each ID records the reviewer, round and observation number. Where
severities differ, the group shows the higher severity and explains why.
The findings below retain their original line numbers.

## Blockers resolved in the plan

### Prevent standalone copies of the runtime header

[Step 3, lines 671–691](plan.md#3-establish-tuple-lifetime-rules-before-adding-child-owners)
· implementation-readiness-1-1 (blocker) · codebase-details-1-4 (major)

[`ZfAnyTuple`](../../../zf/src/ZfTuple.hh#L39-L44) contains a schema pointer.
The [runtime payload](../../../zf/src/ZfTuple.hh#L225-L230) follows the
header in the same allocation. With the proposed unconditional destructor,
`auto copy = *runtimeTuple` would copy the pointer alone and then finalize
fields beyond the copy. Header assignment could also change which schema
releases a block. This blocks the lifetime step even before vectors exist.

Specify who may construct, copy and assign the bare header. Require
compile-time rejection of public header copies and assignment. Retain the
[typed tuple tests](../../../zf/test/ZfTupleTest.cc#L60-L76) for copy and
move construction and assignment, including destruction of moved-from values.

### Make the indexed getter accept const storage

[Step 1, lines 598–615](plan.md#1-support-mutable-vector-getters-and-indexed-growth)
and [step 5, lines 779–787](plan.md#5-deliver-udtvec-across-native-typed-and-runtime-fields)
· codebase-details-1-1

Constraining the setter constructor leaves the separate
[indexed constructor](../../../zu/src/ZuVArray.hh#L116-L120) unchanged.
It stores `&array` in [`void *`](../../../zu/src/ZuVArray.hh#L217), which
cannot accept the const pointer produced when borrowing
[tuple storage](../../../zf/src/ZfTuple.hh#L53-L60). The
[mapped example](../../../zfb/interop/zfbiobench.cc#L109-L117) casts away
const before calling it.

Specify how the getter-only path stores a const backing pointer. Construct
the indexed view directly over a const array in step 1. Check element
addresses from const native and tuple rows in step 5.

### Export the out-of-line scan entry points

[Step 4, lines 708–717 and 731–734](plan.md#4-round-trip-complete-records-with-the-selected-format)
· codebase-details-1-2

[`ZfAnySchema`](../../../zf/src/ZfStruct.hh#L3652-L3669) currently has no
export annotation. [The build](../../../cmake/ZTargets.cmake#L41) hides
symbols by default on Linux. Moving the public scan implementation to
`ZfStruct.cc` without exporting it would leave consumers unable to link.

Export the entire struct as [`struct ZfAPI ZfAnySchema`](../../../zf/src/ZfLib.hh).
Use [`ZfExtern`](../../../zf/src/ZfStruct.hh#L642-L646) for standalone
functions that public templates call across the shared library boundary.
Require a separate executable such as `ZfStructTest` to link and call both
the public API and the template paths against the shared library.

## Application responsibility for delimiter choices

[Step 4, lines 700–729 and 741–762](plan.md#4-round-trip-complete-records-with-the-selected-format)
· codebase-details-1-3 and implementation-readiness-1-4 · closed

The [grouping test](../../../zt/test/ZtFmtTest.cc#L82-L87) prints
`1,234,567`. Splitting `{id:1,234,567}` at the first field comma passes only
`1` to the integer reader. The [printer](../../../zf/src/ZfStruct.hh#L914-L918)
applies `fmt.scalar` and the [reader](../../../zf/src/ZfStruct.hh#L1182-L1190)
does not. A second collision arises when the proposed vector separator
`|` also separates [flags](../../../zt/src/ZtFmt.hh#L93-L101).
The [element reader](../../../zf/src/ZfStruct.hh#L1193-L1222) splits
`[Read|Admin| Write]` at both bars. These cases can change values or
element counts even when printing and scanning use the same format.

The [format contract](plan.md#formatting-and-scope-matching) assigns
these choices to the application. No additional validation is required.

The author also closed codebase-details-1-7 on formatter configuration.
The application chooses usable tokens. Step 4 retains its checks for
malformed input, including a truncated multibyte closing token.

## Major findings

| ID and scope | Decision needed and verification |
| --- | --- |
| implementation-readiness-1-5 and codebase-details-1-5 · [steps 2](plan.md#2-separate-registration-from-type-creation) and [5](plan.md#5-deliver-udtvec-across-native-typed-and-runtime-fields), lines 637–645, 784–807 | **Distinguish native and runtime descriptors.** A [native descriptor](../../../zf/src/ZfStruct.hh#L2469-L2481) can be non-null and lack a child schema. The [existing scalar path](../../../zf/src/ZfTuple.cc#L55-L65) checks printer identity before downcasting. Specify the check and failure result for both builder entry points. Pass native metadata to a runtime vector field and verify rejection before insertion, separately from null metadata and foreign child values. |
| implementation-readiness-1-2 and codebase-details-1-6 · [step 4](plan.md#4-round-trip-complete-records-with-the-selected-format), lines 721–758 | **Decide how partial scalar children update.** Scanning into a fresh child and invoking the [setter](../../../zf/src/ZfTuple.hh#L66-L73) copies [every field](../../../zf/src/ZfTuple.cc#L203-L215). This resets omitted siblings. If omissions must survive at every level, initialize scratch from the current child. Test `{child:{a:7}}` and `{child:{}}` against a populated sibling and hidden field. Keep vector replacement separate. |
| implementation-readiness-1-3 · [step 4](plan.md#4-round-trip-complete-records-with-the-selected-format), lines 700–715, 741–743 | **Specify the runtime format interface.** The [format selection section](plan.md#select-a-format-for-each-call) allows an application's own runtime object. The [converting constructor](../../../zt/src/ZtFmt.hh#L105-L113) calls static accessors. Define whether the caller must supply or convert to `ZtVFmt`, or how instance members are read. Test the documented application-defined form with nested overrides. |
| implementation-readiness-1-6 · [steps 4](plan.md#4-round-trip-complete-records-with-the-selected-format) and [5](plan.md#5-deliver-udtvec-across-native-typed-and-runtime-fields), lines 708–715, 735–740, 770–780 | **Define the vector scan callback.** The [scalar signature](../../../zf/src/ZfStruct.hh#L589-L601) takes a scalar setter and no descriptor. Specify the vector function-pointer type, how it receives the setter and child metadata, and who discards scratch on a scope mismatch while keeping the public conversion API void. Test a standalone mismatched close after one valid element and require zero setter calls. |
| style-1-1 · [steps 4](plan.md#4-round-trip-complete-records-with-the-selected-format) and [5](plan.md#5-deliver-udtvec-across-native-typed-and-runtime-fields), lines 731–734, 775–778 | **Calibrate scanner eligibility.** Repeat the [writable-field condition](plan.md#scanning-into-owned-values) where the plan says “uses struct printing” and “real scan support.” A printable child can expose only read-only fields and a [non-null no-op scanner](../../../zf/src/ZfStruct.hh#L2440-L2446). Test that scanning `[]` in this case preserves the destination. |
| codebase-details-1-8 · [implementation preamble](plan.md#detailed-implementation), lines 575–581, 598–832 | **Make the edit list explicit.** The preamble already rules out creation and deletion. For the EGM file-boundary check, label each edit target `Modify` once using repository-relative paths, including `arc/zf/020_udt_vec/index.md`. Separate these paths from examples, build inputs and dependents checked only by compilation. |

## Minor edits

* **style-1-2 · [Step 5, lines 802–806](plan.md#5-deliver-udtvec-across-native-typed-and-runtime-fields).**
  Name the parent field's offset and in-place address as stable across vector
  growth. Reacquire views after replacement.
* **style-1-3 · [Step 6, lines 830–832](plan.md#6-publish-the-contracts-and-verify-dependents).**
  Drop the instruction to add the existing [plan link](index.md). Keep the
  instruction to record verification outcomes.
* **style-1-4 · [Step 6, lines 844–851](plan.md#6-publish-the-contracts-and-verify-dependents).**
  State the comparison baseline for “no new leaks” or require zero unexpected
  Memcheck errors in the three focused executables. Identify expected aborts
  separately.

## Verification

`scripts/zverify arc/zf/020_udt_vec/plan.md` passed all seven document
checks. Findings come from source and plan inspection. The proposed
implementation was neither built nor run. The focused tests, dependent
builds and Memcheck runs remain implementation work.
