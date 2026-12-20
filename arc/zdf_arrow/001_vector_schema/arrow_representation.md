# Which batch representation should ZdfArrow keep?

**Adopted in the [technical plan](plan.md#arrow-reads-and-writes).**
Make `ZfVArray` and `ZfVBatch` the native
columns and batches that ZdfArrow produces and consumes for owned bulk
operations. Keep the ability to inspect a borrowed Arrow buffer without
materializing those columns. Keep Arrow encoding details in ZdfArrow.

The original plan considered replacing the internal representations of
both modules together. The [revised alternatives](plan.md#alternatives-considered)
separate those decisions. Zdf still needs its block codecs regardless of
which object ZdfArrow hands to its application.

## What the current path costs

* [Import](../../../zdf_arrow/src/ZdfArrowConvert.cc#L262) already normalizes
  nulls, unpacks Booleans and converts numeric values. A converted column
  has writable storage just before `dst.view()` exposes a const byte
  buffer. Likewise [decompression](../../../zdf_arrow/src/ZdfArrowIPC.cc#L112)
  already produces an allocation. When the result matches the native
  type, give that allocation to the column at creation. Preserve the
  alignment, access and owner information then. A later adapter sees
  only [read-only bytes](../../../zdf_arrow/src/ZdfArrow.hh#L85). A second
  value copy is avoidable, and a reference count alone cannot authorize
  a mutable view.
* [Export](../../../zdf_arrow/src/ZdfArrowStream.cc#L293) checks a
  `RecordBatch`, walks its columns, builds dictionary and record frames
  and submits them. A bound encoder can take a Zf column and a row count
  directly. Constructing another array of column descriptors adds work
  even if every value buffer is shared. The [IPC body builder](../../../zdf_arrow/src/ZdfArrowIPC.cc#L128)
  still copies or compresses bytes. Removing the intermediate batch
  does not remove those costs.
* [Raw aligned input](../../../zdf_arrow/src/ZdfArrowIPC.cc#L119) with a
  compatible layout can be borrowed. A callback examining one value in
  a million-row Float64 column needs no allocation for the values today.
  Requiring an owned mutable column for a read-only borrow could copy
  8,000,000 bytes. [Mapped files](../../../zdf_arrow/src/ZdfArrowFile.cc#L180)
  and [transport retirement](../../../zdf_arrow/src/ZdfArrowStream.cc#L60)
  also have lifetime constraints. A reference to a mapping can keep
  storage alive without making it writable. A retired receive region
  can be reused.

## Three choices

| Choice | Cost on the owned path | Cost on the borrowed path |
| --- | --- | --- |
| Keep the original two-way adapter proposal | Can share compatible buffers, but constructs both sets of descriptors and must preserve access information across conversion. | Preserves existing borrowed inspection, slicing and selective copying. |
| Use Zf for every decoded column | One native representation. Each column still needs its reference and backing owner. | Forces materialization for raw input that cannot supply owned typed storage, even for immediate inspection. |
| **Adopted** — Use Zf for owned bulk operations and retain a borrowed Arrow view | Direct typed decode and encode. The implementation must share validation and binding between the two access modes. | Preserves borrowing. A consumer requesting owned columns pays for the selected data that needs copying. |

The third option earns its extra path only if both modes share the
column loops. Implement the distinction at the point that chooses the
destination. Avoid decoding to one complete batch before requesting
the other. In particular, the owned path should never call
[`record()`](../../../zdf_arrow/src/ZdfArrowDictionary.cc#L79) to build a
`RecordBatch` just to walk it again.

## What stays in ZdfArrow

* Bind the [wire layout](../../../zdf_arrow/src/ZdfArrowWire.cc#L144) to
  native span tags once by ordinal. Keep logical types, original names
  (including duplicates), units, dictionary IDs, ordering and updates
  with the Arrow binding. Report `FieldMeta::indexType` at schema delivery.
  Use the opening spans to determine the writer's physical index types.
  At open [copy field descriptions and metadata](plan.md#column-metadata-lifetime)
  into the writer. The opening layout can then be released.
* For [dictionary updates](plan.md#arrow-dictionary-updates), the writer
  tracks counts and emits deltas or explicit whole-dictionary stream
  resets. Resets are confined to Arrow IPC. [Zdf symbol dictionaries](plan.md#dictionary-indices-across-formats)
  retain all assigned codes. The Arrow writer releases the labels with
  the input. Readers hash the wire ID at binding and on dictionary
  messages. Each encoded column reads its bound slot directly. Append
  new label bytes in owned `ZtArray` blocks
  using offsets. Create `ZuCSpan` descriptors only for publication. Share
  earlier payloads across deltas and preserve each retained view's length.
* Keep borrowing, slices, offsets, validity bitmaps and dictionary
  emission local to IPC. Count bitmap nulls during conversion. Only
  count bits separately when a raw column needs no value loop.
  For native data use the established Zf owner
  contract. Record [capacity in elements](plan.md#column-capacity-and-published-length)
  when adopting storage. Only published elements can supply batch rows.
  Text and byte payloads follow the [callback rule](plan.md#retaining-borrowed-payloads).
  `retain` cannot turn an unowned fixed-width input into an owned one.
* Preserve the useful behavior of [`RecordBatch::own()`](../../../zdf_arrow/src/ZdfArrow.cc#L441).
  It copies overlapping borrowed byte ranges once. Expose shared backing
  only to readers. Give independent writable destinations disjoint storage.
  Retain inputs through writer settlement and reject incompatible layouts
  before writing any frame.

## What would change the recommendation?

For the current x86-64 Clang debug headers at `190bb7f65`, a compile-only
`sizeof` check gave the following lower bounds for 16 columns.

| Existing types | Descriptor bytes |
| --- | ---: |
| `RecordBatch` plus 16 inline `Array` entries | 40 + 16 × 80 = 1,320 |
| `ZfVBatch` plus 16 references and 16 `ZfVArray` objects | 48 + 16 × (8 + 56) = 1,072 |

These exclude value storage, allocator overhead and context metadata. The capacity decision adds one `uint64_t` per
column, or 128 bytes of fields across 16 columns. Measure the resulting
layout after implementation. Zf uses separately referenced columns. Fresh allocation
and reference traffic on every small batch could outweigh the descriptor
savings. Reuse bindings and writable destinations where possible.

Exercise direct Zf input and output at 2 and 16 columns,
32 and 65,536 rows. Use aligned raw integers, nullable doubles, packed
Booleans and compressed data. Include a borrowed callback that discards
most rows and a retained slice. Count allocations, copied value bytes,
descriptor construction, peak pinned bytes and type selections through
delivery and settlement. Require no extra value copy for a
compatible owned conversion, no second column list on direct export,
and no added materialization for the borrowed callback. If descriptor
allocation dominates small batches, check reuse before adding another
representation.

The existing Clang debug [batch tests](../../../zdf_arrow/test/ZdfArrowBatchTest.cc#L44)
and [integration tests](../../../zdf_arrow/itest/README.md) passed with
119 unit and 37 integration checks. They exercise the current borrowing,
retention and release behavior.
