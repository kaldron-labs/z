# ZfDerive and ZfStructRenderWith

* **Author** hrogers-kaldron
* **Status** Approved for implementation
* **Date** 2026-12-23

## Overview

`ZfDerive` lets a derived type reuse the field declarations of one or more
reflected bases. The caller lists the bases in reflection order and declares
only the fields introduced by the derived type. A compile-time field adapter
binds each inherited field to the derived object. Typed accessors and runtime
descriptors then share the same field order and reach the same members.

`ZfStructRenderWith` composes a facet from fields already bound to its object
and an optional selection of fields from Core. FIX messages use it to put
session fields before the body without adding session fields to Core.

Implement the [four milestones](#detailed-implementation-plan) in order.
The [breaking migration](#breaking-change-and-dependent-migration) covers
all dependents. The [review resolutions](goldfish_review_report.md)
record the decisions behind the plan. No design decisions remain open.

## The Problem

A type with a single reflected base can already inherit its field list through
[overload lookup](../../../zu/src/ZuStruct.hh#L474).
[ZfStructTest](../../../zf/test/ZfStructTest.cc#L57) covers this case.
Declaring [ZfStruct](../../../zf/src/ZfStruct.hh#L4159) on the derived type
introduces a more specific overload that returns only the newly declared
fields. Repeating base declarations makes callers maintain a second copy of
each field's access rules and properties.

The [multiple inheritance example](goal.md) also exposes a runtime risk.
If `B` starts at a nonzero offset in `C`, passing the address of a complete
`C` to the original [integer getter](../../../zf/src/ZfStruct.hh#L2537) or
[setter](../../../zf/src/ZfStruct.hh#L2567) for `B` loses the adjustment to
the `B` subobject. A write to `bar` could overwrite `foo` even if the field
names and order appear as expected.

[FIX session declarations](../../../zfix/src/ZfixFields.hh#L37) have a
different requirement. The fields already target the message type.
`ZfStructRender` can select Core fields but cannot insert an independent
list. Two FIX macros consequently reproduce the render internals, and
50 complete FIX facets manually register concatenated lists.

## Goals

- Accept `ZfDerive(, B, A, (bar,, Int32))` and expose `foo, bar` in the
  [single base example](goal.md).
- Accept `ZfDerive(, C, (A, B), (bah,, Int32))` and expose `foo, bar, bah`.
  Preserve the order within each base and append local fields last.
- Use the existing `Field::Adapt` pattern to preserve inherited field IDs,
  types, properties and access restrictions. Keep the original base
  declarations usable independently.
- Verify typed access, runtime access and field matching against the same
  object. With distinct values in all three members, updating `bar` through
  runtime reflection must change only `B::bar`. A serialization round trip
  must preserve all three values.
- Perform the mapping at compile time without adding per-object storage,
  heap allocation or dispatch to field access.
- Reject an invalid declaration when the compiler forms its field list,
  even if no code uses the schema. Reject an invalid named field request
  at its point of use. Ordinary C++ diagnostics suffice.
- Replace the FIX-specific render macros and direct session-list registrations
  with the shared Zf facility. Keep FIX field order, access and wire behavior
  explicit and testable.
- Treat this as an intentionally breaking change. Propagate it to all
  dependents, including generated consumers, examples, tools, benchmarks,
  tests, packaging and documentation.

## Non-Goals

- Discover bases automatically or infer session fields from an object's type.
- Change C++ object layout, copy base members into separate storage or
  introduce inheritance-specific codec logic.
- Preserve source or binary compatibility, generated identifier spellings or
  legacy helper macros. Do not add shims, forwarding aliases or parallel
  registration paths to keep old call sites working.

## Technical Plan

### Public header

Create `zf/src/ZfDerive.hh`. It includes `<zof/ZfStruct.hh>` and defines
`ZfDerive`, its argument expansion, the inherited field adapter, list
composition and derived registration. Applications using inheritance include
`<zof/ZfDerive.hh>` directly. Keep the dependency one-way so ordinary
`ZfStruct` users do not parse the inheritance templates.

Keep `ZfStructRenderWith`, shared declaration, ID uniqueness, registration
and lookup machinery in
[ZfStruct.hh](../../../zf/src/ZfStruct.hh#L4159). Add `ZfDerive.hh` beside
`ZfStruct.hh` in the [Zf public header list](../../../zf/src/CMakeLists.txt#L17).
The [library rule](../../../cmake/ZTargets.cmake#L112) stages and installs
these headers. Verify that a consumer can declare a base and derived type
with only `<zof/ZfDerive.hh>` included, using both the build and install trees.

### Shared type selection

Replace the recursive [ZuType__](../../../zu/src/ZuTL.hh#L73) in
`zu/src/ZuTL.hh` with the compiler's `__type_pack_element<I, Ts...>`.
Keep the public `ZuType<I, Ts...>` and `ZuType<I, ZuTypeList<Ts...>>`
forms. The primary `ZuType_` and its list specialization both select
directly from their packs. Unwrap only the outer list. Preserve the exact
selected type, including references and cv-qualifiers. An out-of-range
index must still fail at compile time. Remove the recursive helper.

This removes the recursive selection chain for all `ZuType` callers.
The general `ZuTypeIndex` retains its first-match semantics for arbitrary types.
Field indices have a separate, cheaper path because each field has a name.

### Declaration and field order

Expose `ZfDerive(API, ObjectOrFacets, Bases, ...)`. Keep the first two
arguments and local field syntax of `ZfStruct`. Accept a single base name or
a parenthesized, nonempty list. Allow an empty local field list. The API
argument continues to control matcher visibility.

Core is the object's full registration. A facet selects and orders fields
for a particular use. The full list includes skipped metadata. The active
list omits skipped entries. A matcher returns the zero-based active position
of a field name or a negative value for a miss.

```text
ZfDerive(, C, (A, B), (bah,, Int32))

ZuFields<A, Core>   --> map to C through A --> foo  ┐
ZuFields<B, Core>   --> map to C through B --> bar  ├─ ZuTypeConcat
local declarations  ------------------------> bah  ┘       |
                                                          v
                                      ZfFields_C [foo, bar, bah]
                                          |                 |
                                   full ID lookup     ZuActiveFields
                                                            |
                                               indices, matcher, schema
```

Use the [ZuStruct argument helpers](../../../zu/src/ZuStruct.hh#L454)
for the object and facets. Strip the base argument's outer parentheses
inside a type list so base names enter C++ as types. Reuse the local
field declaration and list expansion from `ZfStruct`. Keep local declarations
in the enclosing namespace. Do not expand a second registration for locals.

### Compile-time requirements

Each listed B must be a distinct public, unambiguous base of D with its own
`ZfStruct` or `ZfDerive` declaration. A `ZuStruct` declaration does not
qualify. Require these properties when forming `ZfFields_D`, before any
getter, matcher or schema is used. A conversion inside a getter alone would
leave errors undetected for empty bases and unused fields.

In `ZfDeriveFields_<D, Bases, Local>`, require a nonempty base list, B
different from D and [ZuIsConvertible](../../../zu/src/ZuLib.hh#L539)
from `D *` to `B *`. Use the existing
[Core matcher declaration](../../../zf/src/ZfStruct.hh#L4151) to identify
each Zf registration. In a private namespace in `ZfDerive.hh`, declare a
deleted function template `ZfFieldMatcher_(B *, ZuFacet::Core *)` with B
as the template parameter. Check the unqualified call in a requires
expression in that namespace. An exact non-template registration wins.
An inherited overload needs a pointer conversion and loses to the deleted
template. The check requires no matcher definition or runtime call.
Keep this template out of ordinary matcher lookup.

### Compose the field lists

Use [ZuTypeApply](../../../zu/src/ZuTL.hh#L379) once on each full
`ZuFields<B, ZuFacet::Core>`. Give `ZfDeriveBase_<D, B>` a variadic
`Map<Field...>` alias whose result is
`ZuTypeList<typename Field::template Adapt<Adapter>...>`. This expands the
whole pack in declaration order, including skipped fields. An empty pack
produces an empty list. Each inherited field has one adaptation at this
level. [ZuTypeMap](../../../zu/src/ZuTL.hh#L125) would recursively build
a list for each suffix, processing a quadratic total of pack elements for
one wide base.

Join the mapped lists in base order and append Local with one
[ZuTypeConcat](../../../zu/src/ZuTL.hh#L328) over the lists. Keep the
number of input lists proportional to the number of bases. Passing one
singleton list per field would recreate the suffix cost.

### Duplicate IDs

An ordinary [field declaration](../../../zu/src/ZuStruct.hh#L325) defines
a struct named for the object and ID. Repeating `foo` in `ZfStruct` for
`A` redefines `ZuField_A_foo`. Keep this compiler diagnostic for repeated
local fields. Across bases, `ZuField_A_foo` and `ZuField_B_foo` are distinct
types, so composing their lists alone cannot trigger the same error.

For both `ZfDerive` and `ZfStructRenderWith`, make the shared helper that
publishes the combined list inherit directly from the ID types in [ZuFieldIDs](../../../zu/src/ZuStruct.hh#L488).
Specialize the helper on the complete list and its unpacked ID list. Its
nested result alias returns the original combined list unchanged. Obtaining
that alias when declaring `ZfFields_C` forces the compiler to form the
helper even if the application never uses lookup, a matcher or a schema.

Both declarations of `foo` contribute the same `ZuStringT<"foo">` direct
base. C++ rejects the repeated base. Expand all IDs together, including
local and skipped fields, so a collision across any two sources fails.
No helper is instantiated as an object or added to the application's
inheritance hierarchy. Distinct IDs can still name same-spelled members
through different base accessors.

This adds one direct base per field to the compile-time helper. Apply it
once per composite list. Form the ID pack directly and let the compiler
reject repeated bases. Do not compare pairs, sort, deduplicate, build a name
table solely for validation or perform a second uniqueness pass. The
[isolated measurements](goldfish_review_report.md#supporting-evidence-for-findings-3-and-4)
do not establish a speed advantage over eager hashing. Measure the helper
again with adaptation and lookup enabled.

### Adapt each inherited field

Define `Adapter<Base>` inside `ZfDeriveBase_<D, B>`. In the pack expansion
above, `B` is the listed C++ base and `Base` is the accessor supplied by
the field's adapter contract. The distinction matters when `B` is itself derived.

Follow [Zdb's accessor forwarding](../../../zdb/src/Zdb.hh#L537) and
[ZfTuple's field mapping](../../../zf/src/ZfTuple.hh#L199). The adapter
inherits the accessor, sets its object type to `D` and retains the source
accessor as `Orig`. For active fields, forward const lvalues, mutable lvalues
and rvalues to the matching base reference, preserving the getter's return
type and value category. Forward setter values with `ZuFwd`. Convert the
object explicitly to the listed base before calling the source accessor,
including for generic lambda getters that would otherwise see `D`.
Retain read-only behavior. Give skipped fields a metadata-only adapter
that never forms a getter, setter or reference to `ReadOnly`.

For a runtime write to `bar`, the integer wrapper instantiated by `Adapt`
recovers a `C *` from the erased address. The adapter converts the resulting
`C &` to `B &` before the original setter runs. The compiler supplies the
subobject adjustment. No offsets, stored pointers or extra runtime callbacks
are needed. Each level of inheritance repeats the typed conversion along its
own declared path.

Keep the adapted accessor as the new Zf field's `Orig`, so tuple indexing
sees the same type as the next adapter receives. Subsequent property renders
must retain that identity following [ZfFieldRender_](../../../zf/src/ZfStruct.hh#L4179).
A later tuple or shim adapter can replace access without being forced to
convert its own object to `B`. Preserve the field code, value type, properties,
defaults, key IDs and constructor positions. No automatic renumbering occurs.
A derived type using constructor-based loading needs a constructor compatible
with the combined properties.

### Registration and facets

Share the registration tail with `ZfStruct`. Declare `ZuStructured_(D *)`
and use `ZfStruct_Render` to register the combined list for Core and any
facets listed on the derived declaration. For example, `(C, JSON)` exposes
the combined Core list to JSON. An explicit `ZfStructRender` on another
facet selects, orders and decorates fields from that same list. Use the existing
`ZfStructImpl(C)` and `ZfStructImpl(C, Facet)` definitions for registered
matchers. No changes to runtime descriptor layout or codec dispatch are needed.

For an unregistered facet, return an empty field list and a matcher miss.
In the object's namespace, `ZfDerive` declares two function templates for
fixed D and arbitrary facet F. The result of `ZuFields_(D *, F *)` is
`ZuTypeList<>` and the result of `ZfFieldMatcher_(D *, F *)` is `ZuFalse`.
The latter selects the [generic matcher](../../../zf/src/ZfStruct.hh#L4352)
over the empty active list. Both declarations participate in unevaluated
lookup and need no definitions.

These exact D matches outrank an implicit conversion to any base, including
when multiple bases register the facet. Explicit non-template registrations
for D win at equal conversion rank. Declare the fallbacks before the first
query and keep them local to derived declarations. They are separate from
the private deleted overload used solely to check Core registration.

### Lookup by field ID

Separate [declaration names](../../../zf/src/ZfStruct.hh#L4120) from
public lookup. Use a private token-pasting macro for declaring local fields,
declaring rendered fields and building their lists. Generated identifiers
are private. Building a list through public lookup would refer back
to the list before it exists.

Emit a namespace-local alias template `ZfLookup_C<ID>` beside each completed
list, including ordinary structs and named renders such as `ZfLookup_C_Wire`.
Expand `ZfField(C, bar)` to `ZfLookup_C<"bar">`. This keeps a leading
namespace qualifier attached to the declared alias and supports facet tokens
that have no corresponding object type.

Use one checked ordinal lookup parameterized by the selected list and ID.
Obtain the position from [ZuFieldNames](../../../zu/src/ZuStruct.hh#L539)
via `ZuFieldNames<ZuFieldIDs<List>>::index<ID, true>`. Require the result
to be less than `List::N` before using it. Missing and ambiguous names
return the same end sentinel. Instantiate the table only on demand and
share it across queries with the same ordered IDs.

- For `ZfField` and the source of `ZfStructRender`, use the complete list
  and select the exact field type with the optimized `ZuType`.
- For [ZfFieldIndex](../../../zf/src/ZfStruct.hh#L4123), query
  `ZuActiveFields<O>` directly, preserving its default facet. Return the
  checked position as a `ZuUnsigned<I>` constant object. Avoid both the
  initial field-type lookup and a recursive `ZuTypeIndex` search. The
  expression still converts to an unsigned constant and exposes `V` and
  `operator()`. Its concrete wrapper type changes from `ZuTypeIndex<...>`.
  Verify callers that deduce the expression type.

An invalid named request fails at its use site. A skipped ID is valid
metadata but has no active index. Unknown runtime input still produces a
matcher miss.

| API | Source and result |
| --- | --- |
| `ZfField(C, bar)` | Full list, including skipped fields. Returns the adapted field type. |
| `ZfFieldIndex(C, bar)` | Look up the ID directly in the active list and return its checked ordinal. |
| `ZfStructRender(, C, Wire, bar, foo)` | Resolve source fields by public lookup, then declare facet types in the requested order. |
| `ZfField(C_Wire, bar)` | Return the actual rendered field type, including its facet properties. |

### Compose a facet with ZfStructRenderWith

Expose `ZfStructRenderWith(API, O, Facet, Fields, ...)` from
[ZfStruct.hh](../../../zf/src/ZfStruct.hh#L4207). The fourth argument is a
`ZuTypeList` of Zf fields already bound to O. Accept an alias, a template
application or a parenthesized type expression containing commas. Strip
the outer parentheses with [ZuPP_Strip](../../../zu/src/ZuPP.hh#L63).
The remaining arguments follow the same ID and property grammar as
`ZfStructRender`.

| Declaration | Fields in the registered facet |
| --- | --- |
| `ZfStructRender(API, O, F, ...)` | The selected Core fields, possibly empty |
| `ZfStructRenderWith(API, O, F, Fields)` | Exactly Fields, including an empty list |
| `ZfStructRenderWith(API, O, F, Fields, ...)` | Fields followed by the explicitly rendered Core fields in argument order |

Both public macros use one private expansion for declaring rendered types,
assembling the list and publishing the facet. Ordinary rendering supplies
an empty prefix. For a supplied list, keep its field types, properties,
order and skipped metadata intact. It contributes no generated field
declarations. Apply property additions only to the selected Core fields.
Use the supplied list directly when there are no trailing IDs. Otherwise
join the two lists once with `ZuTypeConcat`. Ordinary rendering needs no
concatenation. An omitted selection never appends Core implicitly.

Require each supplied field's object type to be O. Check that requirement
while expanding the supplied pack. For the composed facet, use the shared
[duplicate check](#duplicate-ids) across the entire list, including prefix
and selection collisions. Neither operation needs a second lookup table.
Keep the ordinary `ZfStructRender` path free of composition-only checks.

Publish one completed facet list, its namespace-local lookup alias, the
`ZuFields_` overload and the API-qualified `ZfFieldMatcher_` declaration.
The owner supplies `ZfStructImpl(O, Facet)` once per linked program.
Facet lookup sees prefix and selected IDs. Core lookup, default field
indices and object layout are independent of this facet. The prefix
requires no inheritance adapter or runtime representation.

#### FIX composition

Use [SessionFields<O>](../../../zfix/src/ZfixFields.hh#L90) for the 12
session fields. Define `Zfix::MessageFields<O>` once beside it as
`ZuTypeConcat<SessionFields<O>, ZuFields<O, ZuFacet::Core>>`. This is the
common FIX field order for a complete message. Keep the choice of session
fields in Zfix. The two public call shapes are illustrated below.

```cpp
ZfStructRenderWith(ZfixAPI, Logon, FIX, Zfix::MessageFields<Logon>);
ZfStructRenderWith(ZfixAPI, Logon, FIXLogon, Zfix::SessionFields<Logon>,
  encryptMethod, heartBtInt, resetSeqNum, maxMessageSize, rawAuth, signature);
```

The first form registers a finished typelist. The second adds the selected
body fields and retains signature placement. A custom complete list can
also be supplied directly as `(ZuTypeConcat<First, Second>)`. Keep
`ZfStructRender` for plain selections with no prefix. Keep parameterized
projections such as [NoOrig](../../../zfix/util/load_fix.hh#L86) as
projections because they compute a different list for each input facet.

### Breaking change and dependent migration

Generated field names and render internals are implementation details.
Consumers use `ZfField`, `ZuFields`, `ZfFieldIndex` and the public render
macros. Change callers that depend on old names, overloads or index wrapper
types. Keep public qualified lookup and exact field identity where the
API requires them. Never restore an obsolete declaration to repair a caller.
Update generator templates at their source and regenerate any affected
outputs. Rebuild all consumers of changed headers and libraries together.

### Construct descriptors from the active field pack

Update [ZfVFieldFactory](../../../zf/src/ZfStruct.hh#L4321) in
`zf/src/ZfStruct.hh` for both ordinary and derived objects. Keep
`Fields = ZuActiveFields<O, Facet>`. Delegate the default constructor
with `Fields{}` and `ZuMkSeq<N>{}` so the private constructor deduces
both `ZuTypeList<Field...>` and `ZuSeq<I...>`.

Expand `Field...` directly into `m_fields`, constructing each configured
`VField` from its field tag and the existing facet pointer. Expand only
`I...` into `m_ptrs`, taking the address of each completed descriptor and
retaining the conversion to `const ZfVField *`. This removes every indexed
type selection from the factory, even after optimizing `ZuType`. Keep
member initialization order, storage, singleton identity and the returned
span unchanged. Preserve the empty-list branch in `ZfVFields` so an empty
or all-skipped facet never instantiates the factory.

### Cost and verification boundaries

For N fields, selecting all N types or locating all N distinct types with
the old recursive helpers produced N(N+1)/2 instantiations **per helper**
in an isolated Clang 21 trace. The counts were 136, 528, 2,080 and 8,256
at widths 16, 32, 64 and 128. The acceptance criterion is removal of those
recursive chains from the changed paths. The following costs still matter.

- With B bases and N total fields, `ZuTypeConcat` can process O(B × N)
  pack elements. Each explicitly reflected level also adapts its inherited
  fields again. Measure wide base lists and deep inheritance separately.
- [ZuActiveFields](../../../zu/src/ZuStruct.hh#L485) still uses recursive
  [ZuTypeGrep](../../../zu/src/ZuTL.hh#L152). Its intermediate packs can
  have quadratic aggregate size. Reuse the active list for the same object
  and facet. This plan leaves the shared filtering algorithm unchanged.
- Name lookup uses linear probing. With bounded ID lengths and well-distributed
  hashes, building the table is expected linear work and each query is
  expected constant work. Clustering can make construction quadratic.
  Compiler costs for direct base checks and pack selection are implementation
  dependent. The design makes no worst-case linear build-time guarantee.

Scratch probes confirmed direct selection on Clang 21 and GCC 15 in C++23
mode. Clang also accepted the variadic map, checked active ordinals and
the two-pack descriptor constructor with a skipped field. The probes cover
isolated expressions. A separate Clang probe compiled and ran a complete
FIX list, a prefix with a decorated selection and an empty facet. Scratch versions of the
session and load mappings also passed syntax checks with current FIX
headers. These probes exercised the list and matcher mechanics only.
GCC 15 accepted the isolated pack selector. Its earlier Zf header probe
failed on [existing declarations](goldfish_review_report.md)
before testing the new registration rule. The integrated builds and
traces below remain pending.

#### Verification milestones

The [implementation plan](#detailed-implementation-plan) groups the checks
by dependency. Measure the isolated helpers and the integrated consumers
separately so compiler traces can identify the source of a regression.

## Alternatives Considered

### Concatenate the original field lists

**Rejected by author:** Concatenation preserves field order but loses the
pointer adjustment required by a secondary base. In the [example](goal.md),
the callback for `bar` would interpret the address of C as the address of B.
The adapter recovers C first, then lets C++ convert it to B.

### Keep named lookup local to each declaration

**Rejected by author:** Keeping the existing token expansion would limit the
change to ordinary callers, but `ZfField(C, bar)` would fail even though
`bar` appears in C's field list. Adding inherited lookup only to indexing
and rendering would split the API. Resolving names against the appropriate
list gives callers one spelling for local and inherited fields.

### Take the first matching ID

**Rejected by author:** First-match lookup hides a later field while
serialization can still visit both. Dropping the later field from every
view silently discards a declared member. Rejecting the declaration makes
the conflict visible even when no code looks up the ID.

### Build the name table for every declaration

**Rejected by author:** Checking `ZuFieldNames<IDs>::unique` would reuse
the table when callers later request a name, but it hashes every ID even
when the program only iterates the fields. Direct ID bases give a declaration
error without forcing table construction. Both approaches incur compiler
work. The [measurements](goldfish_review_report.md#supporting-evidence-for-findings-3-and-4)
leave the relative cost open for integrated testing.

### Keep FIX-specific render macros

**Rejected by author:** Both FIX macros reproduce Zf's declaration and
registration logic. Every change to facet lookup or matcher declarations
would require three synchronized implementations. A single shared render
expansion leaves only the selection of session fields in Zfix.

### Map and select fields recursively

**Rejected by author:** Recursive mapping rebuilds successive suffixes.
Selecting each type by position or finding each position by type also
repeats earlier work. At 128 fields the isolated trace counted 8,256
instantiations for each recursive selection helper. Expand whole packs
for adaptation and descriptor construction. Use direct pack selection
for individual types and a shared active-name table for field indices.

## Detailed Implementation Plan

Use the current build configuration and the existing [Zu](../../../zu/test/CMakeLists.txt)
and [Zf](../../../zf/test/CMakeLists.txt) test targets. Batch edits within
each milestone and reuse incremental build artifacts. At each handoff,
review the changed declarations, names, Z utilities, object lifetimes and
allocation behavior against the [repository rules](../../../AGENTS.md).
Repair any findings before moving on. Only `zf/src/ZfDerive.hh` is new.
The remaining files below are edits. No file deletions are planned.

### 1. Select types directly in Zu

1. In [zu/src/ZuTL.hh](../../../zu/src/ZuTL.hh#L73), replace the recursive
   selector with the [shared type selection](#shared-type-selection)
   mechanism. Preserve both public forms and avoid unwrapping a nested list
   twice. Leave general mapping, filtering and reverse lookup unchanged.
2. In [zu/test/ZuTLTest.cc](../../../zu/test/ZuTLTest.cc), assert exact
   results at the first, middle and last positions for raw packs and a
   list. Cover singleton and repeated types, a nested list, const and
   reference types. Include a wide pack covering every position so a
   recursive implementation is visible in the trace.
3. Build and run ZuTLTest. In isolated syntax-only compilations, confirm
   that selection from an empty list and past the end of a nonempty one
   fails. Use the same flags for a valid control. Accept this milestone
   when the control and unit test pass, both invalid cases fail and the
   selector trace has no recursive chain.

### 2. Compose, query and access derived fields

1. In [zf/src/ZfStruct.hh](../../../zf/src/ZfStruct.hh#L4120), split the
   private declaration spelling from public lookup. Use the private spelling
   for local and rendered declarations and their own list entries. Resolve
   a render's source ID through public lookup. Factor the common list
   registration tail and emit each namespace-local lookup alias only after
   the corresponding list is complete. Implement the shared checked ordinal
   and the distinct full and active paths in [Lookup by field ID](#lookup-by-field-id).
   Update the header's field macro comments to describe inherited types.
2. In the same header, update [ZfVFieldFactory](#construct-descriptors-from-the-active-field-pack)
   to consume field and index packs directly. Preserve the configured
   descriptor type and the empty-span path. Leave matcher definitions,
   schema layout and allocation unchanged.
3. Create `zf/src/ZfDerive.hh` with a header guard and a direct include of
   `<zof/ZfStruct.hh>`. Implement the base conversion and registration
   requirements, the variadic adapter and the ordered list composition.
   Force the [duplicate-ID helper](#duplicate-ids) when publishing the list.
   Expand the local fields once, declare the derived facet fallbacks and
   use the common registration tail. Keep the private registration probe
   out of the object's namespace. Add the header to
   [zf/src/CMakeLists.txt](../../../zf/src/CMakeLists.txt#L17) so tests and
   installed consumers can include it.
4. In `zf/src/ZfStruct.hh`, implement the [shared render expansion](#compose-a-facet-with-zfstructrenderwith)
   and place the duplicate-ID helper there for both composite declarations.
   Keep inheritance adaptation in `ZfDerive.hh`. Remove redundant render
   helpers once all dependent macros have migrated.
5. Extend [zf/test/ZfStructTest.cc](../../../zf/test/ZfStructTest.cc) with
   a direct include of the new header. Cover both [goal examples](goal.md),
   an empty registered base, no local fields, reversed base order and an
   explicitly registered third level. Verify exact field types for qualified
   names and renders, active indices, metadata, method and lambda access,
   read-only behavior, key extraction and tuple projection. Compare typed
   reads, runtime writes and a JSON round trip using distinct member values.
   Include a second-base write that leaves every other member unchanged.
   Replace the assertion tied to `ZfFields_FieldBase` with an assertion
   on the public list and its expected field type. In
   [zf/test/ZfCBORTest.cc](../../../zf/test/ZfCBORTest.cc#L322), use
   `ZfField(Object_CBOR, kty)` and `ZfField(Object_CBOR, data)` and
   retain CBOR facet ordinals distinct from Core ordinals.
6. In `ZfStructTest.cc`, register one facet only on B and give both bases
   a shared facet. Query both on C without registering them there. Require
   empty typed lists and runtime spans and negative matches. Check the
   original base registrations still work. Register another facet on C
   that renders only `bar`. Verify that its facet matcher returns zero,
   its Core index remains one, and a write reaches B alone. Check a custom registration pair, a custom descriptor
   receiving the chosen facet, and stable descriptor addresses on repeat
   queries. Retain ordinary inherited lookup tests for types without
   `ZfDerive`. Exercise `ZfStructRenderWith` with an empty prefix, both
   lists empty, a parenthesized complete list, a subset with added
   properties and a derived object's adapted fields. Assert exact prefix
   type identity, selected field order, facet lookup, matcher positions,
   runtime access and independence of Core.
7. Extend [zf/test/ZfSkipTest.cc](../../../zf/test/ZfSkipTest.cc) with the
   new header. Include skipped metadata before and between active fields.
   Verify lookup of skipped IDs, dense active ordinals, descriptor order,
   matcher misses and an all-skipped facet. No skipped accessor may be
   instantiated. Include a skipped field in the supplied facet prefix.
8. Build and run ZfStructTest, ZfSkipTest and ZfCBORTest. Use temporary translation
   units outside the source tree with the configured compiler and staged
   headers for negative checks. Compile each invalid declaration alone
   without using the resulting type. Cover missing registration, unrelated,
   inaccessible and ambiguous bases, and duplicate IDs across bases, local
   fields and skipped entries. For `ZfStructRenderWith`, reject an
   incorrectly bound prefix, duplicate supplied IDs and a supplied ID
   repeated in the selection, including skipped IDs. Separately request
   a missing field, render a missing ID and request an active index for
   a skipped field. Check a
   valid control for each failure. Accept this milestone when the positive
   tests pass and the invalid cases fail at the specified operation,
   independent of diagnostic wording.

### 3. Migrate FIX and all other dependents

Add `MessageFields<O>` to [zfix/src/ZfixFields.hh](../../../zfix/src/ZfixFields.hh#L90).
Replace each complete FIX alias and its hand-written registration with the
complete-list form. Remove the old aliases and any separate declarations
of the matcher. Preserve the export annotation for library symbols.
Delete both local render macros, their undefinitions and all 17 invocations.
Use the prefix-plus-selection form at those 17 sites, keeping the selected
IDs and properties in wire order.

The inventory below covers all 50 complete registrations in 22 C++ files.
Counts exclude the 17 selected renders. Each file is an edit.

| File | Complete facets | Migration |
| --- | ---: | --- |
| [zfix/bench/zfixbench.cc](../../../zfix/bench/zfixbench.cc) | 5 | Order, Execution, MarketRequest, Snapshot, Update. |
| [zfix/example/zfix.hh](../../../zfix/example/zfix.hh) | 3 | Order, Execution, Event. |
| [zfix/itest/ingress_io_test.cc](../../../zfix/itest/ingress_io_test.cc) | 1 | Packet. |
| [zfix/itest/raw_io_test.cc](../../../zfix/itest/raw_io_test.cc) | 1 | Packet. |
| [zfix/itest/recovery_io_test.cc](../../../zfix/itest/recovery_io_test.cc) | 1 | Order. |
| [zfix/itest/reset_io_test.cc](../../../zfix/itest/reset_io_test.cc) | 1 | Order. |
| [zfix/itest/session_io_test.cc](../../../zfix/itest/session_io_test.cc) | 1 | Order. |
| [zfix/src/ZfixSession.hh](../../../zfix/src/ZfixSession.hh) | 7 | Logon, HeartBt, TestReq, ResendReq, Reject, SeqReset, Logout. Remove `ZfixSessionRender`, migrate 13 selections and use `ZfixAPI`. |
| [zfix/test/ZfixContextTest.cc](../../../zfix/test/ZfixContextTest.cc) | 2 | Order, BinaryRequest. Add a matcher definition for BinaryRequest. |
| [zfix/test/ZfixDemo.hh](../../../zfix/test/ZfixDemo.hh) | 3 | Request, Report, Event. |
| [zfix/test/ZfixDispatchTest.cc](../../../zfix/test/ZfixDispatchTest.cc) | 2 | A, B. |
| [zfix/test/ZfixFrameFuzz.cc](../../../zfix/test/ZfixFrameFuzz.cc) | 1 | OutBody. |
| [zfix/test/ZfixLinkTxTest.cc](../../../zfix/test/ZfixLinkTxTest.cc) | 1 | Order. |
| [zfix/test/ZfixManagedTest.cc](../../../zfix/test/ZfixManagedTest.cc) | 1 | Order. |
| [zfix/test/ZfixRawTest.cc](../../../zfix/test/ZfixRawTest.cc) | 1 | RoutingValue. |
| [zfix/test/ZfixRxTest.cc](../../../zfix/test/ZfixRxTest.cc) | 1 | Order. |
| [zfix/test/ZfixSelectTest.cc](../../../zfix/test/ZfixSelectTest.cc) | 3 | Order, SignedOrder, BinaryOrder. Add matcher definitions for SignedOrder and BinaryOrder. |
| [zfix/test/ZfixSignTest.cc](../../../zfix/test/ZfixSignTest.cc) | 6 | Signed, OptionalSigned, ComponentSigned, OptionalPartSigned, CtorSigned, GroupedSigned. Add matcher definitions for all six listed types. |
| [zfix/test/ZfixTxMsgTest.cc](../../../zfix/test/ZfixTxMsgTest.cc) | 4 | Order, ArchiveOnly, GroupOrder, WithComponent. |
| [zfix/test/ZfixTxTest.cc](../../../zfix/test/ZfixTxTest.cc) | 1 | Order. |
| [zfix/test/ZfixWireTest.cc](../../../zfix/test/ZfixWireTest.cc) | 1 | Order. |
| [zfix/util/load_fix.hh](../../../zfix/util/load_fix.hh) | 3 | Order, Cancel, Report. Remove `ZfixLoadRender` and migrate four workload selections. |

[ZfixSession.cc](../../../zfix/src/ZfixSession.cc) and
[load_fix.cc](../../../zfix/util/load_fix.cc) already define their
matchers. Keep existing definitions, including the example executables'
separate definitions and [ZfixDemo.cc](../../../zfix/test/ZfixDemo.cc).
Nine test registrations previously relied on generic matcher fallback.
Add exactly one `ZfStructImpl(O, FIX)` after each of those migrated
declarations in the three test files identified above. Link and invoke
their matchers so an omitted definition fails the test. Do not add an
implicit matcher mode to the new macro.

Migrate the remaining direct generated-name users in the same change.

- [zfix/src/ZfixSBETime.hh](../../../zfix/src/ZfixSBETime.hh#L77) uses
  `ZuFields` with explicit Core for Decimal and MonthYear and qualified
  `Detail::ZfField` for the Clock and ZonedClock fields. Keep its
  facet-dependent composite templates.
- [zpb/itest/zprotocproto2.cc](../../../zpb/itest/zprotocproto2.cc#L32)
  uses `legacy::ZfField(Row, raw)` and `legacy::ZfField(Row, label)` to
  verify generated defaults. Check fresh [zprotoc output](../../../zpb/src/zprotoc.cc#L1648).

Extend [ZfixSessionTest.cc](../../../zfix/test/ZfixSessionTest.cc)
and [ZfixLoadFIXTest.cc](../../../zfix/test/ZfixLoadFIXTest.cc) to compare
full and selected facets. Check all 12 session fields precede the first
body field exactly once, signature position, optional text selection,
filtered reports, matcher positions and encoded bytes. Keep FIX tag
validation separate from Zf ID uniqueness.

Repeat a tracked-source search across the whole checkout for private render
helpers, generated object and facet names, removed FIX macros and manual
FIX registrations. Distinguish Zf field-code templates from generated field
names. Follow references into generated output, packaging probes and
optional targets. Propagate every break even in disabled components. Update
the file inventory for newly found dependents. The current direct macro
and shared selector consumers span `packaging`, `zdash`, `zdb`, `zdb_pq`,
`zdb_sl`, `zdbus`, `zdf_arrow`, `zdf_db`, `zdf_pq`, `ze`, `zf`, `zfb`,
`zfix`, `zgrpc`, `zgtk`, `zhttp`, `zi`, `zjrpc`, `zm`, `zmcp`, `zmq_pgm`,
`zpb`, `zpkt`, `zquic`, `zrest`, `zt`, `ztc`, `ztls`, `zu`, `zum`, `zv`
and `zws`. Include transitive dependents through the build graph. Accept
this step when no obsolete consumer remains. Batch dependent compilation
with milestone 4.

### 4. Verify dependent builds, packaging and compile cost

1. Update [zf/README.md](../../../zf/README.md#zfstruct-and-its-format-bindings)
   with the include, both declarations from the goal, registration order,
   facet selection, duplicate rules and field versus active-index lookup.
   Document both `ZfStructRenderWith` forms and the breaking API changes.
   Replace the Drop example and manual list instructions in
   [zfix/README.md](../../../zfix/README.md) with the shared API and
   matcher definition. Add coverage notes to
   [zf/test/README.md](../../../zf/test/README.md) for the inheritance,
   composition and skipped-field tests.
2. Refresh staged headers from the checkout and rebuild all enabled
   dependents incrementally. Run the configured Zu, Zf,
   FIX, telemetry, FlatBuffers and database unit suites as applicable using
   the [repository test workflow](../../../docs/testing.md#build-and-run).
   Build the migrated FIX examples, benchmark, fuzz and interoperability
   targets where enabled. Run the session, load, signing, SBE and transport
   checks plus CBOR and Protobuf generator tests. Exercise both composition
   paths in Zfix and qualified calls in
   [ZtcSchemaTest.cc](../../../ztc/test/ZtcSchemaTest.cc) and
   [ZfbTest.cc](../../../zfb/test/ZfbTest.cc). Check consumers of
   `ZfFieldIndex` for assumptions about its concrete wrapper type.
   Repair affected callers directly. Record unavailable targets as pending
   verification. Stage an install in a temporary prefix and check the
   [standalone header consumer](#public-header) against each include tree
   separately.
3. Collect the measurements below. Accept this milestone after the enabled
   tests, dependent builds and header checks pass, recursive chains disappear from the
   specified paths and any reproducible regression is explained and
   addressed. Record results, compiler version, configuration and pending
   checks in the [phase index](index.md).

For Clang, capture `-ftime-trace -ftime-trace-granularity=0` separately
from timing runs. At each baseline width, request every field by name and
every active index, then exercise descriptor construction separately.
Inspect instantiations attributable to each path. Require no recursive
`ZuType__` selection, no `ZuTypeIndex_` chain for field indices, no
`ZuTypeMap_` recursion for base adaptation and no per-field `ZuType` in
the factory. Unrelated uses elsewhere in a translation unit do not count.

Compare 2 × 8, 2 × 64 and 4 × 64 fields and eight levels adding two fields
each. Separate declaration-only, all-name lookup and factory workloads.
Measure duplicate detection with adaptation held constant, comparing
direct ID bases, the existing uniqueness table and a measurement-only
control with the check omitted. Never ship the unchecked variant.
Compare ordinary consumers before and after the changes on the same host
with the same compiler and flags. After warm-up, alternate five paired
single-job runs and report median compiler user CPU and peak resident
memory. Repeat any apparent regression and investigate reproducible
increases before accepting the change.

*Drafted with EGM*
