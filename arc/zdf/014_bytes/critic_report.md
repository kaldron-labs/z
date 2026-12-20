# Phase 014 · Design, structure and style

Stage 7 reviewed [the feature specification](plan.md) through line 538.
Three independent reviewers used the linked baseline. The notes below
distinguish their findings from checks against the rest of the plan.

## Design

### D1 · Major · Validated bytes must survive append and notification

[Block capacity and append order](plan.md#block-capacity-and-append-order)
says to “check every direct field” before committing. The next getter can
invalidate a temporary and a notification can trigger a nested write.
Require one evaluation for native and runtime objects, including bytes-only
schemas. Test two getters sharing scratch and a recursive append.
[Step 3](plan.md#3-bind-direct-fields-to-dataframe-tuples) already specifies
staging. The feature section needs the observable guarantee.

### D2 · Major · Active readers need a valid backing after tail resume

[Tail resume and offline edits](plan.md#tail-resume-and-offline-edits)
allows a separate working buffer. [Reader::drain](../../../zdf_db/src/ZdfDBColumn.hh#L2044)
can extend the previous decoder using a pointer into that new allocation.
Specify how a paused reader resumes at its next offset through append and
rollover while its earlier results retain the old backing.

### D3 · Major · Retained index size and address range

[Compatibility and resource limits](plan.md#compatibility-and-resource-limits)
addresses result batches. Maximum-size values require one block each even
when compressed. The [index](../../../zdf_db/src/ZdfDBColumn.hh#L410) keeps
512-entry pages. Its current unsigned count and page mask warrant checking
against 64-bit block numbers. Bound or widen the operations. Document
resident memory and index scan work. Seed a high retained head to test
the boundary without allocating billions of blocks.

### D4 · Major · Explain the single-plugin trade-off

[Alternatives Considered](plan.md#compression) says “callers only need to
request compression.” Explain what one codec per shard saves and why a
change of codec requires rewriting retained data. The reviewer also
questioned author attribution. See S1 for adjudication.

## Structure

### S1 · Major raised · Attribution evidence

The reviewer questioned “Rejected by author” in
[Alternatives Considered](plan.md#alternatives-considered) because no
external issue or discussion accompanies those decisions. All 23 links,
headings, tables and fences passed inspection.

**Disposition** · No change required for attribution. The feature standard's
source requirement concerns decisions attributed to a maintainer. The
plan explicitly attributes these to the author, as the drafting workflow
requires, and connects them to numbered decisions. D4's rationale issue
remains independent of this distinction.

## Style

- **F1 · Major · CALIBRATE.** In [Compatibility and resource limits](plan.md#compatibility-and-resource-limits),
  “Holding one nonempty span” implies a span owns storage. Specify that the
  result retains backing and when the caller must release it before shutdown.
- **F2 · Major.** [Open without the plugin](plan.md#open-without-the-plugin)
  begins with a raw-only store and then opens compressed history. Use a
  mixed store reopened with an empty plugin path.
- **F3 · Nit · CALIBRATE.** [Goals](plan.md#goals) says “Preserve the
  4,094-byte value limit.” The block capacity exists today. The proposed
  two-byte prefix establishes the new value limit.
- **F4 · Nit.** In [Frame reads and writes](plan.md#frame-reads-and-writes),
  distinguish the series representation from the block's compression name.
  Describe Q2 as dictionary encoding of labels.
- **F5 · Nit · RELOCATE.** Move the checksum caveat in
  [Saving and loading a block](plan.md#saving-and-loading-a-block) to plugin
  selection and tell operators to check the chosen format's coverage.
