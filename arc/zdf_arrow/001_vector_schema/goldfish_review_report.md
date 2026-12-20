# Goldfish Annotated Review Report

**Target** [plan.md, lines 498–753](plan.md#detailed-implementation-plan) · Stage 9, round 1

**Status** All 15 review items are closed.
Item 3 includes one contested observation. Question 1 is resolved.
The [original review](implementation_readiness_report.md) records all
17 observations.

## Prioritized Findings & AI Suggestions

Line numbers refer to the original 753-line plan before item 2.
The linked headings point to the revised plan.

### 1. Build the batch schema incrementally · Blocker

**Reviewers** readiness-1-1

**Affected scope** [Original lines 518–535 and 572–589](plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)

**Discrepancy** The original plan left the source descriptors' lifetime
undefined between writer acquisition and stop.

**Rationale** The [current vector mapping](../../../zdf_db/src/ZdfDBTable.cc#L390)
caches source field pointers for getter calls. Removing those calls lets
Zdf resolve bindings synchronously. The dataframe already owns its scalar
factory.

**Decision** · Closed. [Round 4 finding 9](round_4/goldfish_review_report.md#9-distinguish-compiled-metadata-from-batch-object-operations)
supersedes the incremental batch factory proposal. At [writer acquisition](plan.md#zdf-range-writes)
bind operations from the borrowed layout, mapping and dataframe. Retain
the frame and operations. Test writing from fresh storage after releasing
the opening layout. Native batches carry rows and columns only.

### 2. Bind the wire schema before writing · Blocker

**Reviewers** readiness-1-2

**Affected scope** [Lines 541–562, 579](plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)

**Discrepancy** A logical string field alone cannot identify an indexed layout.

**Rationale** The [stream](../../../zdf_arrow/src/ZdfArrow.hh#L289) and [file](../../../zdf_arrow/src/ZdfArrow.hh#L324) writers open before the first write. A logical string field can have direct text or dictionary indexes. [RecordBatch::make](../../../zdf_arrow/src/ZdfArrow.cc#L399) checks that distinction today. Deriving the layout from physical columns at open requires those details to be available then, including for a reopened Zdf projection.

**AI suggestion** PROPOSE FIX · revised and applied with author approval

**Decision** · Revised and closed. [Slice 1](plan.md#arrow-native-batches-and-borrowed-views)
opens both writers from a borrowed `const ZfVBatch &` for physical
layout and Arrow fields for names and logical types. The private binding
copies field information and optional metadata. Opening emits the schema
without consuming a record. Readers expose Arrow fields even when no
records follow. Test layout release, metadata lifetime, fresh addresses
and rejected encoding changes.

### 3. Preserve consistency across reads · Blocker from codebase, Major from style

**Reviewers** codebase-1-1, style-1-2

**Affected scope** [Lines 669, 688](plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

**Discrepancy** The acceptance criterion treats every frame change alike.

**Rationale** “A changed frame during save must still fail” overstates existing behavior. The [exporter](../../../zdf_pq/src/ZdfPqWrite.cc#L389) captures an end and checks starts, insertion counters and read progress. An append beyond that end need not shift the captured rows. Conversely, an insertion can occur after the last successful check. The [next read](../../../zdf_pq/src/ZdfPqWrite.cc#L415) then takes the end branch straight to [completion and rename](../../../zdf_pq/src/ZdfPqWrite.cc#L842).

**AI suggestion for codebase-1-1** CONTEST · closed

**Justification** The [existing check](../../../zdf_pq/src/ZdfPqWrite.cc#L402) protects row positions across reads. The [two-fill test](../../../zdf_pq/itest/zdfpqpersistencetest.cc#L372) inserts at zero between reads and verifies failure with the destination preserved. After the last [append](../../../zdf_pq/src/ZdfPqWrite.cc#L514), the writer has consumed every source row. Finalization uses buffered data. An edit then cannot mix positions from different reads. A second scan before rename would reject a consistent export and impose a new freshness guarantee. Withdraw the proposed publication check and final-fill rejection test.

**AI suggestion for style-1-2** PROPOSE FIX · applied and closed

**Justification** An export joins multiple valid reads into one fixed
range. Each of the [three checks](../../../zdf_pq/src/ZdfPqWrite.cc#L423)
covers a distinct case. Run them once per returned prefix.

| Check | Why the exporter needs it |
| --- | --- |
| No rows before the captured end | [Zdf can return zero rows successfully](../../../zdf_db/src/ZdfDBRead.cc#L408) at the earliest series end. The [frame count](../../../zdf_db/src/ZdfDBTable.hh#L110) follows the first series. An interrupted append can leave another series shorter. Retrying the same offset could loop. |
| `next == first + outRows` | Zdf can advance the requested start to the retained head after purge. A successful read can therefore skip requested rows. The equality checks continuity, even when the returned count is positive. |
| Unchanged series starts and insertion counts | [ReadJoin](../../../zdf_db/src/ZdfDBRead.cc#L295) restarts a single read after an edit. It cannot revise previously encoded rows. After rows 0–31, an insertion at zero moves old row 31 to 32. The second read can return 32 rows and next 64 while duplicating old row 31 and losing old row 63. |

An [implicit null insertion](../../../zdf_db/src/ZdfDBTable.cc#L1126) can change
only the series start. A [physical insertion](../../../zdf_db/src/ZdfDBColumn.hh#L1497)
can change only the insertion count. Comparing just the first series
would assume every component always moves together. Zdf exposes
[independent component handles](../../../zdf_db/src/ZdfDBTable.hh#L113).
Keep the existing comparison unless that stronger guarantee is established.
Do not rescan rows, repeat the join's per-series fill checks, add a
snapshot protocol or retry a changed export.

**Applied edit** [Slice 4](plan.md#4-load-and-save-runtime-parquet-layouts-by-range)
keeps the existing cross-read checks and specifies the two-fill acceptance
test. Under [Round 3's direct output decision](round_3/goldfish_review_report.md#4-preserve-exact-parquet-adjustments-on-a-failed-save)
the test checks the error and progress only. Slice 4 also places
dictionary and page checks at their owning boundaries. The first-error
rule covers item 13.

### 4. Define the failure boundary · Major

**Reviewers** readiness-1-3

**Affected scope** [Lines 518, 523, 534–535](plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)

**Discrepancy** The constructor and void retain operation lack an error result.

**Rationale** Define how an ownerless supplied span, retention overflow and invalid dictionary indexes fail. The [constructor](../../../zdf/src/ZdfTable.hh#L67) silently empties the span today. [Retention](plan.md#retaining-borrowed-payloads) returns void and [ZtArray](../../../zt/src/ZtArray.hh#L1015) reserves the high bit of length and capacity. Separate caller preconditions from recoverable errors, specify validation when buffers change and test whether failure leaves descriptors and destination untouched.

**AI suggestion** PROPOSE FIX · revised, applied and closed

**Justification** The constructor and void retention operation enforce
internal preconditions with [hard assertions](../../../docs/framework.md#assertions).
External input errors remain recoverable. Once a producer has established
index validity for a label version, consumers can use that guarantee.

**Applied edit** [Slice 1](plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)
checks external indices during decode and reports the first invalid row.
[Round 4 finding 10](round_4/goldfish_review_report.md#10-identify-the-direct-dictionary-producers-check)
clarifies that valid native indices are a producer precondition. The span constructor
requires an owner for supplied backing, a pointer for nonzero capacity
and a length within [capacity](plan.md#column-capacity-and-published-length).
[Retention](plan.md#retaining-borrowed-payloads) checks the cumulative
payload length of published descriptors during sizing, before any
mutation. ZfArrayTest covers assertion failures and default empty construction.

### 5. Preserve Boolean truth and nullability · Major

**Reviewers** codebase-1-2

**Affected scope** [Original lines 521–524](plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)

**Discrepancy** Generated accessors alone do not handle metadata text.

**Rationale** [Schema defaults](../../../zf/src/ZfSchemaData.cc#L268)
use scan and print. The [Boolean decision](concepts_brief.md#conversion-and-ownership)
allows every true byte from 1 through 254. A byte-valued view keeps
null distinguishable from true. Arrow packs truth and validity separately.

**AI suggestion** PROPOSE FIX · revised, applied and closed

**Applied edit** [Slice 1](plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)
covers nullable reflection, printing and scanning. The default
`[0,2,254,255]` may round-trip as `[0,1,1,255]`. Tests compare logical
Boolean values and nulls, preserving exact numeric values for UInt8Vec.
No source rewrite or extra validation pass is required.

### 6. Represent null indexes before dictionary arrival · Major

**Reviewers** codebase-1-3

**Affected scope** [Lines 543–547, 550–562](plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)

**Discrepancy** The migration left the initial dictionary value unspecified.

**Rationale** [ZfVArray](../../../zdf/src/ZdfTable.hh#L32) already reserves
a null dictionary pointer for direct values. The [Arrow decoder](../../../zdf_arrow/src/ZdfArrowConvert.cc#L289)
skips null indexes, so an empty dictionary handles this case naturally.

**AI suggestion** PROPOSE FIX · clarified, applied and closed

**Applied edit** [Slice 1](plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)
uses a shared empty label column until labels arrive. The ordinary
index check suffices. The [IPC registry](../../../zdf_arrow/src/ZdfArrowDictionary.cc#L56)
still requires a base before accepting a delta.

### 7. Preserve native input checks · Major

**Reviewers** codebase-1-4

**Affected scope** [Lines 541–545, 550–551](plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)

**Discrepancy** Native callers bypass the old constructors.

**Rationale** Removing the Array constructors removes [value checks](../../../zdf_arrow/src/ZdfArrow.cc#L223) and [aggregate payload bounds](../../../zdf_arrow/src/ZdfArrow.cc#L265). Assign decimal coefficient, time fraction, UTF-8 including labels, and checked Int32 offset checks to the shared conversion or encoding loops. Submit malformed native input directly. Assert the failing row and no record or dictionary output for that batch.

**AI suggestion** PROPOSE FIX · revised, applied and closed

**Justification** The old constructors serve both external callers and
the decoder. Several checks duplicate work on the decoder path. On
write, the [layout checks](plan.md#arrow-reads-and-writes) establish
which elements the encoder may read. The native spans can still contain
values that Arrow cannot encode.

| Check | Decision |
| --- | --- |
| Decimal coefficient | [Unscaled construction](../../../zu/src/ZuDecimal.hh#L64) accepts a raw coefficient outside 38 digits. Check non-null native values during [validity generation](../../../zdf_arrow/src/ZdfArrowConvert.cc#L322). [Import](../../../zdf_arrow/src/ZdfArrowConvert.cc#L124) already bounds the result and maps overflow to null. Drop the subsequent scan. |
| Time fraction and range | [ZuTime::Nano](../../../zu/src/ZuTime.hh#L92) represents −1 ns as `(0, -1)`. The old timestamp check would reject it. Use the [wide duration total](../../../zu/src/ZuTime.hh#L166). Keep the fraction check for [instants constructed with an unchecked fraction](../../../zu/src/ZuDateTime.hh#L440). The [planned range check](plan.md#arrow-reads-and-writes) covers both totals. |
| Offsets and sizes | [Decode](../../../zdf_arrow/src/ZdfArrowConvert.cc#L52) already checks the initial offset and each subsequent bound, including null slots. [Array::variable](../../../zdf_arrow/src/ZdfArrow.cc#L237) repeats those checks after decode and after [checked construction](../../../zdf_arrow/src/ZdfArrow.cc#L262). Drop the repeat. Preserve allocation bounds and cumulative Int32 limits. The [IPC body bound](../../../zdf_arrow/src/ZdfArrowIPC.cc#L128) covers a different size. |
| Text and labels | A byte span makes no UTF-8 guarantee. Check each non-null string separately because a multibyte character cannot span two rows. This costs a scan of the text bytes. [Appending a delta](../../../zdf_arrow/src/ZdfArrowDictionary.cc#L16) currently rechecks the entire base. Check only new labels and the combined extent. |

The [writer](../../../zdf_arrow/src/ZdfArrowStream.cc#L293) already defers
submission and dictionary updates until encoding succeeds. Keep that
ordering. No new preflight, rollback or validation flags are needed.
Items 4 and 5 already cover dictionary indexes and Boolean bytes.
The [column capacity decision](plan.md#column-capacity-and-published-length)
keeps writer checks bounded by published lengths. Spare slots cannot
satisfy a larger row count.

**Applied edit** [Slice 1](plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)
checks values and sizes in the conversion loops and accepts both
representations of −1 ns. The tests cover invalid inputs and a corrected
retry after a later column fails with a dictionary delta staged.

### 8. Keep date and clock values distinct from durations · Major

**Reviewers** readiness-1-4

**Affected scope** [Lines 543, 545, 551, 694](plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)

**Discrepancy** The current Arrow reader uses the same field code for
dates, clock times and timestamps. The migration must update that binding.

**Rationale** [Date and time-of-day inputs](../../../zdf_arrow/src/ZdfArrowWire.cc#L101) currently share Time and [export as timestamps](../../../zdf_arrow/src/ZdfArrowWire.cc#L259). After the duration split, preserving input normalization alone leaves the resulting vector type unclear. Specify the native type, epoch rules and export tag for Date32, Date64, Time32 and Time64. Verify values and tags with the independent peer.

**AI suggestion** PROPOSE FIX · clarified, applied and closed

**Applied edit** The [temporal mapping](plan.md#arrow-reads-and-writes)
reserves `Time` and `TimeVec` for durations. Dates and date/times use
`DateTime` and `DateTimeVec`. Date32, Date64, Time32 and Time64 retain
their existing normalization and export as `Timestamp(ns, UTC)`.

### 9. Scope destination spans to one read · Major

**Reviewers** readiness-1-5

**Affected scope** [Zdf range reads](plan.md#zdf-range-reads) and
[slice 2](plan.md#2-decode-projected-ranges-into-their-final-types)

**Discrepancy** Slice 2 asked Zdf to restore capacity for a future
request after publishing a read result.

**Rationale** Each [ReadJoin](../../../zdf_db/src/ZdfDBRead.cc#L223) serves
one request. The reader chooses its destination independently. Tracking
capacity in the column lets the reader start with zero published elements
and keep the available extent through short reads, failures and writes.

**AI suggestion** PROPOSE FIX · resolution revised 2026-12-19, applied and closed

**Justification** The author adopted `uint64_t ZfVArray::size` for
capacity in elements. This supersedes the earlier instruction to submit
full-length spans and shorten them on delivery. The span length now
always describes published values. Subscription lifetimes are unchanged.

**Applied edit** [Zdf range reads](plan.md#zdf-range-reads) bind
private fill spans from each pointer and `size`. Publish `outRows`
elements before callback delivery, zero on failure. Keep the pointer,
capacity and owner. Writers consume only published rows and leave
capacity intact. [Slice 2](plan.md#2-decode-projected-ranges-into-their-final-types)
tests successive regions and reuse after release. [Retention](plan.md#retaining-borrowed-payloads)
visits only published descriptors.

### 10. Verify progress and replay after a bulk append failure · Major

**Reviewers** readiness-1-6, codebase-1-5

**Affected scope** [Slice 3](plan.md#3-append-ranges-by-position)

**AI suggestion** PROPOSE FIX · resolution revised and closed

**Justification** The original fixture exercised the old partial-row
repair protocol. The author superseded that protocol with positional
appends and terminal writer failure. [Round 3](plan.md#block-save-recovery)
specifies how Zdb recovers each header and payload pair.

**Applied edit** Keep the 35-row fixture and observe the first 32-row
turn before injecting the failure. Check the writer's per-series
progress and failed state. Separately, [replay the same range](plan.md#replay-a-positional-append-after-restart)
in a new process using the reopened series ends, including unequal
ends. Remove the same-handle retry and ordered fallback requirements.

### 11. Define the comparison before migration · Major

**Reviewers** readiness-1-7

**Affected scope** [Slice 3](plan.md#3-append-ranges-by-position) and
[slice 5](plan.md#5-verify-interchange-compatibility-and-cost)

**AI suggestion** WITHDRAWN · closed

**Justification** The author [removed the speedup requirement](plan.md#open-questions).
A bulk submission stays bulk. There is no ordered comparison mode,
performance threshold or benchmark baseline to establish. Tests still
verify dispatch counts, copying, failure progress and reopened contents.

### 12. Bind physical conversions outside Parquet loops · Major

**Reviewers** codebase-1-6

**Affected scope** [Lines 667–669, 683–688](plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

**Discrepancy** A typed callback can still branch on physical layout for each cell.

**Rationale** A range callback can still select layout per value. The current [reader](../../../zdf_pq/src/ZdfPqRead.cc#L527) chooses width and decimal scale inside conversions, [binds per row group](../../../zdf_pq/src/ZdfPqRead.cc#L651) and [checks dictionary mode](../../../zdf_pq/src/ZdfPqRead.cc#L972) per cell. The [writer](../../../zdf_pq/src/ZdfPqWrite.cc#L254) selects integer width per value. Assign stable conversions to footer binding and encoding choices to page entry. Check selection counts across row groups and a dictionary-to-PLAIN transition.

**AI suggestion** PROPOSE FIX · applied and closed

**Justification** Column type and scale are stable across row groups.
The [reader](../../../zdf_pq/README.md#supported-parquet-profile) already supports a dictionary
page followed by dictionary-encoded data and then PLAIN data in one
column chunk. Preserve that input behavior. The [writer](../../../zdf_pq/src/ZdfPqWrite.cc#L736)
keeps its existing encoding choice for each output chunk.

**Validation review** Keep checks where the evidence first becomes
available. The [dictionary byte count](../../../zdf_pq/src/ZdfPqRead.cc#L892)
and a validated index establish the fixed-width entry bounds. They do
not establish that the carrier value fits the logical type. For example,
[plain](../../../zdf_pq/src/ZdfPqRead.cc#L551) rejects 256 in a UInt8
column. Preserve this rejection at the original row. Avoid a separate
dictionary-wide validation pass.

On save, [page](../../../zdf_pq/src/ZdfPqWrite.cc#L744) checks the PLAIN
body before scratch allocation. [prepare](../../../zdf_pq/src/ZdfPqWrite.cc#L595)
repeats that expanded-size check. Keep one preallocation check. Dictionary
entries are a subset of the PLAIN values. The index page contains at most
1,024 codes of at most ten bits plus bounded definition levels and run
headers. Both fit the existing 64 MiB bound. Keep the separate stored-size
check because compression can expand a page. Item 3 covers these checks.

**Applied edit** [Slice 4](plan.md#4-load-and-save-runtime-parquet-layouts-by-range)
binds the physical conversion once per column for the file and selects
the decoder once per data page. Typed loops apply it directly. Tests
count bindings and encoding selections across two row groups and a
dictionary-to-PLAIN transition.

### 13. Discard speculative outcomes · Major

**Reviewers** style-1-1

**Affected scope** [Lines 674–679](plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

**Discrepancy** Deferred diagnostics could be reported later.

**Original concern** The [importer](../../../zdf_pq/src/ZdfPq.cc#L244)
counts adjustments for decoded fields of a partial row.

**Revised decision** · Closed. [Round 4 finding 14](round_4/goldfish_review_report.md#14-choose-the-earliest-parquet-error-across-decoding-and-routing)
supersedes the original row and field ordering requirement. [Slice 4](plan.md#4-load-and-save-runtime-parquet-layouts-by-range)
stops at the first error encountered and preserves completed rows and
their conversions. Discard partial-row outcomes without further checks.

### 14. Allow a short final page · Nit

**Reviewers** style-1-3

**Affected scope** [Lines 680–681](plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

**Discrepancy** “Partial” can describe a valid final page.

**Rationale** Lines 680–681. Distinguish a failed encode from a valid short final page of complete rows. The [peer fixture](../../../zdf_pq/interop/README.md) expects a one-row last group.

**AI suggestion** PROPOSE FIX · applied and closed

**Justification** The distinction affects the 2,049-row peer case.

**Revised decision** [Round 3 finding 4](round_3/goldfish_review_report.md#4-preserve-exact-parquet-adjustments-on-a-failed-save)
specifies direct output. [Slice 4](plan.md#4-load-and-save-runtime-parquet-layouts-by-range)
allows short final pages and counts complete ranges before flushing.
A file error leaves those counts intact and may leave an incomplete file.

### 15. Name the peer exchange format · Nit

**Reviewers** style-1-4

**Affected scope** [Lines 694](plan.md#5-verify-interchange-compatibility-and-cost)

**Discrepancy** The peer does not consume Zf objects.

**Rationale** Line 694. Say that the ZdfArrow driver uses native Zf columns and exchanges [Arrow IPC](../../../zdf_arrow/interop/README.md) with the independent peer. The peer never consumes Zf objects.

**AI suggestion** PROPOSE FIX · applied and closed

**Justification** Only the ZdfArrow driver depends on Zf.

**Applied edit** [Slice 5](plan.md#5-verify-interchange-compatibility-and-cost)
uses native Zf columns in the ZdfArrow driver and exchanges Arrow IPC
streams and files with the independent peer.
