# 046 · Struct inheritance and facet composition

The [plan](plan.md) was approved for implementation on 2026-12-23.
It covers the [single and multiple inheritance examples](goal.md),
field order, derived access,
[shared type selection](plan.md#shared-type-selection),
[descriptor construction](plan.md#construct-descriptors-from-the-active-field-pack),
[compile-time cost checks](plan.md#cost-and-verification-boundaries)
and [four implementation milestones](plan.md#detailed-implementation-plan).

The [facet composition API](plan.md#compose-a-facet-with-zfstructrenderwith)
replaces both FIX render macros. The [migration](plan.md#breaking-change-and-dependent-migration)
is intentionally breaking and applies to all dependents.

The [independent review](consolidated_review_report.md) identified a missing
facet fallback. The [revised design](plan.md#registration-and-facets)
specifies an empty list and matcher miss for unregistered derived facets.

- [Initial architecture review](zoom_out_report.md)
- [Comprehension review](comprehension_report.md)
- [Feature critique](critic_report.md)
- [Final architecture check](intermediate_zoom_out_report.md)
- [Resolutions for the four findings](goldfish_review_report.md)

## Implementation

The baseline is `4f26faf08`. [ZuType](../../../zu/src/ZuTL.hh) selects
directly from the pack. [ZfDerive](../../../zf/src/ZfDerive.hh) adapts
each base's full Core list in order, including skipped metadata. It checks
for an exact Core registration using the deleted matcher overload and a
`decltype` detector. This follows the [repository constraint rules](../../../docs/cpp.md#static-polymorphism-and-constraints)
in place of the plan's `requires` expression. Repeated bases fail even
when both field lists are empty.

[ZfStruct](../../../zf/src/ZfStruct.hh) separates declaration spelling from
checked lookup, shares duplicate ID checks between both composition paths
and expands active fields directly into runtime descriptors. The adapter
stores no pointers or offsets. Runtime access converts through each listed
base before invoking its accessor. The descriptor factory retains its
singleton storage and empty-list branch.

[MessageFields](../../../zfix/src/ZfixFields.hh) and `ZfStructRenderWith`
replace 50 complete and 17 selected FIX registrations across the
[22 files in the inventory](plan.md#3-migrate-fix-and-all-other-dependents).
Nine new matcher definitions have direct runtime checks. The parameterized
report filter and SBE composites retain their projections. A tracked-source
search also covered packaging, generator templates and optional targets.
The remaining field-code templates implement field types. No consumer
requires the old index wrapper.

## Verification

Linux x86-64, Clang 21.1.8, GNU C++23 Debug, existing Ninja tree
`build/mq-provider`. The original consumer selection had no unit suites.
The verification run added the requested suite selectors and enabled
`pkt_xdp` for the FIX benchmark, retaining the compiler and build flags.

- `ZuTLTest` passed 11 checks. The singleton control compiled. Empty and
  out-of-range selections failed. The 128-position test showed no recursive
  selection in the compiler trace.
- `ZfStructTest`, `ZfSkipTest` and `ZfCBORTest` passed 284 checks, including
  a second-base write, JSON round trip, qualified lookup, facet isolation,
  skipped metadata and custom descriptors. Memcheck reported zero errors
  for each program.
- All 25 isolated controls compiled. Their invalid counterparts failed at
  the intended operation. These covered ten base-list or registration
  errors, six collisions involving local or inherited fields, five invalid
  supplied lists or selection collisions and four invalid named requests.
- The multiple inheritance and facet examples in the [Zf guide](../../../zf/README.md#inheriting-reflected-fields)
  compiled together. The current CMake graph has no `ZfixFrameFuzz` target.
  Its source compiled to an object with the FIX test flags.
- The incremental production build and the FIX example, benchmark and
  interoperability targets linked. A second Ninja dry run had no work.
  Fresh `zprotoc` output uses public registrations. The proto2 consumer
  now queries generated defaults through qualified `ZfField` calls.
- A temporary SDK install and the staged include tree each matched the
  checkout's three public headers byte for byte. A consumer including only
  `<zof/ZfDerive.hh>` compiled, linked and ran against each tree separately.
  It checked the second-base ordinal and changed only that base's member.
- `git diff --check` passed. Scoped `scripts/zverify --json --change HEAD`
  runs found no errors or findings on changed C++ lines. Existing findings
  in unchanged code include member order in `ZfTuple.hh` and alignment in
  `ZiIOBuf.hh`. CMake staging was checked through the install.
- Memcheck also reported zero errors for `ZfTupleTest` and `ZfVectorTest`.
  The original component and suite selectors were restored after testing.

CTest ran each suite through zprove. All nine passed, including the TCP
and TLS transports, FIXP, the native FIX processes and Protobuf generation.

| Suite | Programs | Checks |
| --- | ---: | ---: |
| `zu-unit` | 42 | 966 |
| `zf-unit` | 15 | 442 |
| `zfix-unit` | 84 | 479 |
| `ztc-unit` | 9 | 52 |
| `zfb-unit` | 5 | 53 |
| `zdb-unit` | 5 | 126 |
| `zpb-unit` | 4 | 65 |
| `zpb-itest` | 3 | 6 |
| `zfix-itest` | 16 | 279 |
| Total | 183 | 2468 |

## Compile cost

On Linux x86-64, Clang 21.1.8 used the mq-provider Debug consumer flags
(GNU C++23, x86-64, 10,000,000 constexpr steps) and `-fsyntax-only`.
The baseline used headers from `4f26faf08c`. Each cell reports median
compiler user seconds / peak RSS in KiB, measured with wait4 after a warm-up
and five paired trials alternating variant order. Each workload ran serially
on a pinned logical CPU. Three independent workloads ran concurrently on
CPUs 0, 1 and 2 alongside build work. CPU times vary with host load.
Compare variants within a row.

Each translation unit declares distinct Int32 members `field0` through
`fieldN-1` in order. Declaration stops there. Lookup adds a `ZfField`
alias and asserts `ZfFieldIndex` for every ID. Factory instead returns
`ZfVFields<Sample>()` from a function. For ordinary 128 only, both fixtures
define `ZuPP_Eval(...)` as `ZuPP_Eval128(ZuPP_Eval128(__VA_ARGS__))`
after including ZfStruct.hh. The default expansion ran out at field123
on the baseline. Production expansion limits are unchanged.

| Ordinary fields | Workload | Baseline | Current |
| ---: | --- | ---: | ---: |
| 16 | decl | 3.020 / 334964 | 3.564 / 335804 |
| 16 | lookup | 3.689 / 337324 | 4.056 / 337220 |
| 16 | factory | 4.134 / 340776 | 4.126 / 340716 |
| 32 | decl | 2.473 / 353412 | 2.449 / 354084 |
| 32 | lookup | 2.739 / 362204 | 2.494 / 357172 |
| 32 | factory | 2.852 / 367524 | 2.610 / 363668 |
| 64 | decl | 4.376 / 403104 | 4.320 / 403812 |
| 64 | lookup | 5.230 / 447740 | 4.467 / 411676 |
| 64 | factory | 4.857 / 454732 | 4.582 / 423784 |
| 128 | decl | 5.097 / 607540 | 5.069 / 608616 |
| 128 | lookup | 9.319 / 882488 | 5.339 / 630408 |
| 128 | factory | 7.173 / 879844 | 5.791 / 649276 |

The derived probes include ZfDerive.hh and concatenate reflected bases
without local fields. Deep uses one ordinary level and seven derived
levels with two fields introduced at each level. The table variant replaces
direct ID bases with a static assertion on `ZuFieldNames<IDs>::unique`.
The unchecked measurement replaces the uniqueness alias with its input.
All three variants perform identical adaptation.

| Layout | Workload | Direct ID bases | Table | Unchecked |
| --- | --- | ---: | ---: | ---: |
| 2x8 | decl | 4.041 / 336860 | 3.882 / 336928 | 4.157 / 336416 |
| 2x8 | lookup | 4.097 / 337904 | 4.095 / 337904 | 4.117 / 337788 |
| 2x8 | factory | 4.161 / 341624 | 4.254 / 341592 | 4.082 / 341408 |
| 2x64 | decl | 4.485 / 434152 | 4.541 / 434488 | 4.426 / 431304 |
| 2x64 | lookup | 4.909 / 453208 | 4.874 / 453208 | 4.919 / 453204 |
| 2x64 | factory | 5.238 / 473388 | 5.263 / 474524 | 5.332 / 472720 |
| 4x64 | decl | 5.224 / 484988 | 5.268 / 486124 | 5.222 / 477996 |
| 4x64 | lookup | 6.065 / 546020 | 6.109 / 545968 | 6.154 / 545820 |
| 4x64 | factory | 6.949 / 573216 | 6.864 / 573884 | 6.800 / 571612 |
| deep | decl | 4.063 / 340840 | 3.984 / 341204 | 4.119 / 340280 |
| deep | lookup | 4.136 / 341884 | 4.084 / 342168 | 4.021 / 341728 |
| deep | factory | 4.107 / 346636 | 4.261 / 346572 | 4.193 / 346256 |

Separate Clang traces used `-Xclang -ftime-trace=<file> -Xclang
-ftime-trace-granularity=0`. Filtering class and function instantiations
by fixture types at widths 16, 32, 64 and 128 gave 136, 528, 2080 and
8256 baseline `ZuTypeIndex_` instances for lookup and the same counts of
`ZuType__` for factory. Both chains disappeared. Lookup selected one
`ZuType_` per requested field. Factory selected none. Derived traces
showed no recursive `ZuTypeMap_` adaptation. Header-only background work
accounted for 22 unrelated `ZuTypeMap_` and 22 unrelated `ZuTypeIndex_`
instances per trace.

The apparent CPU increases at 16 fields did not repeat. A second warm-up
and five pairs starting in the opposite order gave declaration medians
3.925 / 334980 and 3.923 / 335728, and lookup medians 4.094 / 337332
and 4.010 / 337200, baseline and current respectively. An include-only
control gave 3.862 / 327488 and 3.820 / 328024. Parsing the revised
header alone thus accounted for 536 KiB of additional peak RSS. Ordinary
declarations also publish a lookup alias. The total declaration delta
was 672–1076 KiB across the four widths. Traces showed no field-specific
name table at declaration. The small fixed parsing cost accompanies the
shared API, while inheritance-specific templates stay in ZfDerive.hh.

At 128 fields, lookup used 43% less compiler user time and 29% less peak
RSS. Factory used 19% less user time and 26% less peak RSS. For 4 × 64
declarations, direct ID bases cost 6992 KiB over unchecked composition,
and the table cost 8128 KiB. Neither validation strategy consistently
led on CPU time. Direct bases retain declaration-time rejection without
eager name hashing.
