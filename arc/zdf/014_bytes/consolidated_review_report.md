# Phase 014 · Consolidated review

**Revise before implementation.** The [plan](plan.md) keeps codec-specific
logic in Zcomp. The main unresolved design problem is the lifetime of bytes
when a reader and a resumed writer use different buffers. The current
build also cannot run the planned checks. Neither finding requires a new
compression API.

Reviewed 2026-12-17 against checkout `4f7cadd95` and the 23 linked workspace
files. Ten fresh-context reviewers completed five stages. The comprehension
reviewer saw only the plan. Feature scope was lines 1–538. Implementation
scope was lines 539–843. No plan edits were applied.

## 🔴 Blocker

### 01 · Restore the verification path before the first handoff

[Verification plan](plan.md#verification-plan) requires “the configured
Clang debug build.” Both suite selectors in that tree currently contain
only `zcomp`. The generated graph lacks the four suite targets. This is
a local setup blocker. No production failure was observed.

1. Use [zconfig](../../../docs/zconfig.md) to extend both
   `--test-modules` and `--integration-modules` in the existing tree.
   Retain `zcomp`, add `zdf` and `zdf_pq`, and preserve the current compiler,
   flags and example selection.
2. Confirm all four planned targets and labels exist. At review time
   `ctest --test-dir build/clang-debug -N -L '^zdf(_pq)?-(unit|integration)$'`
   listed **0 tests**. Check each required label separately so one registered
   suite cannot mask another missing one.
3. Require `--no-tests=error --output-on-failure` on the actual runs.
   Build and run the Zdf suites first and include ZdfPq at the final handoff.

## 🟡 Major

### 02 · Protect both retained bytes and the live cursor

[Read ownership](plan.md#read-ownership) allows borrowing the original
block. [Tail resume and offline edits](plan.md#tail-resume-and-offline-edits)
says “Use a separate working buffer”. Both rules can hold only if a
retained result keeps the bytes it observed, and the live decoder uses
the current backing. [Saving the tail](../../../zdf_db/src/ZdfDBColumn.hh#L1529)
can update a mutable Zdb record. A reference alone cannot freeze its contents.

- Give the mutable tail stable raw storage independent of the persistence
  record. Immutable raw blocks can still be borrowed directly.
- Check backing identity when [a load completes](../../../zdf_db/src/ZdfDBColumn.hh#L1944)
  and when [the decoder extends](../../../zdf_db/src/ZdfDBColumn.hh#L2044).
  Rebind and seek to the next logical offset if the backing changed.
- Retain a raw result while a compressing writer resumes, appends, rolls
  over and stops. Repeat with a paused reader and a delayed load. Old
  bytes must remain unchanged and the follower must deliver each new
  offset once.

### 03 · Close the standalone and mixed-read lifetime gaps

[Step 2](plan.md#2-deliver-standalone-direct-series-with-optional-compression)
exposes direct series aliases. [Frame reads and writes](plan.md#frame-reads-and-writes)
says “Preserve the existing dictionary lifetime rule”. Document the following
for each public read path.

| Path | Required behavior and check |
| --- | --- |
| Direct callback | Retain its source until callback return. Inside the callback, stop or seek before inspecting the span. |
| Direct bulk read | Keep `ReadRange` alive. Copying a span alone adds no ownership. Specify where the final owner may be released and how it relates to store shutdown. |
| Mixed bulk read | Retain the range for direct bytes and the frame or series for [dictionary bytes](../../../zdf_db/README.md#reading-rows-and-columns). Test both lifetimes. |
| Generic adapters | Exclude [readVec](../../../zdf_db/src/ZdfDBColumn.hh#L726) for direct spans unless it returns an owner. Verify this and unavailable numeric searches at compile time. |

### 04 · Protect absolute block addresses and account for the index

[Compatibility and resource limits](plan.md#compatibility-and-resource-limits)
says “Bound memory by reading in batches”. This bounds result storage only.
At 4,094 bytes per value, one million values need one million index entries,
about 24 MB before page and container overhead. Compression preserves that
count. Opening the series scans all retained entries.

[The page mask](../../../zdf_db/src/ZdfDBColumn.hh#L413) is unsigned. On a
32-bit `unsigned`, the complemented mask clears the high bits of a
64-bit block number. Use full-width page arithmetic in append, load and
purge. Widen or explicitly bound [the retained count](../../../zdf_db/src/ZdfDBColumn.hh#L535)
separately. Test a tiny retained window straddling block 2³².

### 05 · Make prefix insertion and failure ordering explicit

[Offline insertion](plan.md#offline-insertion) and the
[step 2 packing formula](plan.md#2-deliver-standalone-direct-series-with-optional-compression)
leave `G` implicit. Reuse [the current calculation](../../../zdf_db/src/ZdfDBTable.cc#L809).
For an insertion at rank 6 before old start 10, the first old value moves
to 11. A present value at 6 makes 6 the new start, with four stored nulls
at 7–10. A null insertion keeps that whole prefix implicit and moves the
start to 11. Test both after reopening.

Keep one owned input per field through async completion. For an ordinary
splice, prepare at most three outputs before moving successors so a codec
failure leaves them in place. Stream long prefixes to keep memory bounded.

### 06 · Keep plugin loading on the owning shard

[Store configuration and codec lifetime](plan.md#store-configuration-and-codec-lifetime)
requires shard-local instances. [Step 2](plan.md#2-deliver-standalone-direct-series-with-optional-compression)
says “Check each stored name during the scan.” [SQLite select](../../../zdb_sl/src/ZdbSL.cc#L2076)
delivers on its worker through [Zdb](../../../zdb/src/Zdb.hh#L2423).
Keep one owned canonical name in scan state across all pages, ignoring
raw entries and rejecting a second distinct name. On the shard in
[openEnd](../../../zdf_db/src/ZdfDBStore.hh#L308), acquire or reuse the codec
and compare before publishing the handle. Test a cold read-only reopen
with separate workers and a compressed header beyond the first scan page.

### 07 · Separate symbol operations from span types

[Step 3](plan.md#3-bind-direct-fields-to-dataframe-tuples) says “Reserve
label slots only for symbol codecs.” [Writer startup](../../../zdf_db/src/ZdfDBTable.cc#L358)
and [insert dispatch](../../../zdf_db/src/ZdfDBTable.cc#L824) currently select code
operations by `ZuCSpan`. Direct text has that same type. Dispatch
`writeCode` and `insertCode` by concrete symbol writer. Direct writers use
`write` and `insertAt`. Exclude both span types from numeric neighbor
instantiation, including [the insertion check](../../../zdf_db/src/ZdfDBTable.cc#L777).
Exercise text, symbols and bytes together on both write paths.

### 08 · Decide projection compatibility separately from catalog identity

[Frame reads and writes](plan.md#frame-reads-and-writes) says “Check the
logical value type”. [DataFrame::Mapping](../../../zdf_db/src/ZdfDBTable.cc#L262) currently
uses the same [codec comparison](../../../zdf_db/src/ZdfDBTable.cc#L196) as a catalog
open. Specify whether a projection lacking key metadata may read a symbol
as a string. The stated logical binding rule supports allowing this while
keeping strict representation checks for catalog opens. Test both cases
and rejection of a binary destination for text.

### 09 · Define a reproducible storage comparison

[Verification plan](plan.md#verification-plan) asks to “Report index and
backend overhead separately.” The [phase 011 fixture](../../../zdf_db/test/ZdfOpenFailureTest.cc#L53)
decodes integer payloads and measures nested FlatBuffers only. Add direct
header accounting and sum used payload bytes by series and block. Report
serialized header size separately. Define a fresh-store backend measurement
or explicitly exclude it as phase 011 did. Keep the raw reference at
49,152 bytes across 13 blocks and require the same boundaries across codecs.

### 10 · Make the feature contract match the implementation steps

[Block capacity and append order](plan.md#block-capacity-and-append-order)
requires validation before append. [Step 3](plan.md#3-bind-direct-fields-to-dataframe-tuples)
already requires fetching each value once. State that the same validated
bytes reach persistence and live notification. Exercise two getters sharing
scratch, a bytes-only native tuple and a recursive append.

### 11 · Clarify plugin configuration and migration

[Open without the plugin](plan.md#open-without-the-plugin) starts with
“a raw-only store” and later requires a compressed block. Seed both
representations before restarting with an empty plugin path. In
[Q13](plan.md#compression), explain how one codec per shard simplifies
ownership but prevents concurrent decoding of different kinds. Link
[the existing migration procedure](plan.md#compatibility-and-resource-limits).
Keep the author decisions. The attribution rule applies to claims about
maintainers.

For the [verification matrix](plan.md#verification-plan), limit “Any valid
value” with no plugin to new or fully raw series. A compressed retained
block still requires a matching plugin even with writes set to raw.

## 🟢 Nit

### 12 · Tighten vocabulary and verification instructions

Distinguish series type, dictionary encoding and block compression. Call
4,094 bytes the new direct value limit derived from the existing block
capacity. Move the checksum caveat to plugin selection. Link the
[example outputs](../../../zdf_db/example/README.md) and record how to capture
baseline diagnostics before editing. Remove the duplicate build instruction
and describe the staged-write risk as a consequence of the proposed label
change. The baseline header is `zdf_pq/src/csnappy/csnappy.h`.

## Traceability matrix

Each ID refers to the finding in the linked stage report. C1–C4 number
the comprehension findings in their original order.

| Stage | Raw findings | Action or disposition |
| --- | --- | --- |
| [5 · Initial](zoom_out_report.md) | Z1, I1 | 02 |
| 5 | Z2, I2 | 03 |
| 5 | Z3, I3 | 05, optional copy and failure-order improvements |
| [6 · Comprehension](comprehension_report.md) | C1, C2 | 03, 05 respectively |
| 6 | C3, C4 | 12 |
| [7 · Critic](critic_report.md) | D1, D2, D3, D4 | 10, 02, 04, 11 respectively |
| 7 | S1 | Closed after checking the attribution rule in the feature standard |
| 7 | F1, F2 | 03, 11 respectively |
| 7 | F3, F4, F5 | 12 |
| [8 · Intermediate](intermediate_zoom_out_report.md) | M1, M2, M3, M4 | 03, 02, 04, 05 respectively |
| [9 · Readiness](implementation_readiness_report.md) | R1, K1 | 01 |
| 9 | R2, R3, R4 | 06, 02, 03 respectively |
| 9 | R5, R6 | 07, 08 respectively |
| 9 | K2, K3, K4, K5 | 03, 02, 07, 09 respectively |
| 9 | T1 | 11 |
| 9 | T2, T3, T4 | 12 |
