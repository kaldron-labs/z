# Array heap identification

The [array_heap_id check](../../../tools/zverify/syntax-rules) flags
one-argument `ZtArray<T>` storage declarations and type aliases. It follows
the storage argument of `ZtBuiltin` and handles nested element types. It
leaves explicit policy types alone because they may supply a heap ID.

The [regression fixture](../../../tools/zverify/test/cpp-test) includes
both original factory members, a pointer element, a nested template, tagged
storage, borrowed views, a foreign type and a size query. The check caught
the unnamed factory arrays and XML fallback storage in the
[Zf source review](../../zf/032_source_verification/index.md).

Lint passed. Vitest reported 135 passes and one skip.
