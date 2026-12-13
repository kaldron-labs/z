# UDT vectors and reusable field metadata

* **Author** hrogers-kaldron
* **Date** 2026-12-13

The [final plan](plan.md#mutable-vector-getters) supersedes this brief's
restriction on indexed writes. A mutable vector supports in-place scans,
append and growth. Whole-vector replacement remains available separately.

## Overview

Format adapters use `ZfTuple` and `ZuVArray` as a type-erased intermediate
representation for structured data. Reflected vectors support two operations.

* **Export.** A JSON writer, printer or other consumer reads an immutable
  borrowed view while the source is alive and unchanged.
* **Import.** A CSV or JSON reader builds a vector in scratch storage.
  Once ready, it passes the whole vector to the writable field's setter
  in one call. The destination owns its copy when the call returns.

The [tuple builder](../../../zf/src/ZfTuple.cc#L23-L53) currently creates a
type whenever it registers an enum, flags map or child schema. Separating
registration lets a schema reuse metadata for scalar and vector fields.
`UDTVec` gives readers the same view of native and runtime vectors of
user-defined types (UDTs). The runtime setter deep-copies every child.

The [original hypothesis](hypothesis.md) records the input to the independent
review. Decision 5 below supersedes its vector view type.

## Analysis

### What owns each value?

**Current cleanup path.** [ZuPtr](../../../zu/src/ZuPtr.hh#L83-L110)
calls `delete`. A [runtime tuple](../../../zf/src/ZfTuple.cc#L101-L116)
needs the allocating schema's heap and block size. Its current
[`destroy()`](../../../zf/src/ZfTuple.cc#L158-L201) calls the tuple
destructor. Calling that same function from `~ZfAnyTuple()` would recurse.
The header is also a base of [typed tuples](../../../zf/src/ZfTuple.hh#L119-L166),
whose C++ members already destroy themselves.

| Field or object | Storage | Cleanup |
| --- | --- | --- |
| Native vector or typed tuple vector | Contiguous values such as `ZtArray<MyStruct>` | C++ destroys the values |
| Runtime scalar UDT | Child tuple inline in its parent | Destroy fields in place |
| Runtime `UDTVec` | Fixed-size `ZtArray<ZuPtr<ZfAnyTuple>>` in the parent | Each owner destroys and frees one child through its child schema |
| Runtime root | One block from its schema | `schema.free()` destroys the tuple and returns the block |

**Agreed field destruction.** `~ZfAnyTuple()` calls the schema's field
cleanup operation. `ZfTupleSchema` destroys each runtime field individually.
An inline child runs its own destructor in place. Its storage belongs to
the parent. The cleanup operation must never call the same tuple's destructor
again. For `ZfSchema<T>` the operation does nothing. Normal C++ destruction
of the typed tuple has already destroyed its values by the time the
`ZfAnyTuple` base destructor runs.

**Heap release still needs a design.** Failed construction must unwind only
the initialized fields, once, in reverse order. For a complete heap tuple,
capture the schema and size while the header is live, run the destructor
once, then return the block to its heap. The design must show how `delete`
reaches this path and how typed tuples keep their own
[`ZmHeap` deletion](../../../zm/src/ZmHeap.hh#L383-L420).

### How can both layouts share a view?

Use [`ZuVArray`'s indexed getter](../../../zu/src/ZuVArray.hh#L115-L121)
as an intermediary. It can return the address of a native element or the
pointer held by a runtime owner. This costs an indirect call per element and
avoids building a pointer array on reads. The view borrows its backing object
and captures the length. Reacquire it after mutation. Never return a view into
a destroyed temporary.

**Indexed assignment must fail at compile time for a borrowed read.** A
Clang syntax check accepted `v[0] = 42` after
`auto v = field.get.get<ZfFieldTC::Int32Vec>(row, i)`, even with a const
tuple. The [getter](../../../zf/src/ZfStruct.hh#L758-L764) returns a value
whose type enables assignment. The [const backing array constructor](../../../zu/src/ZuVArray.hh#L77-L104)
leaves the setter null, and [proxy assignment](../../../zu/src/ZuVArray.hh#L211-L232)
calls it unconditionally. Clang rejected the write with `const auto` and
with `ZuVArray<int32_t, false>`. A read-only view type preserves the
restriction when the caller uses plain `auto`. The field setter can read the
same immutable view when replacing a writable field.

The common view carries no element type. A native pointer must address the
declared C++ type. A runtime pointer must address a tuple with the registered
child schema. [`assign()`](../../../zf/src/ZfTuple.cc#L203-L215) silently
skips mismatched schemas. The runtime vector setter must assert that each
pointer is non-null and each child has the registered schema before copying
it. Reserve space once and clone into a temporary array before moving it
into place. This also handles a view of the destination
itself. Replacing a vector with N children temporarily keeps the old values,
N new child blocks, their nested payloads and the new pointer array live.

### Which text operations are available?

Use the element's UDT metadata and the vector prefix, delimiter and suffix
from `ZtVFmt`. A [runtime child](../../../zf/src/ZfTuple.hh#L179-L185)
can print through its schema and has no scanner. A [native scanner](../../../zf/src/ZfStruct.hh#L2424-L2467)
can be a non-null no-op or pass a stack-local value to a callback.
Checking only the function pointer cannot establish support.

The scanner determines support before changing the field. It copies
each value while the callback is active and calls the setter once, with all
values still alive. This preparation costs temporary storage proportional to
the element count. [`VecScan`](../../../zf/src/ZfStruct.hh#L1159-L1205)
accepts a parsed prefix. Splitting on a delimiter alone cannot distinguish
two elements from a single value containing that delimiter.

**Ideal result.** Reading an existing array allocates nothing. Writing a runtime
vector produces an independent copy. Clearing it returns every child block to
its own heap, and the parent's field offsets never change.

## Goals vs. Non-Goals

* **In scope** are immutable getters for all reflected vectors, reusable
  schema metadata, native and runtime reflection,
  typed tuples, element text operations where supported, and migration of
  affected callers, tests and documentation. This is synchronous, in-process
  work with no new threads, timers, network traffic or persistent storage.
* **Out of scope** are computation through reflected views, append, resize,
  individual element writes, compatibility shims, automatic conversion between
  native objects and runtime tuples, a general nested text parser and changes
  to existing wire formats. [FlatBuffers](../../../zfb/src/zflatc.cc#L1205-L1226)
  and [Protobuf](../../../zpb/src/ZpbReflect.hh#L787-L846) already describe
  some collections through `UDT`. Keep those declarations intact.

## Alternatives Weighed

* Appending through reflection would expose partially built fields. Importers
  can append to their own scratch arrays and publish the result once.
  Selective mutation serves neither of the two format workflows.
* Treating the entire collection as one scalar UDT works for some format
  adapters. It leaves a generic reader unable to enumerate children.
* A global metadata registry adds lifetime and lookup costs. The existing
  [schema lists](../../../zf/src/ZfTuple.hh#L175-L201) already allocate
  [separate nodes](../../../zm/src/ZmList.hh#L534-L538).
* Giving every vector heap-owned children loses native contiguity. Borrowing
  children on assignment would tie the destination to the source's lifetime.
* Inferring enum or flags properties from `Info` is unreliable. Its
  [union of pointers](../../../zf/src/ZfStruct.hh#L605-L614) has no tag.

## Key Decisions & Staging for Next Steps

### Agreed requirements

1. `addEnum`, `addFlags` and `addUDT` each register only their own metadata
   and return a pointer stable for the schema's lifetime. `addType` takes
   `ZfVFieldType::Info` by value with a null default.
2. Runtime vector setters deep-copy each child into the owning array.
   `~ZfAnyTuple()` calls the schema. `ZfTupleSchema` destroys the fields
   individually. `ZfSchema<T>` leaves all field destruction to the typed
   tuple. Match every allocation with its heap and size. Vector growth
   preserves field size and offset, and scalar children remain inline.
3. Native vectors retain contiguous elements. Both representations expose
   a borrowed `ZuVArray<const void *, false>`. Use element metadata for supported
   printing and scanning.
4. Callers set `Enum()` or `Flags()` explicitly for scalar and vector
   integer codes. The `UDT` and `UDTVec` codes select `info.udt`.
5. Fix every reflected vector getter to return an immutable borrowed view
   based on `ZuVArray<T, false>`, including getters for writable fields.
   Imports build values in scratch and replace the entire vector once.
   No reflected operation appends or writes individual elements.
6. `addType` uses [`ZmAssert_`](../../../zm/src/ZmAssert.hh#L34-L35)
   in both debug and release builds when callers combine `Enum()` and
   `Flags()`, apply either property to `UDT` or `UDTVec`, or apply either
   property to any other non-integer scalar or vector element type.
   Missing required metadata is also a fatal internal error. Use the same
   assertion when an enum or flags property lacks its map or when `UDT`
   or `UDTVec` lacks its UDT descriptor. The null default remains valid
   for types that need no metadata. The caller selects the union member.
7. Follow [`VecScan`](../../../zf/src/ZfStruct.hh#L1159-L1177) for `UDTVec`.
   If input ends early, replace the field once with the elements already
   parsed into scratch. A valid empty vector clears a scannable field.
   An absent or unsupported element scanner or a missing vector prefix
   leaves the destination unchanged.
8. Use `ZmAssert_` in `addField` if merging field and type properties
   introduces a conflict. In runtime `UDTVec` setters, use `ZmAssert_` for
   a null child or a child whose schema differs from the registered child
   schema. These are fatal internal errors in debug and release builds.
   An empty vector is valid and clears the field.

The proposed argument order keeps `props` second. This example uses the
[`Side` fixture](../../../zf/test/ZfTupleTest.cc#L163-L176).

```cpp
using namespace ZfFieldTC;
ZfTupleSchema schema;
auto side = schema.addEnum(ZfVFieldEnum_<Side::Map>{});
auto props = ZfVFieldProp::Enum();
schema.addField(schema.addType(Int32, props, {.enum_ = side}), "side");
schema.addField(schema.addType(Int32Vec, props, {.enum_ = side}), "sides");
schema.finish();
```

Only registration results have the new stability guarantee. Use type and
field pointers immediately during construction because [array growth](../../../zf/src/ZfTuple.cc#L119-L133)
can move descriptors. Publish field views after `finish()`. Finish the child
schema first, keep it alive through the parent schema's lifetime and free
all tuples before releasing their schemas.

### Proposed implementation milestones

1. **Fix existing vector getters.** Update the [vector view types](../../../zf/src/ZfStruct.hh#L649-L667)
   and their consumers. Verify that all reflected vector types reject indexed
   assignment at compile time, including after copying the view with `auto`.
   Exercise native and tuple reads, scratch imports and whole-vector
   replacement in [ZfVectorTest](../../../zf/test/ZfVectorTest.cc).
   Check construction from mutable scratch because the [mutable array overload](../../../zu/src/ZuVArray.hh#L105-L114)
   installs a setter. An immutable view must select a get-only path.
2. **Register and reuse metadata.** Change [ZfTuple.hh](../../../zf/src/ZfTuple.hh)
   and [ZfTuple.cc](../../../zf/src/ZfTuple.cc) together with callers in
   [ZfTupleTest](../../../zf/test/ZfTupleTest.cc) and
   [ZfStructTest](../../../zf/test/ZfStructTest.cc). Check scalar and vector
   map reuse, growth, inline nesting and sealed schemas. Replace the
   [missing metadata checks](../../../zf/test/ZfTupleTest.cc#L212-L214)
   with isolated tests that expect an abort. Cover invalid properties and
   missing metadata for both scalar and vector types. Include conflicts
   introduced only when `addField` merges properties.
3. **Prove tuple cleanup.** Exercise typed, inline, partial and owned runtime
   lifetimes before enabling vector ownership. Count destructor calls to
   verify that each typed value and each constructed runtime field is
   destroyed exactly once. Extend the existing counting
   heap fixture with separate parent and child heaps. Require balanced blocks
   and bytes per heap and a return to baseline for field buffers.
4. **Deliver `UDTVec` end to end.** Append the code after `DateTimeVec` in
   [ZfStruct.hh](../../../zf/src/ZfStruct.hh), preserving existing numbers.
   Connect element traits, field access, constants, layout and text operations
   to both tuple paths. The generic [vector storage rule](../../../zf/src/ZfStruct.hh#L273-L307)
   cannot derive a concrete value from bare `UDT`. Test native addresses,
   typed copies, nested runtime copies after source release, self-assignment,
   growth, clearing, exact output and scan boundaries in the tuple tests and
   [ZfVectorTest](../../../zf/test/ZfVectorTest.cc). Start scan tests with
   a populated field. Check that truncated input keeps the parsed elements,
   an empty vector clears the field and an unsupported scanner preserves
   the original values even for empty input. Cover element boundaries when
   values contain delimiters. Verify that null and wrong-schema children
   each trigger an abort in isolation. Update the
   [module guide](../../../zf/README.md) and [test guide](../../../zf/test/README.md).

At each handoff, batch changes, run the relevant focused tests incrementally
in the current build, audit against [Z guidance](../../../docs/guidelines.md)
and repair findings. Follow the [build constraints](../../../skills/build-and-test/SKILL.md).
At the final milestone run `make -C zf test`, rebuild enabled dependents and
use Valgrind for the final leak and corruption check. Deploy or roll back
matching headers, libraries and dependents together after live tuples and
borrowed views have been released.
