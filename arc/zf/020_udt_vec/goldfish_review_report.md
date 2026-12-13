# Goldfish Annotated Review Report

**Target** [`arc/zf/020_udt_vec/plan.md`, lines 680–1086](plan.md#detailed-implementation)

Status: resolved

All 16 findings are closed. Thirteen led to plan changes. Items 4, 9
and 10 leave delimiter compatibility to the application. No findings
remain contested, escalated or open. The [original review](implementation_readiness_report.md)
records the initial priorities. The locations below refer to the
finalized plan.

## Findings and decisions

### 1. Bare runtime headers · Blocker

**Reviewer IDs** `implementation-readiness-1-1`

**Affected scope** [Lines 808–841](plan.md#3-establish-tuple-lifetime-rules-before-adding-child-owners) · Step 3

**Discrepancy** A copy of a runtime header has no trailing payload.

**Rationale** The destructor would finalize fields beyond the copy. Assignment can also redirect release to another schema.

**Applied by author instruction.** Delete both constructors and both
assignment operators for copying and moving `ZfAnyTuple`. The
[typed tuple tests](../../../zf/test/ZfTupleTest.cc#L60-L76) still require
value semantics. Each typed constructor builds its own schema header.
Only `Values` participates in the copy or move. The plan requires negative
compile-time checks for the header and positive tests for typed values,
including destruction of moved-from objects.

### 2. Const indexed backing · Blocker

**Reviewer IDs** `codebase-details-1-1`

**Affected scope** [Step 1](plan.md#1-support-mutable-vector-getters-and-indexed-growth) and [step 5](plan.md#5-deliver-udtvec-across-native-typed-and-runtime-fields)

**Discrepancy** The indexed view cannot bind const backing as written.

**Rationale** The [indexed constructor](../../../zu/src/ZuVArray.hh#L116-L120) initializes a mutable pointer from the address of a const array.

**Applied by author instruction.** Define the private alias
`using Ptr = ZuIf<Mutable, void *, const void *>;` and declare
`Ptr m_ptr = nullptr;`. Both getter-only constructors retain const
backing for read-only views. Mutable views retain their setter path.
Step 1 tests an indexed view copied from const storage. Step 5 checks
element addresses through const native, typed and runtime rows.

### 3. Shared library exports · Blocker

**Reviewer IDs** `codebase-details-1-2`

**Affected scope** [Lines 865–901](plan.md#4-round-trip-complete-records-with-the-selected-format) · Step 4

**Discrepancy** The new out-of-line scanner has no specified export.

**Rationale** [Hidden visibility](../../../cmake/ZTargets.cmake#L41) prevents consumer executables from resolving undecorated definitions.

**Applied by author instruction.** Declare `struct ZfAPI ZfAnySchema`
and keep the member declarations undecorated. Use `ZfExtern` for
exported standalone functions, as in the [scanner declarations](../../../zf/src/ZfStruct.hh#L642-L646).
Step 4 requires a separately linked consumer to exercise the public API.

**Printer feasibility check.** A temporary Linux Clang debug build moved
the current schema printing loop to a shared library with a
`void print(ZuVStream &, const void *, const ZtVFmt &) const` overload.
A header template adapted other output streams. The library exported
the overload and the consumer imported it. All six subtests from
[ZfTupleTest](../../../zf/test/ZfTupleTest.cc) passed, including an added
comparison of direct `ZuVStream` and adapted `ZtString` output.
The experiment used existing formatting and did not implement `scan()`.
The plan leaves the printer placement unchanged.

### 4. Delimiter choice · Closed by author

**Reviewer IDs** `codebase-details-1-3`

**Affected scope** [Lines 850–955](plan.md#4-round-trip-complete-records-with-the-selected-format) · Step 4

**Discrepancy** Existing scalar formatting can break same-format record scanning.

**Rationale** [Grouped integers](../../../zt/test/ZtFmtTest.cc#L82-L87) contain field commas. A flags value can contain the vector delimiter.

**Applied by author instruction.** `KeyDelim()` and `keyDelim` separate
a key from its value. `KVDelim()` and `kvDelim` separate pairs. Leaving
the latter at `","` with `Comma<>` is an application error. The scanner
uses the configured tokens without diagnosing the choice. A semicolon
between pairs lets the existing field reader receive the complete grouped
value. This change leaves scalar conversion behavior intact.

**Closed as an application concern.** The same rule applies to
`flagsDelim` and `vecDelim` inside a flags vector. No conflict check or
disambiguation is required. Step 4 tests two masks using distinct
separators. This finding does not block implementation.

### 5. Header assignment and typed moves · Major

**Reviewer IDs** `codebase-details-1-4`

**Affected scope** [Lines 808–841](plan.md#3-establish-tuple-lifetime-rules-before-adding-child-owners) · Step 3

**Discrepancy** A copied runtime header would acquire an invalid cleanup obligation.

**Rationale** The [payload address](../../../zf/src/ZfTuple.hh#L225-L230) depends on the header address.

**Applied with item 1.** Deleted base assignments prevent assignment
through a header reference. Runtime tuples still use
[`ZfAnyTuple::assign()`](../../../zf/src/ZfTuple.cc#L203-L215) to copy
fields without replacing the destination schema.

### 6. Runtime metadata identity · Major

**Reviewer IDs** `implementation-readiness-1-5`, `codebase-details-1-5`

**Affected scope** [Lines 767–792](plan.md#2-separate-registration-from-type-creation) · [Step 5, lines 994–1030](plan.md#5-deliver-udtvec-across-native-typed-and-runtime-fields)

**Discrepancy** The builder needs a rule for native UDT metadata supplied to a runtime field.

**Rationale** A [native descriptor](../../../zf/src/ZfStruct.hh#L2469-L2481) lacks the child schema required for runtime layout.

**Applied by author instruction.** Reuse the
[scalar check](../../../zf/src/ZfTuple.cc#L60-L65) in both builder entry
points for `UDT` and `UDTVec`. A missing descriptor triggers `ZmAssert_`.
A non-null native descriptor returns `nullptr` before any downcast or
builder mutation. Test each outcome separately.

### 7. Omitted scalar child fields · Major

**Reviewer IDs** `implementation-readiness-1-2`, `codebase-details-1-6`

**Affected scope** [Lines 898–952](plan.md#4-round-trip-complete-records-with-the-selected-format) · Step 4

**Discrepancy** Nested omitted fields have conflicting outcomes.

**Rationale** [Whole-child assignment](../../../zf/src/ZfTuple.cc#L203-L215) resets omitted siblings if scratch starts at defaults.

**Applied by author instruction.** Scan the matched scalar UDT body
directly into the existing writable child. Use `const_cast<void *>` on
the reflected getter result only when it points to the actual instance.
This preserves omitted fields without allocating or copying a child or
calling the parent's setter. The [reflection guide](../../../zf/README.md#zfstruct-describe-the-object-first)
documents both getter exceptions. By-value UDT getters and read-only
fields cannot supply mutation targets. Item 11 covers mutable vectors.

### 8. Application runtime formats · Major

**Reviewer IDs** `implementation-readiness-1-3`

**Affected scope** [Lines 850–930](plan.md#4-round-trip-complete-records-with-the-selected-format) · Step 4

**Discrepancy** An application-defined runtime format has no projection rule.

**Rationale** The [generic constructor](../../../zt/src/ZtFmt.hh#L105-L113) calls static accessors on any input type.

**Applied.** Keep `const ZtVFmt &` at the schema boundary. Constrain the
compile-time constructor to formats with static accessors. An application
runtime object can supply `operator ZtVFmt() const`. Check nested printing
and scanning with two instances of the same type using different tokens.

### 9. Delimiters inside unquoted values · Major

**Reviewer IDs** `implementation-readiness-1-4`

**Affected scope** [Lines 883–961](plan.md#4-round-trip-complete-records-with-the-selected-format) · Step 4

**Discrepancy** No rule resolves collisions among configurable tokens and unquoted scalar output.

**Rationale** The [vector element reader](../../../zf/src/ZfStruct.hh#L1193-L1222) stops at the first delimiter and cannot infer its intended role.

**Closed with item 4.** The application selects compatible separators
for unquoted values.

### 10. Formatter configuration · Closed by author

**Reviewer ID** `codebase-details-1-7`

**Affected scope** [Step 4](plan.md#4-round-trip-complete-records-with-the-selected-format)

**Closed without a plan change.** The application selects usable tokens.
The proposed checks and rejection tests for empty, identical or overlapping
formatter tokens are out of scope. The existing tests for incomplete
input, mismatched closing tokens and excessive nesting remain in place.

### 11. Vector scan call boundary · Major

**Reviewer IDs** `implementation-readiness-1-6`

**Affected scope** [Step 1](plan.md#1-support-mutable-vector-getters-and-indexed-growth), [step 4](plan.md#4-round-trip-complete-records-with-the-selected-format) and [step 5](plan.md#5-deliver-udtvec-across-native-typed-and-runtime-fields)

**Discrepancy** The vector callback lacks a signature and invocation contract.

**Rationale** The [scalar callback](../../../zf/src/ZfStruct.hh#L589-L601) cannot pass a vector to the destination.

**Resolved through mutable vector getters.** The
[indexed write rules](plan.md#mutable-vector-getters) cover assignment,
append and growth across a gap. Mutable scans update supplied indices.
Scanning `[1,2]` into `[2,3,4]` produces `[1,2,4]`. Empty input `[]`
preserves the entire vector. A whole-field setter still replaces it.

Reuse the [scalar scanner](plan.md#scanning-into-owned-values) with a
synchronous indexed setter adapter. Scan schema-backed elements directly
in their stored children. Validate scopes before writes and test that a
mismatched close leaves the destination intact. This supersedes the
proposal for a separate vector scan callback.

### 12. Scope of edits · Major

**Reviewer IDs** `codebase-details-1-8`

**Affected scope** [Lines 682–692](plan.md#detailed-implementation) · Implementation preamble and file bullets

**Discrepancy** The file operations lack explicit action labels.

**Rationale** All existing edit targets are named, but the index uses a local link and the action is implied.

**Applied.** The implementation preamble labels the files to modify,
gives the phase index's repository path and distinguishes reference
links and build checks from edit targets.

### 13. Eligibility for schema fallback · Major

**Reviewer IDs** `style-1-1`

**Affected scope** [Step 4](plan.md#4-round-trip-complete-records-with-the-selected-format) and [step 5](plan.md#5-deliver-udtvec-across-native-typed-and-runtime-fields)

**Discrepancy** “Uses struct printing” and “real scan support” leave out the writable-field requirement.

**Rationale** The [native fallback](../../../zf/src/ZfStruct.hh#L2440-L2446) can be a non-null no-op.

**Applied.** Bind a schema fallback only with an active writable field.
Test a printable read-only child without a native scanner using both
`[]` and `[{}]`. The latter also detects accidental allocation on append.

### 14. Stable parent storage · Nit

**Reviewer IDs** `style-1-2`

**Affected scope** [Step 5](plan.md#5-deliver-udtvec-across-native-typed-and-runtime-fields)

**Discrepancy** The phrase “addresses across growth” leaves the stable storage unspecified.

**Rationale** A vector replacement can invalidate element addresses.

**Applied.** Check the parent field's offset and in-place address across
growth. Reacquire the view after replacement and refresh borrowed
element addresses after growth.

### 15. Archive link · Nit

**Reviewer IDs** `style-1-3`

**Affected scope** [Step 6](plan.md#6-publish-the-contracts-and-verify-dependents)

**Discrepancy** The phase index already links the plan.

**Rationale** The [index](index.md) links both the plan and its six steps.

**Applied.** The publication task records verification outcomes,
failures and untested optional dependents in the existing index.

### 16. Memcheck acceptance · Nit

**Reviewer IDs** `style-1-4`

**Affected scope** [Lines 1072–1084](plan.md#6-publish-the-contracts-and-verify-dependents) · Step 6

**Discrepancy** “No new leaks” has no recorded comparison baseline.

**Rationale** A post-change run alone cannot establish when a leak first appeared.

**Applied.** The three focused Zf executables must report zero unexpected
Memcheck errors, including invalid accesses and definitely or indirectly
lost blocks. Separate expected aborts from memory errors.
