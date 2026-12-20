# Phase 014 · Intermediate zoom out

Stage 8 checked the full [plan](plan.md) against the
[initial review](zoom_out_report.md), [comprehension review](comprehension_report.md)
and [critique](critic_report.md). The plan was unchanged between stages.

### M1 · Major · Keep standalone spans valid through callback return

[Read ownership](plan.md#read-ownership) promises callback-scoped borrowing.
[Step 3](plan.md#3-bind-direct-fields-to-dataframe-tuples) says “Deliver
direct standalone values through their typed series callbacks.”
[Reader stop and reposition](../../../zdf_db/src/ZdfDBColumn.hh#L1847) can
unpin the source while the callback is still executing. Retain the backing
across the call. Test stop and seek inside the callback before examining a
decoded span. The dataframe delivery guard does not cover standalone readers.

### M2 · Major · Use one rule for active readers, pending loads and results

[Tail resume and offline edits](plan.md#tail-resume-and-offline-edits)
allows a separate working buffer. Z1, I1 and D2 require a shared invariant.
A decoder's start and end must refer to the same backing, and an outstanding
result's bytes must stay unchanged. Check [Reader::loaded](../../../zdf_db/src/ZdfDBColumn.hh#L1944)
as well as [Reader::drain](../../../zdf_db/src/ZdfDBColumn.hh#L2044). A load can
finish after the writer changed the tail. Reuse reload and logical seek on
a change of backing.

### M3 · Major · Preserve absolute page addresses across purge

[Compatibility and resource limits](plan.md#compatibility-and-resource-limits)
covers retained batches. D3 stands. The unsigned complement of
[IndexBlkMask](../../../zdf_db/src/ZdfDBColumn.hh#L410) drops high bits in
page operations even with few retained blocks. Preserve full-width addresses
in append, index load and purge. Address narrowing in the retained count
separately. Keep the current index structure.

### M4 · Nit · Reuse existing insertion state

[Offline insertion](plan.md#offline-insertion) and step 2 can reuse
[DFWriter::Insert::apply](../../../zdf_db/src/ZdfDBTable.cc#L809) for the gap,
implicit null handling and edit lifetime. Encode up to three ordinary
splice outputs before moving successors if adopting I3. Stream arbitrarily
long prefixes to keep memory bounded.

### Disposition of other proposals

Step 3 already addresses D1. State the input lifetime guarantee once at the
feature level. For D4, link the migration instructions and explain why the
single plugin limits coexistence. These clarifications need no new plugin
registry, snapshot mechanism or dictionary owner.
