# Heap and reference-counted base order

The [C++ rule](../../../docs/cpp.md#base-class-order) requires `ZmHeap`
first, followed by the intrusive reference-counted base, then ordinary bases.
The [storage guide](../../../docs/framework.md#storage-and-lifetime) and
[audit flags](../../../skills/audit/references/code-structure.md#code-structure)
link the same contract. This is declaration order, with no promise about
physical offsets under polymorphic or virtual inheritance.

Repaired `ZfTuple`, `ZfFactory::UDT`, and `ZfFactory::NestedSchema` in
[ZfTuple.hh](../../../zf/src/ZfTuple.hh), plus `Values` and `NestedValues` in
[ZfFactoryData.cc](../../../zf/src/ZfFactoryData.cc). Reviewed constructor
initializers and base teardown; the heap bases are stateless and the reference
count now outlives the other base teardown. Rebuilt the affected library and
all Zf unit programs.

The [base_class_order check](../../../tools/zverify/base-order) follows
visible aliases (including typedefs) and inherited providers through literal
includes. It preserves namespace, nested class, block and conditional-arm
scope. Custom instance methods callable as `ref()` and non-void `deref()`
provide review evidence; static helpers and methods requiring arguments do
not. Unresolved providers can downgrade a proposed order to `needs_review`.
There is no automatic edit because base construction and destruction order
requires human review.

This source checker does not instantiate templates, expand macros, perform
full C++ lookup or prove that custom methods implement reference counting.
Ambiguous specializations and unresolved aliases are left unclassified.
The [fixtures](../../../tools/zverify/test/cpp-test) exercise all four standard
object bases, direct and indirect heaps, combined providers, aliases, includes,
custom methods, virtual bases, namespace and template-parameter shadowing,
specializations, conditional arms, cycles, and suppression directives.

Validation on Linux with the configured Clang debug build:

- `pnpm --dir tools/zverify lint`: passed.
- `pnpm --dir tools/zverify test`: 139 passed, one skip.
- `cmake --build build/clang-debug --target zf-unit-tests -j8`: passed.
- `ctest --test-dir build/clang-debug -L '^zf-unit$' --output-on-failure`:
  passed (15 test programs).
- `scripts/zverify zf/src --json`: no findings or tool errors.
- `git diff --check`: passed.
- Refreshed the local `scripts/zverify` installation from cached dependencies.

Windows execution and other compiler configurations were not exercised.
