# 001 · Shared native batches for ZdfArrow and Zdf

**Review concluded on 2026-12-20.** The author ended the [implementation
plan](plan.md) review after four rounds with no open findings. The loop
ended before two consecutive clean rounds. The [execution record](implementation.md)
tracks implementation and runtime verification. See the [removal audit](removals.md)
and [recovery experiments](recovery_checks.md) for the code paths checked
and the storage failure model.

The [December 20 drift report](2026-12-20_DRIFT_REPORT.md) identified
18 follow-up items. The [revised repair plan](repair.md) focuses on
dictionary decoding and Parquet destination binding. Following the
[review](repair_verification.md), it leaves allocation accounting to the
framework and backend recovery to Zdb. Checks follow production contracts.
The [repair results](implementation.md#repair-verification) cover all
18 dispositions, debug and sanitizer runs, and the
[export annotation fix](../../zverify/011_export_annotations/index.md)
that restored checks inside exported classes.

The [original hypothesis](batch_hypothesis.md) led to a shared
[`ZfVBatch`](../../../zdf/src/ZdfTable.hh#L99) with just `rows` and
`columns`. Logical fields stay in the dataframe and format adapters. Bulk reads and writes use native spans and select
types once per column.

The subsequent [plan verification](verification.md) covers scope, APIs,
runtime costs and acceptance checks. The author required
[identified heaps](plan.md#heap-identification) for all dynamic allocations
and [incremental Arrow dictionary growth](plan.md#arrow-dictionary-updates).
Build labels in owned `ZtArray` blocks using offsets and publish spans
over stable bytes. A delta never recopies existing label bytes.

All three verification findings are resolved in the plan. Readers expose
the index type before the first record, hash dictionary IDs at binding
and on updates, and count source nulls during conversion. The record
loop uses bound slots directly. Parquet loads index starting positions
once per load.

The [fourth implementation readiness review](round_4/goldfish_review_report.md)
used [56 verified inputs](round_4/inputs.md), including the
[saved Parquet specification](round_4/parquet_encodings.html). All three
reviewers completed. All 20 findings from their 34 observations are resolved.
[Finding 1](round_4/goldfish_review_report.md#1-select-the-adjustment-mode-when-acquiring-a-writer)
is closed. The [plan](plan.md#zdf-range-writes) binds `ConvMode` per
column for native writes and Parquet load and save.
[Finding 2](round_4/goldfish_review_report.md#2-distinguish-a-new-parquet-append-from-a-retry)
is closed. Parquet loads accept `LoadOptions::positions` and default
omitted keys to the frame's `count()`.
[Finding 3](round_4/goldfish_review_report.md#3-settle-an-abandoned-block-save-exactly-once)
is closed. The Zdf completion callback records the result and its
destructor initiates cleanup for every save.
[Finding 4](round_4/goldfish_review_report.md#4-specify-saga-registration-table-access-and-identifiers)
is closed. Register eight block-save types, expose Zdb's cached phase
tables to derived sagas and allocate save IDs from Zdf's atomic counter.
[Finding 5](round_4/goldfish_review_report.md#5-bound-the-queue-of-rolled-blocks)
is closed. Restore direct cached block access at rollover. The
[`SaveDrain` owner](plan.md#block-save-recovery) defers Zdf writer stop
completion until outstanding saves release. The
[stop ordering audit](removals.md#stop-ordering) records the reverse-order
fixture. Zdb owns callback scheduling and persistence.
[Finding 6](round_4/goldfish_review_report.md#6-make-crash-fixtures-observe-the-persisted-state)
is closed. The plan drops the saga crash test and retains Zdf and
Parquet positional retry coverage.
[Finding 7](round_4/goldfish_review_report.md#7-list-the-store-callers-and-run-each-changed-suite-at-its-checkpoint)
is closed. The plan lists each store caller and schedules Arrow, Parquet,
example and packaged consumer checks at the affected checkpoints.
[Finding 8](round_4/goldfish_review_report.md#8-deliver-completed-ranges-to-live-followers)
is closed. Bulk appends wake followers through `FollowCtrl::notify()`
when the final series advances the complete prefix.
[Finding 9](round_4/goldfish_review_report.md#9-distinguish-compiled-metadata-from-batch-object-operations)
is closed. [Native columns](plan.md#native-zf-columns) bind through
`ZfVArrayData`. Tuple reflection stays separate. This supersedes earlier
batch schema ownership decisions.
[Finding 10](round_4/goldfish_review_report.md#10-identify-the-direct-dictionary-producers-check)
is closed. Native producers supply valid dictionary indices. Negative
tests cover external imports.
[Finding 11](round_4/goldfish_review_report.md#11-state-the-lifetime-of-caller-supplied-batch-headers)
is closed as contested. The existing `ZmObject` allocation contract
covers `ZfVBatch`.
[Finding 12](round_4/goldfish_review_report.md#12-specify-progress-fields-and-which-adjustments-survive-failure)
is closed. Remove retry state from `DFWriteContext`. On writer failure,
count Parquet decode outcomes for exactly `outRows` rows and retain the
writer's actual per-value adjustments.
[Finding 13](round_4/goldfish_review_report.md#13-give-each-dictionary-version-a-definite-lifetime)
is closed. [Arrow writers](plan.md#arrow-dictionary-updates) track label
counts per ID and accept explicit whole-dictionary resets in streams.
Readers keep dictionary versions alive through `ZmRef`. Zdf writes
preserve [append-only symbol dictionaries](plan.md#dictionary-indices-across-formats).
[Finding 14](round_4/goldfish_review_report.md#14-choose-the-earliest-parquet-error-across-decoding-and-routing)
is closed. Parquet loads stop at the first error encountered and
preserve completed rows and their conversion counts. The approved
behavior determines which tests to keep, replace or delete.
[Finding 15](round_4/goldfish_review_report.md#15-complete-frame-visibility-during-an-ordinary-append)
repeats the settled frame visibility decision.
[Finding 16](round_4/goldfish_review_report.md#16-separate-return-value-tests-from-assertion-tests)
and [17](round_4/goldfish_review_report.md#17-consolidate-the-opening-lifetime-tests)
are closed as superseded by finding 9.
[Finding 18](round_4/goldfish_review_report.md#18-correct-two-writer-references-and-the-counter-assertion)
is closed. The plan corrects the writer reference, UInt128 error
description and adjustment counter assertion.
[Finding 19](round_4/goldfish_review_report.md#19-state-only-the-direct-parquet-lookup-rule-in-slice-4)
is closed. Parquet resolves indices directly against the chunk dictionary.
[Finding 20](round_4/goldfish_review_report.md#20-retarget-the-parquet-source-references)
is closed. Seven links now point to the relevant Parquet writer and
Zdf read declarations and checks.

The [third implementation readiness review](round_3/goldfish_review_report.md)
used [46 verified inputs](round_3/inputs.md). All 16 findings are closed.
[Finding 1](round_3/goldfish_review_report.md#1-state-what-must-be-true-before-replay)
is closed. Zdb recovers block save phases under the
[storage contract](../../../zdf_db/README.md#storage-and-caching).
Positional replay requires a known append and ordered persistence. [Finding 2](round_3/goldfish_review_report.md#2-complete-the-writer-migration-before-removing-the-old-api)
is closed. Slice 1 binds all fixed-width writers and updates batch
callers before the first checkpoint. [Finding 3](round_3/goldfish_review_report.md#3-locate-a-late-row-before-any-series-appends-past-it)
is closed. All series stop at the same late row and resume after Zdf
inserts it. [Finding 4](round_3/goldfish_review_report.md#4-preserve-exact-parquet-adjustments-on-a-failed-save)
is closed. Parquet writes directly to the destination and counts
rows and adjustments for each completely encoded range.
The [Zdf writer](../../../zdf_db/src/ZdfDBTable.cc#L110) now processes the indexed
timestamp first, otherwise the first indexed series, preserving the
relative order of the others. The [write order test](../../../zdf_db/test/ZdfWriteColumnTest.cc)
covers scalar writes, bulk appends and late insertion.

[Finding 6](round_3/goldfish_review_report.md#6-retire-insert-retries-separately)
retires insert retries. [Finding 7](round_3/goldfish_review_report.md#7-separate-the-failing-input-row-from-the-complete-prefix)
is closed. The plan counts replay coverage separately from new writes
and reports only known error coordinates. Required timestamps clamp to
the frame's epoch bounds in both modes. Optional values follow the bound
policy. [Finding 8](round_3/goldfish_review_report.md#8-define-the-native-dictionary-boundary-and-arrow-index-width)
is closed. [Dictionary indices](plan.md#dictionary-indices-across-formats)
match the external format, preserving Arrow width and signedness and
Parquet's packed page width. Never clamp an index. A valid external
index that collides with Z's null sentinel stays null and increments
the nulled count once. Source nulls add nothing.
[Finding 9](round_3/goldfish_review_report.md#9-keep-wide-parquet-save-values-until-export-policy-runs)
is closed. Parquet retains physical values until the export policy runs
and encodes only the returned prefix of each 32-row fill.
[Finding 10](round_3/goldfish_review_report.md#10-bind-the-scaled-writer-at-block-entry)
binds the scaled encoder at block entry in slice 1.
[Finding 11](round_3/goldfish_review_report.md#11-keep-original-arrow-names-separate-from-generated-field-ids)
preserves Arrow names by ordinal and rejects ambiguous name mappings.
[Finding 12](round_3/goldfish_review_report.md#12-report-calendar-overflow-before-a-present-instant-becomes-null)
is closed. A present Arrow date or timestamp that becomes a null
instant fails conversion at that row before delivery.
[Finding 13](round_3/goldfish_review_report.md#13-specify-what-keeps-arrow-schema-descriptors-alive)
is closed. Under the [revised ownership rule](plan.md#column-metadata-lifetime),
the writer copies Arrow field information and metadata at open.
[Finding 14](round_3/goldfish_review_report.md#14-give-each-delayed-read-case-one-expected-outcome)
distinguishes a successful read restart after insertion from a failed fill.
[Finding 15](round_3/goldfish_review_report.md#15-use-the-active-build-settings-at-the-milestone)
uses active build selections. Finding 16 remains closed because stored
data migration and backward compatibility are [non-goals](plan.md#non-goals).

All [11 findings](round_2/goldfish_review_report.md) from the
[second implementation readiness review](round_2/implementation_readiness_report.md)
are closed. [Round 4 finding 2](round_4/goldfish_review_report.md#2-distinguish-a-new-parquet-append-from-a-retry)
supersedes the zero-start decision. A new load appends at each frame's
extent. A retry uses the original positions. Count all accepted rows,
including late inserts handled by Zdf. Only known appends qualify for
positional recovery after interruption. Slice 1 now includes the writer and test
migrations required for the first checkpoint. [Arrow views preserve
read-only inspection](round_2/goldfish_review_report.md#6-preserve-read-only-arrow-inspection).
The [batch API](round_2/goldfish_review_report.md#7-define-batch-reads-writes-and-admission)
reads in frame order with `DFReadFn` and writes through `DFWriter::write`.
[Finding 8](round_2/goldfish_review_report.md#8-keep-purge-outside-the-delayed-fill-test)
keeps the post-purge retention test and removes the concurrent purge case.
[Finding 9](round_2/goldfish_review_report.md#9-distinguish-a-decode-batch-from-a-page)
clarifies the 32-row decode limit.
[Finding 10](round_2/goldfish_review_report.md#10-replace-the-old-missing-owner-expectation)
specifies constructor abort tests. [Finding 11](round_2/goldfish_review_report.md#11-normalize-signed-temporal-values-on-import)
requires normalized nanosecond components on import.
[Finding 5](round_2/goldfish_review_report.md#5-limit-frame-publication-requirements-to-dataframe-writes)
closed as contested. The [frame delivery decision](plan.md#zdf-range-writes)
uses the last series write in `DFWriter`'s fixed order to trigger readers.
Dataframe readers need no synchronization with independent series writers.

The [first implementation readiness review](implementation_readiness_report.md) found
open questions about schema ownership, Arrow writer binding and Parquet
consistency across reads in the [design and implementation plan](plan.md).
[Writer acquisition](goldfish_review_report.md#1-build-the-batch-schema-incrementally--blocker)
and [direct Arrow opening](goldfish_review_report.md#2-bind-the-wire-schema-before-writing--blocker)
now use native column layouts.
[Parquet validation](plan.md#4-load-and-save-runtime-parquet-layouts-by-range)
keeps cross-read checks on save. On load, stop at the first error
encountered and retain completed rows. Review items 3 and 13 are closed.
[Item 4](goldfish_review_report.md#4-define-the-failure-boundary--major)
is closed. Check ownership at construction, length during retention
sizing and dictionary indices during external decode.
[Item 5](goldfish_review_report.md#5-preserve-boolean-truth-and-nullability--major)
is closed. Boolean round trips preserve truth and nullability.
[Item 6](goldfish_review_report.md#6-represent-null-indexes-before-dictionary-arrival--major)
is closed. Dictionary-encoded storage always has a dictionary, even
when empty.
[Item 7](goldfish_review_report.md#7-preserve-native-input-checks--major)
is closed. Arrow checks inputs during conversion and accepts signed
duration remainders.
[Item 8](goldfish_review_report.md#8-keep-date-and-clock-values-distinct-from-durations--major)
is closed. Durations use `Time` and `TimeVec`. Dates and date/times
use `DateTime` and `DateTimeVec`.
[Item 9](goldfish_review_report.md#9-scope-destination-spans-to-one-read--major)
remains closed with a [revised decision](batch_hypothesis.md#column-capacity-decision--2026-12-19)
on 2026-12-19. [`ZfVArray::size`](plan.md#column-capacity-and-published-length)
records capacity in elements. Reads start with empty spans and publish
the filled length. Writes preserve both length and capacity.
[Item 10](goldfish_review_report.md#10-verify-progress-and-replay-after-a-bulk-append-failure--major)
is closed with a revised [positional write decision](plan.md#zdf-range-writes).
The writer reports progress and fails on error. After intervention a new
process replays the range against each recovered series end.
[Item 11](goldfish_review_report.md#11-define-the-comparison-before-migration--major)
is withdrawn and closed.
[Item 12](goldfish_review_report.md#12-bind-physical-conversions-outside-parquet-loops--major)
is closed. Bind Parquet conversions once per column and select input
encoding once per page.
[Item 14](goldfish_review_report.md#14-allow-a-short-final-page--nit)
allows short final Parquet pages of complete rows. Round 3 specifies
direct output and progress reporting on file errors.
[Item 15](goldfish_review_report.md#15-name-the-peer-exchange-format--nit)
specifies Arrow IPC streams and files for peer exchange. All 15 review
items from the first round are closed.

The plan covers the [technical plan](plan.md#technical-plan),
[alternatives](plan.md#alternatives-considered) and
[five implementation slices](plan.md#detailed-implementation-plan).
The author [removed the speedup requirement](plan.md#open-questions).
The author adopted the [Arrow representation recommendation](arrow_representation.md).
The [revised Arrow design](plan.md#arrow-reads-and-writes) uses
`ZfVArray` and `ZfVBatch` directly for native reads and writes.
Both writers open from a native layout and Arrow fields. Keys are optional. The wire
binding stays private to ZdfArrow. A separate borrowed view preserves
zero-copy inspection of compatible Arrow input.

The [approved concepts brief](concepts_brief.md) records the earlier
review. The author clarified the lifetime rule during drafting. A
`ZfVArray` owns its backing storage through `owner`. The bytes referenced
by string and binary descriptors can borrow callback scratch. The new
[`retain` operation](plan.md#retaining-borrowed-payloads) copies those
bytes into caller-supplied storage without changing the column owner.

The [dispatch notes](dispatch.md) distinguish scalar
calls from bulk operations on runtime schemas. The [capacity calculation](float_capacity.md)
records the earlier investigation. The adopted writer uses ordinary block
rollover without predicting capacity across series.
[`Zdf::SeriesIOContext`](../../../zdf/src/ZdfTypes.hh#L86) holds the four
per-value counts shared by Zdf, Parquet and Arrow. `Zdf::DFIOContext`
adds row counts and error. Arrow readers and writers expose `context()`.
The `zdf_arrow` module exports `Z::df_arrow` and depends publicly on Zdf.
The Clang debug build passed all eight selected Zdf, Arrow and Parquet
unit, integration and interoperability suites with the two context types.
See the [conversion rules](../../zdf/020_write_series/conversions.md#conversion-counters).

The original source baseline is `190bb7f65`. The working tree now uses native
batches, positional writes, timestamp adjustments and per-series progress.
The [execution record](implementation.md) distinguishes the historical
checks above from the migration results.
