# 020 · WriteSeries bulk writes

The [concept brief](concepts_brief.md) records the proposal and findings
from seven independent reviews of the [working hypothesis](hypothesis.md).
The first consumer is the [Parquet importer](../../../zdf_pq/README.md).
Arrow integration is a possible second use.

The [conversion rules](conversions.md) map external values to Z fields
and Z fields to Zdf series. The [range rule for all Zdf exports](conversions.md#range-handling-for-all-zdf-exports)
defines the runtime choice of `Clamp` or `Null`. Bulk reads, writes and
adapters share [`Zdf::DFIOContext`](conversions.md#shared-operation-context)
for `inRows`, `outRows` and `error`. It inherits `rounded`, `clamped`,
`nulled` and `zeroed` from `Zdf::SeriesIOContext`. [`Zdf::DFReaderContext`](plan.md#bulk-reader-context)
adds the logical resume offset `next`. The dataframe writer owns a
[`Zdf::DFWriteContext`](plan.md#bulk-write-context)
that extends `DFIOContext` with retry coordinates and failure details. The
application can inspect it by const reference and retry on the same handle.
[Worked examples](examples.md#bulk-operation-contexts) show
progress on failure. [Other examples](examples.md) cover follower
delivery, native nulls, decimal rescaling, duplicate ordering and partial failures.

The [live reader decisions](live_readers.md) refine the brief and the paused
reader example. Only caught-up readers apply the insertion counter difference.
The record covers the December 10 series notification model, delivery of
in-order appends, scratch storage for direct String and Bytes callbacks,
and the scope of the series lock. The approved resolutions cover leaving
`Live` with a pending shift, counting physical positions in late-starting
columns and keeping bulk spans valid through completion. The [worked
cases](examples.md#followers-skip-late-insertions) give expected results.
For a complete tuple, the last series in the frame's append order triggers
delivery even when a projection omits it. All seven reviewers considered
this rule. The author approved the [responses to the review findings](concepts_brief.md#live-reader-review)
and finalized the live reader brainstorm. The implementation and checks are described below.

The [design and implementation plan](plan.md) covers Zdf and ZdfPq.
The [C++ declarations](plan.md#public-declarations) specify the writer,
reader and Parquet interfaces. The [heap inventory](plan.md#storage-and-callback-heaps)
identifies callback and buffer owners and limits scratch to synchronous use.
It covers Zdf field conversions,
the switch to bulk writes in `ZdfPq::load`,
[range handling in Parquet saves](plan.md#apply-the-zdf-export-rule-to-parquet-saves),
[restarting at a failed row](plan.md#restart-at-the-failed-row)
and the results readers should see across batch boundaries.
The [alternatives](plan.md#alternatives-considered) explain
the decisions and identify the row-based comparisons to measure.
The [detailed implementation plan](plan.md#detailed-implementation-plan)
lists affected files, test cases and verification milestones.

The first [implementation readiness review](implementation_readiness_report.md)
identified five blocking issues, including recovery after a partial
insert and the scope of Parquet dictionary support. After checking
[default writers and published files](parquet_dictionaries.md), we
updated the [load plan](plan.md#load-parquet-columns) to accept numeric
and timestamp dictionaries, including a switch to PLAIN within a chunk.
The [save plan](plan.md#choose-the-output-encoding) also covers
dictionary output. Choose the smaller stored pages for
each column in each group within the [existing row limit](parquet_dictionaries.md#dictionary-size).
The [annotated findings](goldfish_review_report.md) record the resolution
of all 26 observations in the plan. The [native field mappings](plan.md#1-align-native-fields-projections-and-the-serial-reference)
apply to both serial and bulk writes.

## Text input and output

Q17 removes `CString` handling from [frame constants](../../../zdf_db/src/ZdfDBStore.cc#L382)
and [Parquet export](../../../zdf_pq/src/ZdfPqWrite.cc#L179).
Use `String` with explicit byte lengths. The [store test](../../../zdf_db/test/ZdfDBStoreTest.cc#L481)
covers rejection. The Zdf and ZdfPq unit and integration suites and
the Apache Parquet interoperability suite passed in Clang Debug.
The initial readiness check used temporary headers. The verification
below uses the implementation and installed SDK.


## Implementation

[DataFrame](../../../zdf_db/src/ZdfDBTable.hh) binds a finished vector schema once
per writer. Its mapping resolves source fields and getters in destination
order. Each submission refreshes borrowed views. The writer processes at
most 32 source rows per turn, placing late timestamps by lower bound.
The [writer test](../../../zdf_db/test/ZdfWriteColumnTest.cc) splits a
39-row sequence at every boundary and checks the six-row duplicate case.
A saved context records the original rank and logical count. Recovery
checks each component end before deciding which fields still need editing.

The [reader](../../../zdf_db/src/ZdfDBRead.cc) tracks logical progress independently
of physical movement. Each direct selection retains bytes through delivery.
See the [Zdf contract](../../../zdf/README.md) for borrowed spans, limits
and retry lifetimes.

[ZdfPq](../../../zdf_pq/README.md) decodes page-bounded batches with
logical-width integer fields. The exporter reads full-width values and
applies the chosen range mode before comparing the stored sizes of PLAIN
and dictionary pages. The [wire tests](../../../zdf_pq/test/ZdfPqWireTest.cc)
exercise numeric dictionaries and transitions to PLAIN.
The [export measurements](export_measurements.md) compare selection with
PLAIN for repeated and unique columns under each codec.

## Verification environment

The selected build was `build/clang-debug` with Clang 21.1.8, CMake 4.2.3,
Ninja, `Z_DF_TEST=ON`, SQLite and the Apache Parquet peer. The downloaded
25,673-byte [AAPL sample](../006_parquet/mapping.md#the-aapl-input) matched
the pinned SHA-256
`4c71b06b49a83c964db738632b9e6c96243e3c1df4f07558ab3618a252fe8c4d`.

### Shard read limits

The [held-fill test](../../../zdf_db/test/ZdfOpenFailureTest.cc) overlaps two
1,024-row reads using 4,093-byte values. It charges retained payloads
and descriptors until the consumers return.

| Distinct selections per read | Peak charged bytes | Peak outstanding fills |
| ---: | ---: | ---: |
| 1 | 8,415,536 | 2 |
| 32 | 269,297,152 | 64 |

The wide case sets the defaults for `readBytes` and `readFills`.
Both reads succeeded at the measured limits and with either limit
raised by one. Reducing either limit by one with the other held fixed
gave one error. Every case drained to zero, including cancellation
with held fills.

[Writer measurements](writer_measurements.md) cover 24 configurations
with two or sixteen fields, ordered or late input, and a live follower
enabled or disabled. Each case uses the same normalized source and checks
the final data. The timings are Debug diagnostics.

[Parquet import measurements](import_measurements.md) cover the same
24 configurations from file open through writer drain. The 16-series
fixture made 1,600 vector getter calls for 3,200 rows, compared with
51,200 scalar getter calls in each row-based control.

### Verification and audit

The audit used the [verification skill](../../../skills/verify-implementation/SKILL.md)
against local baseline `425f6133e`. The checkout already contained the
phase documents and changes excluding C strings. The following repairs
came from tracing the new paths and checking them with the fixtures.

| Trigger | Repair and evidence |
| --- | --- |
| Reacquiring writers or delivering nested direct values after moving arrays | [Writer drain and staging](../../../zdf_db/src/ZdfDBTable.cc) clear moved-from shadows. The writer tests interrupt each field twice and repeat acquisition with a saved context. |
| An inline retry fails coverage again | Failed completions return through the shard queue. The writer test checks 100 retries and verifies another task can run. |
| Explicit insert at the end followed by recovery or failed stop | Recovery rechecks ordered neighbors. A tail append receives local completion credit on drain. The writer test checks a descending key and an injected stop error. |
| A projected follower flushes across an incomplete append or stops while waiting | [Joined readers](../../../zdf_db/src/ZdfDBRead.cc) bound replay by the final component and release queued callbacks and delivery storage. Float and direct-reader cases check publication and cancellation. |
| The decoder encounters a bad dictionary index on a batch boundary | [Import](../../../zdf_pq/src/ZdfPq.cc) keeps the decoded key and earlier outcomes on that row. Both batch splits report the same issue. Page growth releases the previous storage before allocation. |
| An insertion changes ranks during a multi-batch save | [Export](../../../zdf_pq/src/ZdfPqWrite.cc) checks for changed starts and edit counts and discards the temporary file. The persistence driver inserts at rank zero after the first 32 rows. |
| Repeated scans of previously bound columns | Projected duplicate checks use indexed scratch. The loader uses schema lookup to restore stored field order on a key switch. |

Both Zdf CTest suites and all three ZdfPq suites passed, including the
SQLite scenarios and Apache peer. Raw, Snappy, LZ4_RAW and Zstd ran.
The additional verified AAPL persistence run passed. All five
[example invocations](../../../zdf_db/example/README.md) passed. The
instrumented store test also passed with `ZDF_FAIL_CATALOG=1`.

A fresh install passed `installed-df` with CMake package discovery and
pkg-config, each with `ZDF_LIBDIR` unset and then pointing at the installed
plugins. Valgrind ran with origin tracking, full leak checks and a failing
exit code on errors. The writer, loader, float follower, dataframe and
focused direct-reader tests reported zero errors and zero definite or
indirect leaks. The focused run used `ZDF_TEST_DIRECT=1` in
`ZdfOpenFailureTest`. The full 32-column sizing workload ran under CTest.

Recovery assumes the caller resubmits the same input without intervening
writes. Equal logical ends cannot certify the content of an independent
manual repair. The measurements report source-buffer counts per case
and process-wide heap peaks separately. No Release speed claim is made.
