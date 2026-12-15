# Names, declarations, casts, encapsulation, and obsolete code

## Code structure
- Red Flag: a heap or intrusive reference-counted base follows ordinary bases.
  Follow the [base class order](../../../docs/cpp.md#base-class-order):
  `ZmHeap` first, then the reference-counted base, then other bases, including
  aliases and indirect providers. `base_class_order` reports proven ordering
  violations and marks custom `ref()`/`deref()` providers for review. Check
  constructor and destructor dependencies before reordering.
- Red Flag: long names that violate [style.md's length and abbreviation guidelines](../../../docs/style.md#length-and-abbreviations), including the 28-byte hard upper limit.
  Problem: verbose names obscure meaning and make declarations and uses harder to scan.
  Fix: shorten names using the approved industry-standard abbreviations in the naming guidelines and elide redundant words; avoid ambiguous or obfuscated abbreviations and update all affected declarations and uses.
  Keep an established double-underscore suffix when shortening the stem.
- Red Flag: trailing underscores without a related wrapper or API counterpart, or multi-step functions and variable-argument macros that do not use numbered suffixes, contrary to [style.md's trailing-underscore guidelines](../../../docs/style.md#trailing-underscores).
  Problem: the suffix implies a wrapper or API relationship that does not exist, or obscures the step or argument count.
  Fix: rename declarations and uses per [style.md's trailing-underscore guidelines](../../../docs/style.md#trailing-underscores).
  Preserve established double-underscore suffixes when reviewing other naming changes.
- Amber Flag: a data-member type is too long to preserve tabular member alignment.
  Problem: the member name and initializer no longer align with adjacent declarations, obscuring the composite layout.
  Fix: introduce a concise local `using` alias, then declare the member with that alias; place the alias immediately before the exposed data it supports.
- Red Flag: exposed data members declared after constructors or other member functions.
  Problem: the composite's layout and dependency-facing state are hidden among behavior, making ownership and storage review unreliable.
  Fix: move exposed `struct` data to the beginning of the type, after only required local aliases.
- Red Flag: declarations nested inside templates, that do not depend on template parameters
  Problem: bloats debug info and linker symbol space with template noise
  Fix: move these declarations out of the enclosing template
- Red Flag: invariant function call in a loop conditional
  Problem: inefficient repeated calling of a function that returns an invariant value
  Fix: use a local variable to cache the value before the loop
- Red Flag: repeated string comparisons in a lookup loop or `ZuUnroll`.
  Problem: each key is inefficiently compared with multiple candidates.
  Fix: use the indexed matching pattern in "Compile-time data and matching".
- Red Flag: repeated invariant array operator use, e.g. `if (x[i] == 'y' || x[i] == 'z') ...`
  Problem: inefficient repeated calling of `operator []`, potential memory contention
  Fix: use a local variable to cache the value: `auto c = x[i]; if (c == 'y' || c == 'z') ...`
- Red Flag: a `constexpr` or `static constexpr` data object declared as
  `ZuSpan`/`ZuCSpan`.
  Problem: a span is a non-owning run-time view and discards the literal extent
  that is available at compile time.
  Fix: use `constexpr auto name = "text"_z` so the object is a `ZuString`.
  For a heterogeneous literal collection, use a `constexpr` C-string-pointer
  array and convert each element to a span only at its use boundary.

## Nested data members

- Amber Flag: a nested struct or class breaks tabular member alignment.
  Align the declarator after the inline definition's closing brace with its
  sibling members. Check that declarator columns shift two spaces right at
  each nesting level. [Nested data members](../../../docs/style.md#nested-data-members)

## Multiline declarations

When a function, constructor, or template parameter list wraps, look for
logical groups with each group on its own line. A wrapped template list starts
with `template <` on its own line, indents the groups, and closes `>` after
the last group. Review brace and constructor initializer placement using the
[multiline layout examples](../../../docs/style.md#multiline-layout).

## SFINAE parameter constraints

- `sfinae_default` flags constraint-only type defaults on function templates
  where an explicit type argument bypasses the check. Use the SFINAE alias as
  the type of an unnamed parameter defaulted to zero.
- `sfinae_predicate` flags redundant `decltype(X, int()) = 0` wrappers
  around an existing gate. It also marks recognizable Boolean-only probes
  for review. Check whether participation needs a true predicate or just a
  well-formed expression before changing the gate.
  [SFINAE parameter constraints](../../../docs/cpp.md#sfinae-parameter-constraints)

## Bad casting
- Red Flag: unnecessary casts.
  Problem: casts hide type-system mistakes and make ownership/aliasing harder to audit.
  Fix: rely on existing Z conversions and fix the type boundary.
- Red Flag: casts among char-equivalent pointers.
  Problem: most Z types already convert equivalent primitive element types automatically.
  Fix: remove the cast unless a real representation change is required.
- Amber Flag: `reinterpret_cast` used to initialize or convert span, string or array data
  Problem: probably unnecessary cast, obfuscates code
  Fix: check if direct-construction, implicit conversion or assignment of the type can be used
- Red Flag: casts to CRTP `impl()`/`app()` bases.
  Problem: they obscure name lookup and static dispatch.
  Fix: use `using T::function;` in bases that need constrained function lookup.

## Bad code structure
- Red Flag: accessing private `m_`-prefixed data members via `->` or `.` (other than `this` and other pointers/references to the same containing type)
  Problem: violates encapsulation
  Lambdas can access their enclosing class's private state. An out-of-line nested class also has access to its enclosing class.
  Fix: either provide a narrow accessor member function, or migrate the exposed data members into either a `...Data` base struct or similar
- Red Flag: unnecessary chained-`if` or `switch` mapping between `enum` values and integers
  Problem: inefficiency
  Fix: use `enum` values directly as integers
- Amber Flag: `this->m_...`
  Problem: unnecessary decoration of what should be plain `m_...`
  Fix: delete `this->` unless plain `m_...` is ambiguous, but if `m_...` is in a template base via protected inheritance, prefer `using Base::m_...` once to adorning `m_...` with `this->` at every reference site

## Scope and cleanup
- Red Flag: code that does not align with the goal, these guidelines, or `AGENTS.md`.
  Problem: local changes can erode project architecture and review expectations.
  Fix: realign the change or call out the required exception explicitly.
- Red Flag: dead code or historical compatibility code.
  Problem: unreachable or obsolete executable paths, unused declarations, and
  obsolete compatibility branches increase audit, test, and maintenance burden.
  Fix: delete them unless compatibility is explicitly required. Deliberately
  commented-out code, especially diagnostic `ZiLOG` probes kept for future
  troubleshooting, is not dead code merely because it does not compile or run
  in the current build. Preserve it unless there is specific evidence that it
  is obsolete or its removal is requested.
- Red Flag: short-lived objects holding reference counts to longer-lived owners, either directly or indirectly via callback lambda captures
  Problem: causes reference-count churn in the owner and risks ownership cycles
  Fix: short-lived objects should use raw pointers back to longer-lived owners; owners must teardown carefully to ensure that they cannot be outlived by short-lived objects that they own; owners should not attempt to delete owned objects in their destructors, they should instead assert that no such objects remain
