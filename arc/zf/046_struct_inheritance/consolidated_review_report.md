# ZfDerive design review

This report covers the earlier 235-line draft. The
[approved plan](plan.md) incorporates the [resolutions](goldfish_review_report.md).
Section links below point to the current plan.

The reviewed draft handles the
second base for Core, but a different facet can still select the original
base accessor. The separate public header and CMake registration fit the
[existing library rule](../../../cmake/ZTargets.cmake#L112).

## 1 · Blocker — Prevent accidental inheritance of unregistered facets

[Registration and facets](plan.md#registration-and-facets) says
base-specific facets remain on their bases. Overload resolution violates
that promise. Give only B an additional facet OnlyB. Register C, derived
from A and B, for Core. A query for C and OnlyB selects B's overload by
pointer conversion. The [field factory](../../../zf/src/ZfStruct.hh#L4321)
then builds descriptors whose callbacks expect a B address. A runtime
setter given the complete C address can corrupt a different member.
[Matcher lookup](../../../zf/src/ZfStruct.hh#L4352) can also pick B's
matcher. With two base registrations the call can be ambiguous.

I reproduced the selection with Clang 21 using existing ZfStruct declarations
as a stand-in for the proposed registration tail. I verified the field owner
at compile time and did not execute a misdirected write. The following is
a diagnostic fixture, independent of the proposed macro.

```cpp
#include <zof/ZfStruct.hh>
ZuStructFacet(OnlyB);
struct A { int foo; };
struct B { int bar; };
struct C : A, B { int bah; };
ZfStruct(, A, (foo,, Int32));
ZfStruct(, (B, OnlyB), (bar,, Int32));
ZfStruct(, C, (bah,, Int32));
static_assert(ZuIsSame<ZuType<0, ZuFields<C, ZuFacet::OnlyB>>::O, B>{});
```

Run with `clang++ -std=gnu++23 -Ibuild/clang-debug/include -Ibuild/clang-debug/include/zof -fsyntax-only probe.cc` after staging the headers.
A second probe declared fallback function templates taking C* and an
arbitrary facet pointer for ZuFields_ and ZfFieldMatcher_, returning
ZuTypeList<> and ZuFalse respectively. Clang selected those for OnlyB and
kept the explicit Core overloads. Limit this change to ZfDerive declarations.
Test a shared base facet, a secondary-only facet, a custom registration and
an explicit derived render. Check both matcher results and writes through
the derived render. Only the selected member should change.

## 2 · Major — Specify how a base qualifies

[Declaration and field order](plan.md#declaration-and-field-order)
checks registration and pointer conversion. A [ZuStruct](../../../zu/src/ZuStruct.hh#L446)
also registers and supports Adapt, but lacks the [Zf wrappers](../../../zf/src/ZfStruct.hh#L4126).
State the required field capabilities and where unsupported fields fail.
Cover an unknown base, a plain ZuStruct with fields, an empty ZfStruct and
an intermediate type that inherits registration without declaring its own.
Avoid a redundant scan if the mapping operation already requires the capability.

## 3 · Major — Define compatibility and cost

[Non-Goals](plan.md#non-goals) promises unchanged lookup while
[Lookup by field ID](plan.md#lookup-by-field-id) changes ordinary
macro expansion. Specify which source spellings, exact field types and
existing overload results must remain stable. Describe the roles of Core,
facets, active fields and matchers before the diagram.

[Cost and verification boundaries](plan.md#cost-and-verification-boundaries)
needs reproducible workloads and a decision rule. In the earlier Clang 21
probe, two equal-sized ZfStruct lists were concatenated. The baseline used
that list directly. The variant expanded ZuFieldIDs into direct bases and
accessed the helper's nested list alias. With three syntax-only runs per
case, median user CPU seconds were 2.72 versus 2.70 for 16 fields and
2.82 versus 2.92 for 128. Active and skipped duplicates both failed.
These short runs omit adaptation and named lookup. They cannot establish
production build cost. An attempted 256-field case failed during ordinary
macro expansion with 128 fields per declaration. Use more, smaller bases
to test wider combined lists and measure inheritance depth separately.

## 4 · Major for completion — Record the trade-offs

The [Technical Plan](plan.md#technical-plan) precedes the planned
alternatives section. Explain why raw concatenation loses pointer adjustment,
why a separate inherited lookup API would break uniform spelling, and why
the author excludes expensive eager validation. Compare the direct-base
check with existing ZuFieldNames if claiming a compile-time advantage.
This is pending drafting work.

For the eligibility tests in item 2, evaluate the existing ZuStructured
owner and Core matcher declaration before introducing any new marker.
Check the case where the matcher itself is inherited from an ancestor.

## Review coverage and traceability

Seven independent reviewers completed stages 5–8 against the 235-line
draft. Implementation readiness was excluded because there is no detailed
implementation section. The draft was left unchanged.

| Report | Findings mapped to items above |
| --- | --- |
| [Initial architecture](zoom_out_report.md) | I1 → 1, Z1 → 2, Z2 → 4 |
| [Comprehension](comprehension_report.md) | In report order, 3, 2, 3 |
| [Critique](critic_report.md) | D1 → 1, D2 → 2, D3 and S1 → 4, S2 → 1 and 3, T1–T3 → 3 |
| [Final architecture](intermediate_zoom_out_report.md) | F1 → 1, F2 → 2, F3 → 3 and 4, F4 → 3 |
