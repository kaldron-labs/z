# SFINAE constraint audit

The [source inventory](inventory.md) found 401 unnamed defaults using
conditional wrappers, including two on class templates. These are review
candidates for moving a constraint from a default type into the type of a
non-type parameter. The inventory groups authored declarations by file.
A separate compiler probe confirmed that
[`ZtArray::all`](../../../zt/src/ZtArray.hh#L1016) accepts an explicit
`void` at a call that fails when deduction uses its default.

[`sfinae_default`](../../../tools/zverify/cpp.mjs) checks constraint-only
defaults on function templates. It follows aliases that forward a result
type through `ZuIfT` and recognizes Z wrappers that select a helper's member
type. Defaults consumed as types and class-template detection parameters
stay outside the check. The checker reports without applying edits because
a signature change can affect overloads, explicit calls, and symbols.

[`sfinae_predicate`](../../../tools/zverify/cpp.mjs) reports a redundant
`decltype` around an existing `ZuIfT` gate. It reports predicate-only
probes for review because changing them to test truth changes participation.
The [array deduction guide](../../../zu/src/ZuArray.hh#L1034) is an example.
Call, construction, and member-access probes still test well-formedness.

The [C++ guidelines](../../../docs/cpp.md#sfinae-parameter-constraints),
[implementation skill](../../../skills/implementation/SKILL.md), and
[audit reference](../../../skills/audit/references/code-structure.md#sfinae-parameter-constraints)
describe the distinction.

The updated verifier scanned 138 Zu files and 153 Zm files. It reported
145 bypassable defaults and one predicate probe in Zu, and 230 bypassable
defaults in Zm. These are diagnostic counts and include macro expansions.
`ZmHeapTest.cc` passed separately with the target-specific defines and
include path, closing the module run's only coverage gap. Zu also reported
an existing callback-borrow review in `ZuDateTime.cc`.
All 55 verifier tests passed.
