# Phase 014 repair plan

Proposed following the December 17 implementation review. **Hold acceptance
until a paused reader can no longer purge unread history.** The original
[verification results](verification.md) predate the reproduction below.

This is an addendum to the [implementation plan](plan.md). Preserve the
[storage format](plan.md#saving-and-loading-a-block), tag 9 dictionaries,
direct tags 10 and 11, mixed write policies, the 4,093-byte limit and the
[callback ownership rules](plan.md#read-ownership). Keep dataframe direct
writes raw. Earlier insertion remains an offline operation with exclusive
access. Leave numeric predictors, Parquet support and Zcomp algorithms alone.

| Review finding | Repair | Evidence required |
| --- | --- | --- |
| 1. Purge before first delivery | R1 | Retained head and values before and after reopen |
| 2. Quadratic pin searches | R2 | Linear work and balanced pins on live and replay paths |
| 3. Extra raw copies and decoding | R3 | Copy and allocation counts, stable callback bytes |
| 4. Repeated validation and wrong error offset | R4 | Framing visits and exact error positions |
| 5. Pending save scans | R5 | Lookup and retirement costs under delayed saves |
| API and naming | R6 | One symbol name and one definition of direct storage |
| Scope and verifier accuracy | R7 | Paired checker tests, restored upstream code and fixtures |

## Before editing

Preserve the reviewed working tree, including new files. Record its diff
and the benchmark inputs before changing code. The [phase baseline](baseline-revision.txt)
predates direct series. Use it for scope and verifier comparisons. Use the
reviewed implementation for before and after performance measurements.

Follow the [engineering priorities](../../../docs/guidelines.md),
[audit procedure](../../../skills/audit/SKILL.md) and
[build constraints](../../../skills/build-and-test/SKILL.md). Work on the
owning shard. Keep the existing Clang Debug configuration. At each handoff
review the affected diff, resolve demonstrated violations and run the focused
checks below. Batch incremental builds at R1, R2–R5 and final acceptance.
Defer dependent builds to the last milestone.

## R1. Protect unread history

Add a regression to [ZdfOpenFailureTest.cc](../../../zdf_db/test/ZdfOpenFailureTest.cc)
beside `directWideIndex`. Create 513 distinct 4,093-byte raw values starting
at zero, stop the writer, reopen and call `seek<true>(0, fn)`. Call
`reader->purge()` on the shard before resuming. The review reproduced
`offset() == 0` with both `head()` and `firstOffset()` advancing to 512.
The first retained offset was still 512 after reopen.

In [ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh), `m_blkOffset` starts at
`MaxOffset`. Passing that sentinel to the series purge routine selects
the last block after clamping. Make the reader's purge a no-op while its
block position is unresolved. Route `Reader::Ctrl::purge()` through the
same operation. Keep resolved positions, page rounding, last-block
retention and commit-before-head-update semantics intact. Avoid adding a
second position flag or an asynchronous lookup.

**Handoff.** Demonstrate the failure first. After repair, require head zero,
resume at value zero, verify all 513 values and reopen with the same prefix.
Then purge from the callback in block 512 and require head 512 after reopen.
Cover an unresolved position following a seek, the existing wide-index case
and a rejected metadata update. Run the Zdf unit and integration suites.

## R2. Make pin collection linear

[DeliveryPins](../../../zdf_db/src/ZdfDBBlk.hh) scans all accumulated rows on
each miss in `add` and `merge`. For 65,536 distinct live rows this permits
2,147,450,880 pointer comparisons. This is a calculated cost. Measure
actual work separately.

- In [ZdfRead.hh](../../../zdf_db/src/ZdfDBRead.hh) and
  [ZdfRead.cc](../../../zdf_db/src/ZdfDBRead.cc), bind each selected direct
  series to its pin owner once per selection. Repeated selections may
  have distinct buffers. Fill every destination while collecting pins
  once per contributing series.
  Use one ordered run of pins per distinct direct series. For live appends
  compare with that series' last pinned row. Interleaving columns must
  never force a search through other series. Skip null payloads.
- For finite reads and replay, preserve ordered collection in each reader.
  Transfer whole runs to the join and then the receiving batch. For a
  repeated selection, share the component read and copy only the completed
  span descriptors to distinct destinations. Preserve prefix nulls and
  the capacity of the shortest buffer. Retain the existing simple path for
  selections with no direct series.
- Keep cursor, notification and subscriber pins independent. Transfer
  ownership without an unpinned interval. Clear moved-from array shadows.
  Preserve active pins through nested callbacks and pending pins across
  pause. Discard on seek, stop, cancellation and failure. Check for aborted
  rows at the point of use after a wait or reentrant call. Never unpin an
  aborted row. Remove duplicate scans within a single uninterrupted handoff.

**Handoff.** Extend [ZdfFloatTest.cc](../../../zdf_db/test/ZdfFloatTest.cc)
and [ZdfTest.cc](../../../zdf_db/test/ZdfTest.cc) with interleaved direct
columns, repeated selections, unequal capacities and one value per block.
Exercise replay, live flush, nested append, pause, seek, stop and failed
reads. Count one pin per distinct backing row per delivery owner and zero
remaining delivery pins after release. Doubling distinct blocks at fixed
column count must give linear growth in row comparisons.

## R3. Write raw payloads directly into the block

In [Zdf.cc](../../../zdf_db/src/ZdfDBTable.cc), preserve one getter evaluation per
field. Validate and stage the bytes before another getter can reuse its
scratch and before committing any symbol. For synchronous writes reuse
writer-owned staging capacity across tuples. Finish binding the appended
spans before releasing the writer for nested appends. Each asynchronous
insert must retain its own inputs through the last use.

In [ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh),
[ZdfSeries.cc](../../../zdf_db/src/ZdfDBColumn.cc) and
[ZdfBytes.hh](../../../zdf_db/src/ZdfDBBytes.hh), separate choosing the tag and
payload from writing the prefix. For raw input, nulls and raw fallback,
pass the selected span directly to the encoder. Check available space
before changing the position or count. Write the prefix and copy the
payload once into the chosen block. Retry placement after rollover with
the same selection. Keep compression scratch alive through placement and
compress at most once. Offline edits still need an owned frame before
an asynchronous wait. Copy existing framed entries byte for byte.

Capture the actual appended payload span and backing row on successful
placement. Replace the decode in `Writer__::written` and the full writer
dispatch in `bindDirect` with the bound direct field positions. Keep the
notification pin through all subscribers. Skip notification bookkeeping
when nobody follows. Cover tail insertion as well as ordinary append.

**Handoff.** Require one payload copy for standalone raw writes and two
for staged dataframe raw writes, including rollover. Require no full-block
framing temporary on the raw append path, no per-field allocation after
staging capacity stabilizes and no decode of a just-written prefix.
Test shared getter scratch, embedded zeros, nulls, an oversize last field,
fallback, codec failure, rollover and nested delivery. Check unchanged
offsets and dictionary budgets after rejection.

## R4. Validate once at the storage boundary

Keep the complete count, used-length, tag, prefix, payload and trailing-byte
checks for stored blocks, including resumed tails. Change the shared framing
walk in [ZdfBytes.hh](../../../zdf_db/src/ZdfDBBytes.hh) to retain the first
failing entry index and the requested cursor position. In `Reader::loaded`,
report the block's first logical offset plus the failing index. For trailing
bytes report the end of the declared range. The requested offset may be
elsewhere in the block.

Reuse the checked cursor for seeking and delivery. Skip the preliminary
full scan for active and pending rows produced by the local writer.
Keep the checked path for storage loads, including late completions that
change backing. Extend a cursor only on the same buffer. Avoid a permanent
validation cache. Retain signed codec result checks, output bounds, plugin
kind checks and failure before mutation. Remove repeated checks of tag and
length already guaranteed by the internal producer or checked decoder.
Keep public input validation and skip historical codecs by stored length.

**Handoff.** In [ZdfCompressTest.cc](../../../zdf_db/test/ZdfCompressTest.cc)
and the failure tests, corrupt a later entry while requesting an earlier
one and verify the reported series and offending offset. Exercise unknown
tags, truncated entries, zero-length encoded payloads, trailing bytes,
missing historical plugins and a resumed tail. Count framing visits on
fresh reads of the first and last entries of a 1,365-null block. Require
one full validation pass per stored load, zero preliminary scans of locally
produced rows and no second walk over the skipped prefix.

## R5. Index pending saves by block number

Replace the scans in `pendingBlk` and `dropPending` in
[ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh) with a shard-local index
keyed by absolute `BlkOffset`. Keep a single pending row inline. On the
first overlap, move the entry into a lazily allocated index and reuse
that index for the remaining writer session. Use the existing
[local hash table](../../../zm/src/ZmLHash.hh) pattern in
[ZdfStore.hh](../../../zdf_db/src/ZdfDBStore.hh) with a named heap. Keep
one entry per outstanding block and confine storage to direct writers.
Use the existing save callback's strong row reference to cover the indexed
row's lifetime. Remove the entry before releasing that reference on every
completion path. Preserve the shared save count and stop semantics.

Publish before starting a save that may complete inline. Look up the active
tail, then pending saves, then storage. Recheck late completions. Preserve
the header and payload until both commits complete, including out-of-order
completion across blocks. A failed save must reach affected readers and
the writer without exposing stale storage. Release the index at writer
teardown and measure the cost of the common single-save case.

**Handoff.** Use the existing save-failure fixture to delay several saves,
read them in reverse order and complete them in mixed order. Force header
and payload errors separately. Verify no stale reads, missing completions,
retained entries or extra pins after stop. Compare lookup and removal work
at increasing queue depths. Require amortized constant work per operation
and check the single-save case for allocation or latency regressions.

## R6. Align the API names

This proposal revises the earlier decision to retain `StringSeries`.
Rename the dictionary handle to `SymSeries`. Keep `openSymSeries`,
`openStrSeries` and `openByteSeries` paired with `SymSeries`, `StrSeries`
and `ByteSeries`. Preserve the reflected `String` and `Bytes` types,
stored tags, catalog checks and callback signatures. Add no legacy alias.

Update [ZdfString.hh](../../../zdf_db/src/ZdfDBString.hh), its implementation,
friends, heap names, store dispatch, mappings, read and write alternatives,
tests, installed consumer, examples and active guides. Retain the existing
header path to avoid a second include migration. Define direct storage
once in the series traits and derive the reader, writer, series and store
decisions from it. Ensure the symbol and time wrappers classify correctly.

**Handoff.** Search active sources and documentation for the obsolete type
and opener. Compile all three openers through installed headers. Reopen
existing tag 9 data and mixed direct history. Verify that only standalone
direct openers accept compression and ordered lookup stays unavailable
for direct series.

## R7. Repair verifier attribution and isolate dependency changes

Keep checker changes and dependency cleanup separately reviewable from
the Zdf implementation. Follow the [Node.js guide](../../../docs/node.md)
and the [dependency audit](dependency-audit.md).

### Confirmed multiplexer false positive

1. Extend [cpp-test](../../../tools/zverify/test/cpp-test) with an automatic
   array initialized by same-type `ZiMultiplex{params}` prvalues beside
   a genuine `ZiMultiplex{params}.allocator()` temporary. Include the
   equivalent braced initialization. Confirm the old rule misreports the
   first form and assert exact rule IDs, lines and columns for the real
   violation. Keep the reduced C++ compile check with deleted copy and move.
2. In [syntax-rules](../../../tools/zverify/syntax-rules), correct
   `multiplexer_lifetime` at the compound literal expression. Use the
   enclosing initializer, destination element type and storage duration
   to recognize direct construction of a workload-owned array element.
   A temporary used inside a larger expression remains a temporary.
   Retain checks for static and thread storage, static owners, and
   allocator-only multiplexers. Cover aliases and a temporary nested
   inside an initializer. Avoid filename exceptions and suppressions.
3. Restore the two original array initializers in
   [ZdbSagaTest.cc](../../../zdb/test/ZdbSagaTest.cc). Keep legitimate
   heap IDs and declaration repairs. Require all ten spurious reports
   to disappear on the original syntax and every genuine control to
   remain flagged.

### Vendored Snappy

[Phase 018](../018_parquet_zcomp/index.md) supersedes this part of R7.
ZdfPq now uses the Zcomp plugins and the private import has been removed.

Restore the [upstream subset](../012_csnappy/index.md) from the phase
baseline, including guards, identifiers and formatting. Restore the two
Parquet call sites and remove the local style-change comment in CMake.
Preserve the ZdfPq tests for unsupported fields and the upstream license.

Reproduce the four [baseline findings](baseline-zverify.json) and check
the full vendor directory for further reports. Distinguish an accurate
spelling check from applying a Z-owned style rule to imported code.
Use paired fixtures with identical declarations in an upstream source
and a Z-owned header. Verify actual ownership against the recorded import.
For confirmed attribution errors, make one ownership decision in the
[verifier context](../../../tools/zverify/context) before reporting a
Z-specific style finding or generating its edit. Use the existing source
digest with the checkout-relative path and recorded upstream revision to
identify the exact imported snapshots. Keep provenance beside the import.
An absent entry or changed digest must receive normal checks. Limit the
distinction to the demonstrated naming, guard and layout rules. Keep
includes, parser diagnostics and other checks visible.

Exercise [source-test](../../../tools/zverify/test/source-test) and
[cpp-test](../../../tools/zverify/test/cpp-test) through direct paths,
module and change selection, and `--apply` on fixtures. Check that a
verified import remains byte-identical, a local edit restores scrutiny
and a neighboring Z wrapper still reports each real violation.
Avoid hard-coded identifier exceptions, directory-wide skips and vendor
source suppressions. If a report survives as a genuine violation, resolve
it explicitly before acceptance.

**Handoff.** Run `pnpm --dir tools/zverify lint` and
`pnpm --dir tools/zverify test`. Check the restored files with the
repaired verifier. Compare the imported sources with the phase baseline.
Keep the tested const-span shadow repair in ZtArray. Keep genuine Zdb,
ZdbSL and Zcomp documentation fixes separate. Preserve unrelated work.

## Final acceptance

- Repeat the [phase verification matrix](plan.md#verification-plan) with
  incremental builds. Run Zdf and ZdfPq unit and integration tests, the four
  examples, SQLite restart scenarios, Zcomp suites, the ZtArray regression
  and the installed CMake and pkg-config consumers with and without plugins.
  Run affected Zdb and ZdbSL suites where configured. Record unavailable
  suites and compile the affected translation units separately.
- Compare [storage results](storage.md) and serialized bytes for all four
  policies. Measure short, null and maximum-size raw values, compressed
  fallback, wide frames, large batches and delayed saves before and after.
  Use identical inputs and shard settings. Record operation counts and
  repeated latency samples separately. Keep counters in tests. Investigate
  regressions on numeric-only, symbol and single-block workloads.
- Repeat Memcheck on the four programs in [verification.md](verification.md).
  Require zero invalid accesses and zero lost allocations. Check delivery
  pins independently of writer and cursor pins.
- Run the following from the repository root. Compare file coverage,
  findings, errors and parser diagnostics with the phase reports. Require
  zero unresolved findings and verifier errors. Verify new files are
  included. Record the reproductions, measurements and remaining coverage
  gaps in the phase archive before marking the repairs complete.

```sh
base=$(cat arc/zdf/014_bytes/baseline-revision.txt)
scripts/zverify --json --change "$base"
scripts/zverify --json zdf zdf_pq zcomp zdb zdb_sl \
  zt/src/ZtArray.hh zt/test/ZtArrayTest.cc packaging/tests/storage/df.cc \
  docs/framework.md docs/z_stl_boost_folly_bde_rust.md
scripts/zverify arc/zdf/014_bytes/repair.md arc/zdf/014_bytes/index.md
git diff --check
```
