# Dictionary-compressed string series in Zdf

- **Author** hrogers-kaldron
- **Status** Proposed
- **Date** 2026-12-16

## Overview

A trade can change venue from one tick to the next even when the
instrument stays the same. Applications should be able to write the
venue alongside time, price and size, then read those four fields
together. A caller that records only labels should be able to open a
standalone string series.

Zdf will store each distinct label once within its dictionary and
compress the sequence of integer codes with the existing
[integer codec](../../../zdf_db/src/ZdfDBCompress.hh). A run of trades on the
same venue can then use the codec's run-length encoding. Readers receive
the original text without an application-maintained lookup table.

## The Problem

Zdf can store a string as a frame identifier or a frame constant.
[DataFrame::describe](../../../zdf_db/src/ZdfDBTable.cc#L122) rejects a string
marked as a series. Applications that assign integer codes themselves
must save the mapping, recover it after restart and keep it synchronized
with every reader. If a code acquires a different meaning, an old trade
can appear to have executed on the wrong venue.

Lifetime matters in both directions. An insertion can split a block
containing references to older labels. A reader may still be using a
label when a writer advances. Conversely, keeping every label ever
seen in memory defeats [prefix retention](../../../zdf_db/README.md#retention-and-purge)
when the workload continually introduces new labels.

## Goals

1. **Round-trip labels through both APIs.** Append and read a standalone
   string series and a mixed dataframe through native and runtime bindings.
   Preserve byte identity, repeated values, row order and nulls. Check that
   each binding treats empty text as null. A column added
   later must return nulls before its first logical row.
2. **Demonstrate compression.** Inspect stored bytes for a repeated
   venue, alternating venues and a run crossing a block boundary. Compare
   the total cost of codes, dictionary entries and metadata with the
   original text, including a workload in which every value differs.
3. **Keep reads aligned.** Compare bulk reads, historical replay and
   live delivery with the submitted sequence. Repeat after a late
   insertion that splits a block, after cache eviction and after reopening
   in a new process. Keep existing numeric and time indexes usable.
4. **Make failures observable.** Reject conversion errors and dictionary
   limit violations before any column advances. Never mislabel a missing code
   or silently substitute null. Exercise failed saves and interrupted
   reopen paths under [Zdb's commit contract](../../../zdb/README.md#ordinary-operations).
5. **Bound the memory cost of retention.** Under repeated append and
   purge cycles with a fixed retained window and bounded outstanding
   reads, demonstrate a bound on resident dictionary storage even as new
   labels arrive. Preserve every label still needed by retained data or
   an active reader. Drain outstanding work on shutdown.

## Non-Goals

- Data migration and backward compatibility are out of scope. Use fresh
  stores for all persistence tests. Create, reopen and append with the
  same build across processes.
- This phase excludes Arrow and Parquet conversion, binary series and
  a second storage format for uncompressed strings.
- Application-wide instrument identifiers and a public symbol registry
  are separate concerns. An internal code alone cannot identify a label
  outside its dictionary.
- This work does not add atomic dataframe transactions or physical
  deletion of archived history. Existing [Zdf storage and caching
  guarantees](../../../zdf_db/README.md#storage-and-caching) still apply.

## Design decisions

| No. | Question | Answer |
| --- | --- | --- |
| 1 | Which APIs are in scope? | Standalone series and dataframe columns, including native and runtime bindings. |
| 2 | Where does a code have meaning? | In one persistent dictionary per series. Keep codes stable across blocks, purge and reopen. |
| 3 | Can a write wait for a dictionary read? | Keep the full dictionary resident while open. Writes stay synchronous. Bound entry count and label bytes. |
| 4 | What does empty text mean? | Empty text is the null sentinel. It consumes no dictionary entry. |
| 5 | Who handles durability? | Zdf submits a dictionary entry before a referencing block. Zdb owns persistence, replication and recovery. |
| 6 | Who sets the limits? | The application sets one pair of limits in Zdf configuration. Each dictionary has its own usage counters. Provide defaults. |
| 7 | Must the implementation migrate data or support prior versions? | No. Propagate API changes to all callers and omit compatibility shims. |

## Critical user journeys

| Given | When | Then |
| --- | --- | --- |
| A new standalone venue series | Write XNAS, XNAS, empty text, ARCX, stop, reopen and append XNAS | Two dictionary entries persist. The five logical results are XNAS, XNAS, null, ARCX and XNAS. |
| A time-indexed frame created in a fresh store | Add a venue column, append a trade and insert a late trade before the column's start | Projecting time and venue returns both venues at the right ranks and nulls at the other earlier ranks. The follower uses the existing replay rules. |
| A dictionary at a configured limit | Attempt a row with a new venue, then submit a known venue with a usable writer | The rejected row advances no column. The known venue still fits. No earlier code changes meaning. |

## Technical Plan

### Write and read paths

```text
Write on the series shard
    empty → integer null ───────────────────────────────────────┐
    hit   → existing code ──────────────────────────────────────┤
    miss  → check limits → insert zdf.dict → accepted code ─────┘
                                                                ↓
                       zdf.blk_int + zdf.blk_data ← integer encoder

Read on the series shard
    integer decoder → null or checked code → stable text view → caller
```

The standalone venue example stores 0, 0, integer null, 1 and 0. Codes are
assigned in first-use order. A late insertion gets the next unused code
even if it becomes the first observation. There is no requirement that
the codes appear in order in the compressed stream.

### Application configuration

Extend the existing [Zdf configuration](../../../zdf_db/src/ZdfDBStore.cc#L48)
read by `Store::dbCf`. Both settings sit beside `threads` on the
configuration node passed to that function.

| Setting | Default | Meaning for each open string series |
| --- | ---: | --- |
| `dictEntries` | 65,536 | Maximum number of distinct nonempty labels |
| `dictBytes` | 4,194,304 | Maximum cumulative byte length of those labels |

At both defaults a full dictionary averages 64 bytes per label. Either
limit can bind first. These are ceilings, never initial allocations.
For example, a store with 100 open string series could hold 400 MiB of
text plus index and allocation overhead. The entry limit bounds the
number of hash nodes and span slots. Measure both costs separately.

Use one typed configuration value with member initializers and the
existing `ZfCf` handler. Have the static `Store::dbCf` return the two
resolved limits after registering the tables. Pass that value to
`Store::init` alongside the DB in every caller, including examples and
package tests. Copy the limits into the store for its lifetime. Do not
retain a configuration node or put application settings in process
globals, the Zdb configuration or each series record.

Use positive counts representable by the code and container types, with
64-bit byte accounting. Check additions by comparing the requested
length with the remaining budget. Zdf sets no separate per-label limit.
Write failures for oversized, invalid or corrupt fields use the usual
error handling, logging and callbacks. A limit changed
at the next start applies to existing series too. Fail that series open
if its dictionary exceeds the new ceiling. Report the setting and usage
so the operator can raise it without changing any codes.

### Persisted representation and ownership

Extend [SeriesType](../../../zdf/src/ZdfTypes.hh#L38) with `String = 9`.
Reuse the integer block tables for codes and add
one table, `zdf.dict`, through the same [Zdb registration path](../../../zdf_db/src/ZdfDBStore.cc#L56).

| Field | Representation | Purpose |
| --- | --- | --- |
| `seriesID` | UInt32, first primary key field and group | Use the owning series ID and shard for standalone and component series alike. |
| `code` | UInt32, second primary key field, ascending | Dense zero-based subscript. Allocate from the number of accepted entries. |
| `text` | Zf String, immutable | Owned, length-delimited UTF-8 label. Compare exact bytes without case folding or normalization. |

Use the [Zdf schema pattern](../../../zdf_db/src/ZdfDBSchema.hh#L63) with
`ZfStruct`, the FB facet and `ZdbTableDerive`. One primary key suffices.
There is no persisted reverse index, mutable next-code counter or
dictionary ID column. A nonempty string always maps to a nonnegative
integer. Encode null with the existing signed 128-bit integer sentinel.
The physical code series uses ordinary `IntDecoder`, `DB::BlkInt` and
`DB::BlkData`, including the existing last-code field and block limits.

On the owning shard, an intrusive [`ZmHash`](../../../zm/src/ZmHash.hh#L697)
owns the dictionary entries. Each node holds the code and owns one
immutable, heap-identified `ZtString`. Its key accessor returns a
`ZuCSpan` over that string. Match the full length and bytes on lookup.
A heap-identified `ZtArray<ZuCSpan>` stores a borrowed view at each
code. Decoding copies the span directly from the array. The hash
[relinks nodes on resize](../../../zm/src/ZmHash.hh#L1213), preserving inline text addresses.
Charge each accepted entry once even if its observation never reaches a block.

### Opening a series

Add `Store::openStringSeries<Create>` with the same shard, name and
completion convention as [openTimeSeries](../../../zdf_db/src/ZdfDBStore.hh#L185).
Reject reserved standalone names and type mismatches. In a frame use the
existing component ID, position, shard and logical start. A key-only
reopen reconstructs the string field from the stored schema.

Use the existing [standalone series](../../../zdf_db/README.md#standalone-columns)
lifecycle. Callers wait for creation to finish and share the returned
series reference while the series is in use. They release it before
reopening the same series. A reopen rebuilds the dictionary from Zdb.

Frame opens continue to share the active dataframe. Each component
series owns its dictionary for the lifetime of that series.

Load dictionary rows in code order with grouped, paged `nextRows<0>`.
Start at code zero inclusive, then resume strictly after the previous
page's last key. Own the bytes before leaving each query callback.
Build private state in scan order, and publish it only on the owning
shard after checking database activity, store generation and the series
row, as in [openEnd](../../../zdf_db/src/ZdfDBStore.hh#L295). Never modify a
published dictionary on the store worker. Stop on a code gap, duplicate
text, empty entry or exceeded limit. Release partial state and complete
the open once on failure. Load the normal block index and
leave block payloads lazy. A newly created series starts empty.

### Synchronous append and positional insertion

Expose a string writer accepting `ZuCSpan`. Retain the existing
asynchronous writer acquisition and stop callbacks. A ready writer
returns the append result synchronously. After admission, a hit or null
needs no dictionary I/O. For a miss, own the bytes, assign the candidate
code and use [Zdb's shard-local insert](../../../zdb/src/Zdb.hh#L1327).
Only publish the entry and use its code after local commit acceptance.
Do this before calling the integer writer, which can roll over and
[save a block](../../../zdf_db/src/ZdfDBColumn.hh#L1520) within the call.

For dataframe appends, extend the [checked-field path](../../../zdf_db/src/ZdfDBTable.cc#L472).
Route native string schemas through it at compile time so the unrolled
numeric path never instantiates a numeric conversion for a string.

1. Acquire the existing append guard. Evaluate each string getter once.
   Keep a known code or own the candidate bytes. Check all candidate
   budgets, checked integer conversions and timestamp offsets before
   advancing any series. Recheck stop and activation after user callbacks.
2. Submit all missing entries, one per affected series. An application
   limit error names the field, row and limit. A rejected local insert
   uses the existing [save failure path](../../../zdf_db/src/ZdfDBStore.hh#L270)
   with a dictionary-specific event. Never append a rejected code.
   Earlier accepted entries retain their codes. They can be reused.
3. Pass prepared codes to the existing integer writers. Populate live
   row values with the resolved spans, never with the caller's input
   pointers. Preserve existing handling of partial block-save failures.
   Release guards and staging on every completion path.

For [positional inserts](../../../zdf_db/src/ZdfDBTable.cc#L630), own new text before
control can return to the caller. Finish retention, rank, neighboring
index and budget checks for every field before submitting entries.
Resolve the codes before the first column mutation. A null inside an
implicit prefix extends it. A present label materializes the required
null gap. Reuse [integer block splicing](../../../zdf_db/src/ZdfDBBlk.hh#L104)
for the physical code, so moving or splitting a block never rewrites
its dictionary. Preserve the existing catalog update and follower
rewind sequence. Reentrant writes cannot reuse in-flight staging.

### Reading, binding and retention

Expose `StringSeries` as a typed owner of a private integer series and
dictionary. Keep physical writers and integer lookup controls private
so callers cannot submit arbitrary codes. Reuse the underlying claim,
stop, cursor, seek, purge and edit operations. Keep the wrapper alive
for every outstanding operation. A component can outlive its frame.
Callers must avoid reopens that instantiate a duplicate live series.

- Support reflected `String` fields marked `Series` in native and
  runtime schemas. Leave `CString`, vectors, byte fields and non-series
  frame IDs and constants on their existing paths. Reject `Index`,
  `Delta` and `Delta2` for strings. Assignment order cannot provide
  lexical lower bounds. Numeric and time columns still select rows.
- Append `ZuCSpan` and `ZuSpan<ZuCSpan>` at matching positions in
  [ColumnValue and ColumnBuffer](../../../zdf_db/src/ZdfDBRead.hh#L33).
  Extend `ReadBatch`, `RowView::string`, codec dispatch and binding
  getters and setters together. Keep typed destination length and
  selection checks. Use the existing [range join](../../../zdf_db/src/ZdfDBRead.cc#L168)
  for common retained bounds, late-start nulls and one completion.
- Decode bounded groups of codes with the integer reader and reuse
  its cursor. Translate directly into the caller's span slots. Use
  operation-owned scratch across asynchronous reads and avoid a second
  integer array proportional to the full request. Check for the integer
  null before range checking and narrowing. An unknown code fails the
  read with series and offset. Never manufacture a new entry on read.
- A bulk text view is valid while the caller retains its series or frame.
  Callback views are borrowed for that invocation. Populate owning string
  destinations by copying and retain the backing frame for owned rows
  with borrowed fields. Map all zero-length inputs to the same empty
  null span. Preserve nonempty values byte for byte.
- Apply the same translation to historical and live subscriptions.
  Keep pause, resume, caught-up, cancellation and insert replay behavior.
  On stop drain pending work before releasing entries. Prefix purge
  advances only the existing block head. Never remove or recycle codes.
  Reaching either limit prevents new labels even after purge. Known
  labels and nulls remain representable.

### Storage boundary and rollout

Zdf orders dictionary submissions before block submissions. Zdb owns
durability, replication, deactivation and recovery. Writer stop retains
its existing local completion meaning. A test records the order of
accepted mutations and covers rejection before the first referencing
block. No bulk scan of persisted codes, extra block watermark, journal,
worker thread, timer or durability barrier is introduced.

Register the new table on all hosts. Update and rebuild dependents
because the public column unions and initialization API change.
Keep the existing [Parquet guard](../../../zdf_pq/src/ZdfPqWrite.cc#L209)
against varying strings until that adapter has its own conversion plan.

## Alternatives Considered

### Change dictionaries at block or group boundaries

Small dictionaries can leave memory with their blocks. A group of
blocks also shares repeated names until the group fills.

**Rejected by author.** A code could mean XNAS in one block and ARCX
in the next. A reader comparing codes across that boundary would have
to resolve both labels. Inserting a trade could force remapping during
a split. The accepted design pays for a resident dictionary and keeps
each code stable for the entire series.

### Cache only recently used labels

A bounded cache would accommodate more distinct labels than fit in
memory. It would also allow a small active working set to reopen quickly.

**Rejected by author.** A miss requires a lookup before assigning a
code. That delay would change how callers submit a row and handle
backpressure. The accepted design pays the dictionary load cost at
open and rejects new labels at the configured limit.

### Distinguish an empty string from null

Reserving a code for empty text would let a source preserve both values.

**Rejected by author.** The distinction would need to survive every
native getter, runtime tuple, projection and callback. The string series
uses the same sentinel for both. A future importer must disclose that
loss of information when its source distinguishes the two.

### Set limits on individual fields

A venue column could use a smaller budget than a symbol column.

**Rejected by author.** Per-field settings complicate configuration and
reopen, particularly for runtime schemas. One pair of application settings
applies independently to every dictionary. A small dictionary allocates
only as it grows.

### Check persistence again in Zdf

Scanning every retained block before admitting a writer could detect
a missing code. Recording a dictionary size in each block would reduce
that scan at the cost of additional metadata and split logic.

**Rejected by author.** Zdb owns durability and recovery. Zdf must order
its submissions, handle local rejection and check codes as it decodes
them. Neither a second recovery pass nor a second record of dictionary
growth is necessary for those duties.

## Detailed Implementation

Paths below are relative to the checkout. Only `zdf/src/ZdfString.hh`
and `zdf/src/ZdfString.cc` are new implementation files. Modify the
other listed files in place. No files are deleted. The integer codec,
block layout, Zdb APIs and backing stores stay unchanged.

Use the existing Clang Debug build in `build/clang-debug`. Rebuild
incrementally at the handoffs below. For each SQLite scenario, create
a disposable database outside the source tree and share it only between
the worker processes in that scenario.

At each handoff run the affected tests, inspect the changed declarations
and lifetimes against the [C++ rules](../../../docs/cpp.md),
[naming guide](../../../docs/style.md) and [Z framework guide](../../../docs/framework.md),
and run the [change-scoped audit](../../../skills/audit/SKILL.md).
Repair findings and rerun affected checks before advancing. Keep
dependent builds for the final handoff.

### 1. Write and reopen a bounded standalone series

1. **Configuration and catalog.** In `zdf/src/ZdfTypes.hh` add type
   9 and a small `DictLimits` value with the two defaults. In
   `zdf/src/ZdfSchema.hh` declare `DB::Dict` and its table with the
   three fields specified above. Keep the code type separate from the
   widened integer encoder input. In `zdf/src/ZdfStore.cc` register the
   schema implementation, bind the two mutable configuration fields,
   validate both limits and register, initialize and release the seventh
   table. In `zdf/src/ZdfStore.hh` change the return type of `dbCf` to
   `DictLimits` and require that value in `init`. Keep the limits and
   table handle on the instance. No fallback overload or global state.
2. **Propagate configuration in the same change.** Each caller captures
   the returned limits before moving the DB configuration, then passes
   them at store initialization. Preserve each caller's current DB,
   shard and multiplexer lifetime.

   | File | Reason for the change |
   | --- | --- |
   | `zdf/test/ZdfSeriesTest.cc` | Exercise the standalone API with the resolved budget. |
   | `zdf/test/ZdfStoreTest.cc` | Check omitted settings and explicit overrides for distinct stores. |
   | `zdf/test/ZdfFloatTest.cc` | Keep mixed floating-point projections on the default configuration. |
   | `zdf/test/ZdfOpenFailureTest.cc` | Pass the limits into the fault-injection store. |
   | `zdf/test/ZdfTest.cc` | Keep the shared dataframe and repair tests on the new initialization path. |
   | `zdf/itest/zdfpersistencetest.cc` | Carry the selected settings into each SQLite process. |
   | `zdf/example/zdfexample.hh` | Show one configuration pass for all example sessions. |
   | `zdf_pq/test/ZdfPqLoadTest.cc` | Keep Parquet load tests using the same application defaults. |
   | `zdf_pq/itest/zdfpqpersistencetest.cc` | Keep cross-process Parquet fixtures on the new signature. |
   | `packaging/tests/storage/df.cc` | Compile and exercise the installed public API as a downstream consumer. |

3. **Own the dictionary and private code series.** In
   `zdf/src/ZdfString.hh` declare `StringSeries`, its typed writer and
   reader controls and their `ZmFn` callbacks. In `zdf/src/ZdfString.cc`
   publish loaded and locally accepted entries alike. Link the hash
   node before appending a span over its final string storage at its code.
   Release the array before the hash. Use named heaps for nodes and
   callback contexts and `ZmObject` and `ZmRef` for shared handles. Keep data alive
   through completion using [Z callback conventions](../../../docs/framework.md#callbacks).
   Register the source and installed header in `zdf/src/CMakeLists.txt`.
4. **Use the existing integer machinery.** In `zdf/src/ZdfSeries.hh`
   give the string owner narrow access to construct, prepare and drive
   the private `Series<IntDecoder>`. Its catalog row remains type 9.
   Use its existing index, writer, stop and save callbacks. Keep the
   code series inaccessible from public typed and erased handles.
   Factor the local save failure handling in `zdf/src/ZdfStore.hh` to
   accept a specific event for a rejected dictionary row. Preserve
   invalidation and notification for both standalone and frame owners.
5. **Open a standalone series.** In `zdf/src/ZdfStore.hh` route
   `openStringSeries<Create>` through the existing
   [find or create path](../../../zdf_db/src/ZdfDBStore.hh#L143).
   A find-only miss returns an empty handle and leaves the catalog
   unchanged. In `zdf/src/ZdfString.cc` complete the open once the
   dictionary and block index are ready. On failure discard partial
   state and return an empty handle through the same callback.
   The series releases its dictionary on final release.

6. **Exercise the contract.** In `zdf/test/ZdfSeriesTest.cc` add
   a find-only miss, competing writers on one series, label lifetime, null,
   non-ASCII text, equal prefixes, empty series, repeated stop and
   reopen cases. Verify first-use codes across a partially filled tail
   and a 4,096-value rollover. Check the exact ceiling and one past it
   independently for entries and bytes. Configure a tiny dictionary
   through `zdf/test/ZdfTestCf.hh` so these tests cover real parsing.
   In `zdf/test/ZdfStoreTest.cc` prove limits apply independently to two
   series and that numeric and string handles cannot open each other's
   names. In `zdf/itest/zdfpersistencetest.cc` write and reopen the first
   standalone example in separate processes, then append a new label.

**Handoff 1.** Build `ZdfSeriesTest`, `ZdfStoreTest` and
`ZdfPersistenceTest`. Run those registered tests with CTest and
`--no-tests=error --output-on-failure`. Compare dictionary rows and
decoded observations after reopen. A hit and a null must submit zero
new dictionary writes. A miss submits one. Release a still-referenced
label only after its last owner has finished.

### 2. Bind, project and follow a mixed dataframe

1. In `zdf/src/Zdf.hh` add the string codec, `ZmRef<StringSeries>` alternative
   and writer variant. Make the string owner available before declaring
   the variants. Route native types containing a string through the
   checked binding with compile-time branching. Preserve the unrolled
   fast path for existing numeric schemas. In `zdf/src/ZdfStore.cc`
   extend component inspection, creation and reopen dispatch. Keep the
   rules for ID fields, constants, versioning and ordered starts intact.
2. In `zdf/src/Zdf.cc` implement `describe`, `Column::valueType`,
   `RowBinding::bindField`, row population, writer acquisition and
   prepared appends for `ZfFieldTC::String`. Split the current
   UInt128-only scratch from string staging so non-string frames incur
   no label allocations. Allocate per-writer slots once. On a hit retain
   only the code and a stable view. On a miss keep the bytes until
   publication or failure. Keep getters single-evaluation even if a
   callback requests stop. Verify the last column can fail validation
   without consuming capacity in the first.
3. In `zdf/src/ZdfRead.hh` extend both value variants, the matching
   storage tuple, row accessor and cursor storage. In
   `zdf/src/ZdfRead.cc` extend selection checks, late-column padding,
   the projection join and follower delivery. Exclude strings from
   ordered lookup at compile time in generic visitors as well as in
   schema validation. In `zdf/src/ZdfString.cc` reuse the existing
   `ReadBatch::Size` for bounded conversion scratch. Capture the
   original end once, translate only filled slots and trampoline inline
   completions so a large warm read cannot grow the call stack. Stop
   the underlying cursor when the outer read finishes or is cancelled.
4. In `zdf/test/ZdfStoreTest.cc` cover native owning fields, borrowed
   spans, runtime tuples, key-only reopen, late starts, two string
   columns, incompatible field changes, unsupported properties and
   an existing frame ID and string constant. In `zdf/test/ZdfTest.cc`
   compare bounded reads, offset and time selection, pause during replay,
   live resume, caught-up delivery, stop during a cache miss and
   reentrant callbacks. Hold a short label's view through hash resize and
   array growth. Check its code, bytes and address against a fresh decode.

**Handoff 2.** Build `zdf-unit-tests` and run the `zdf-unit` label.
Verify the same mixed rows through all bindings and both historical
and live paths. Verify one completion for failed or stopped operations,
no residual writers and no change to numeric-only callback order.

### 3. Insert late values, purge and exercise failures

1. In `zdf/src/ZdfString.hh` and `zdf/src/ZdfString.cc` complete
   standalone insertion and the private prepared-code insertion path.
   In `zdf/src/Zdf.cc` extend `DFWriter::Insert` validation, staging
   and application. Bypass ordered-neighbor templates for strings.
   Translate an implicit gap to integer nulls. If validation fails,
   discard staging before completion. After mutation begins keep the
   existing rules for frame invalidation, saved starts and replay.
2. In `zdf/test/ZdfSeriesTest.cc` and `zdf/test/ZdfTest.cc` exercise
   beginning, middle, seam and end inserts, splits at count and byte
   capacity, a new label inserted before an older one, null gaps,
   paused followers, purged ranks and resumed writes. Trigger the
   existing 512-block purge boundary. Leave a later block referring to
   an early code and read it after evicting payloads. Repeat retention
   cycles with new labels until the limit, then reuse old labels and
   verify counters remain bounded.
3. Extend `zdf/test/ZdfOpenFailureTest.cc` using the existing fault
   store. Record accepted writes for each series and block. Assert every
   newly referenced code has an earlier accepted entry, including on
   stop, rollover and split. Distinguish a rejected local insert from
   an asynchronous backend failure. Exercise an aborted dictionary scan,
   a stale generation, an unused accepted entry, a missing code on read
   and a rejected save while a sibling reader is paused. Check the
   expected error and completion counts without testing Zdb durability.
4. Extend `zdf/itest/zdfpersistencetest.cc` with fresh-process mixed
   frame reopen, dictionary pagination, insert, purge and append.
   Reopen under a budget below stored usage, expect failure without
   mutation, restore the limit and confirm all codes and rows. Create a
   time-indexed frame, write numeric history, then add a string column.
   Reopen it in a new process and check the null prefix, logical offsets
   and first nonempty label before appending again.

**Handoff 3.** Build `zdf-unit-tests` and `zdf-integration-tests`.
Run both labels. Compare actual rows to the submitted sequence across
the process boundary. Compare used dictionary text bytes, entry counts,
allocator high-water marks and code payload sizes over equal-length
repeated, alternating and all-distinct samples. Sum actual stored
payloads and serialized metadata separately. The existing
[length estimate](../../../zdf_db/src/ZdfDBColumn.hh#L562) rounds earlier
blocks up to 4 KiB and cannot establish the compression ratio. Confirm
that repeated labels use one entry and a smaller total than repeated
text on a long run. Report the all-distinct overhead explicitly.

### 4. Publish and verify the consumer contract

1. Update `zdf/README.md` with setup, limits, a standalone and mixed
   example, borrow lifetimes, unsupported properties, exhaustion,
   and restart behavior. Update `zdf/EGM.md` for the external
   contract and `zdf/src/EGM.md` for type 9, the seventh table,
   submission order and lifetime invariants. Update `docs/framework.md`
   so applications can find the string API and choose appropriate
   storage. Document the tests and measurement procedure in
   `zdf/test/README.md`.
2. Rebuild and run dependents at this final milestone. Use the existing
   installed storage consumer checks for CMake and pkg-config with the
   updated `packaging/tests/storage/df.cc`. Verify the example and
   Parquet fixtures initialize the seventh table. Keep varying string
   export outside the Parquet profile.

```sh
cmake --build build/clang-debug --target zdf-unit-tests zdf-integration-tests zdf-examples zdf_pq-unit-tests zdf_pq-integration-tests
ctest --test-dir build/clang-debug -L '^zdf(_pq)?-(unit|integration)$' --no-tests=error --output-on-failure
```

Follow [testing guidance](../../../docs/testing.md). Run the final
Valgrind leak and corruption check on the memory-backed string tests
after shutdown. Confirm the last close releases the dictionary, cursor,
writer and pending callbacks. Run `scripts/zverify`
on changed files and review the complete diff. Record the commands,
measurements and unresolved checks in
`arc/zdf/011_strings/index.md`. Keep the current compiler, build flags
and platform. No new external test peer is required.

*Drafted with EGM*
