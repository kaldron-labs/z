# Repair plan for the shared native batch implementation

**2026-12-20 · Revised after [verification](repair_verification.md).**
This supplement to the [phase plan](plan.md) covers all 18 items in the
[drift report](2026-12-20_DRIFT_REPORT.md). Numbers follow the report in
reading order. The baseline is `616dc43ed` plus the working tree through
[Zdf phase 024](../../zdf/024_logical_extent/index.md).

## Scope and sequence

Two production changes are justified by the implementation. Remove the
temporary Arrow dictionary label array (2) and select Zdf destinations
once per Parquet export (9). The remaining work verifies contracts
and corrects the design record. Preserve native batches,
ordinal IPC fields, wire and disk formats, shard ownership, callback
lifetimes, the longest logical frame end and implicit nulls. Add no
catalog markers, extra saves per insert, retry snapshots or compatibility
shims.

**Production contracts govern tests.** Derive checks from the agreed
behavior and the implementation. When legacy expectations conflict with
a production contract, update, replace or delete those tests. Fixture
names, organization, helpers and injected faults impose no implementation
requirements. Never change a production API, validation rule, ownership
model or hot path to accommodate a fixture. If an observation differs
from the contract, identify the cause before choosing a repair.

| Slice | Report items | Required evidence |
| --- | --- | --- |
| C · Dictionary growth | 2, 3 | Growth preserves earlier versions without a temporary label array or copying prior label bytes. |
| E · Parquet export | 9 | One destination selection per stored series across all fills, with unchanged range guarantees. |
| A · Parquet imports | 1, 5, 6, 7, 12 | Correct source coordinates, writer error reporting and mode mapping. Document the Zdb boundary. |
| D · Batch ownership and Arrow metadata | 10, 11, 17 | Batch storage remains valid through completion and both IPC formats preserve metadata. |
| F · Design reconciliation | 14, 15 | The active design describes scalar selection and codec-specific block storage. |

E, A and D can proceed independently. Apply D's ownership rules from the
outset. Update active design text with each slice, preserving dated
reports and historical decisions. Record passing evidence or outstanding
work by item in [implementation.md](implementation.md).

**4. Exclude dictionary interchange.** [Mapping refresh](../../../zdf_db/src/ZdfDBTable.cc#L460)
takes the current column and [range conversion](../../../zdf_db/src/ZdfDBTable.cc#L488)
uses its labels. No defect was established at this boundary. The repair
requires no dictionary reset, index reassignment or Zdf persistence scenario.

**8, 13. Retire the separate measurement slice B.** Allocation and
ownership accounting belong to the framework. Use existing `ZmHeap`,
`ZmVHeap`, [Ztc heap telemetry](../../../zm/src/ZtcHeap.hh#L36),
[hash telemetry](../../../zm/src/ZmHash.hh#L1192) and memory diagnostics
when investigating allocation or release. No Arrow accounting layer,
expanded heap matrix or registry census is required. This supersedes
the corresponding measurement requirements in the phase plan. Record
both items as scope decisions. Verify retained data in C and check for
leaks at final handoff.

**16, 18. Exclude temporal conversions.** Neither production change
affects `ZuTime` or `ZuDateTime` arithmetic, Zdf timestamp optionality
and epoch handling, or Arrow temporal mappings. No changes or additional
verification are needed for these paths.

## C · Dictionary growth

**2. Eliminate temporary label descriptors.** Share checked offset and
payload access with [text conversion](../../../zdf_arrow/src/ZdfArrowConvert.cc#L74).
Remove the [temporary suffix](../../../zdf_arrow/src/ZdfArrowDictionary.cc#L82).
Check combined count before decoding, then validate only the incoming
suffix. Check offset width, order, bounds including null slots, UTF-8
for present text, normalized byte extent including the prior total and
[declared null count](../../../zdf_arrow/src/ZdfArrowConvert.cc#L405)
before mutating shared storage. Count presence during conversion. Never
rescan the prefix or revalidate checked values.

Use incoming offsets directly where possible. If normalization needs
temporary offsets, use [`ZtScratch` with a named heap fallback](../../../docs/framework.md#storage-and-lifetime).
Skip physical bytes of null labels. Avoid packing an intermediate payload.
Copy each new label directly into stable owned blocks and form its final
span once the bytes are stable. Reuse unused descriptor capacity. On
exhaustion double capacity or grow to the required count, sharing prior
blocks. Publish a fixed-length version only after success.

**3. Acceptance for item 2.** Append distinct labels one at a time
until both byte-block allocation and descriptor capacity growth occur.
Retain an earlier published version across each boundary. Verify its
length, label values and byte addresses remain unchanged and the new
version exposes the complete sequence. Confirm the decoder constructs
only final spans and copies prior descriptors only when capacity grows.

## E · Parquet export

**9. Reuse bound Zdf destinations.** [Parquet export](../../../zdf_pq/src/ZdfPqWrite.cc#L465)
owns the same arrays across sequential 32-row fills. Factor the native
selection in [ReadJoin::bind](../../../zdf_db/src/ZdfDBRead.cc#L468) into
shard-local [ReadColumns](../../../zdf_db/src/ZdfDBRead.hh#L91) state scoped
to that export and frame. Select series, destination types, fill and
publish functions once. Pass the state through a narrow Zdf range-read
entry point. Preserve ordinary one-shot reads. Exclude global caching,
arbitrary array replacement, concurrent use and cross-frame reuse.

Capture the end once. Use bound typed operations to refresh writable
extents and reset published lengths, including the short final fill.
Charge reusable descriptors once and release them on every terminal
path. Keep [positions and delivery pins](../../../zdf_db/src/ZdfDBRead.cc#L554)
charged per join. Preserve revision, retention, error and pin checks,
[shift rejection](../../../zdf_pq/src/ZdfPqWrite.cc#L454) and shard yields.
No pointers may outlive their owners.

Verify that each stored series binds once per nonempty export and
that refresh performs no type selection. Constants bind only in the
exporter. Exercise multiple full fills and a short final fill.

Verify reopened output, implicit nulls, a one-row tail, failure on a
shift between fills, budget rejection and full release. Only destination
selection becomes independent of fill count. Each fill still performs
per-series work including [insertion checks](../../../zdf_db/src/ZdfDBRead.cc#L24).

## A · Parquet imports

**1. Verify source coordinates.** The setup defect is unsupported by
the source trace. [Import](../../../zdf_pq/src/ZdfPq.cc#L614) initializes
the group and row to `Missing` and `MaxOffset`, with `m_first` zero.
[Reader::next](../../../zdf_pq/src/ZdfPqRead.cc#L654) supplies coordinates
before decoding pages. EOF drains the writer. No setup change is planned.
For missing files, duplicate positions and invalid mappings verify event,
path, zero submissions, `row == Zdf::MaxOffset` and `group == unsigned(-1)`.
Distinguish real failures at group zero, row zero and in a later group.

**5. Check the Parquet error report.** Start at the [Zdf writer result](../../../zdf_db/src/ZdfDBTable.cc#L752).
Trace [writerIssue](../../../zdf_pq/src/ZdfPq.cc#L522) and
[drained](../../../zdf_pq/src/ZdfPq.cc#L571) against the [load contract](../../../zdf_pq/README.md#load-progress-and-restart).
Confirm a single completion preserves the first error, path, frame key,
reported block, mapped field and writer progress. Without an attributable
source position, row and group stay unknown. No source batch needs to
survive for diagnostics. Record the trace. No new fault injection or
storage test is required.

**6. Document writer completion.** Correct the historical stop instruction
in the [active design](plan.md#block-save-recovery) and phase index.
[Zdf's SaveDrain](../../../zdf_db/src/ZdfDBColumn.hh#L1926) defers writer stop
completion until outstanding save owners release. Cite the [existing
evidence](removals.md). Leave callback scheduling and persistence to Zdb.

**7. Verify mode binding by field name.** [Import](../../../zdf_pq/src/ZdfPq.cc#L218)
selects source modes in destination order. Reverse two compatible stored
series, assign opposite input modes and repeat with the modes swapped.
Derive expected slots by field name independently. Observe the actual
destination, source and mode at acquisition under `Zdf_TEST` and verify
reopened values. Supported inputs can yield identical values in both
modes. Verify default modes and rejection of wrong counts and invalid
modes without extending supported input types.

**12. Reference the storage contract.** Zdb owns backend failure handling,
durability and recovery. Replace the blanket atomicity claim with a link
to the [storage contract](../../../zdf_db/README.md#storage-and-caching).
Check that the active design limits positional replay to known appends
under the ordered persistence assumption. Historical inserts are excluded.
No Zdb recovery work or backend failure experiments belong in this repair.

## D · Batch ownership and Arrow metadata

**11. Respect batch ownership.** Apply the [allocation contract](round_4/goldfish_review_report.md#11-state-the-lifetime-of-caller-supplied-batch-headers)
to all new or revised asynchronous cases. Replace surviving local and
stack-derived batch headers with heap objects owned by `ZmRef<ZfVBatch>`.
Check the three [persistence headers](../../../zdf_db/itest/zdfpersistencetest.cc#L1970)
across seed, resume and readback. Verify header, backing owner and borrowed byte lifetimes
through completion and error exits. Leave production retention unchanged.

**10. Preserve ordinal names.** For streams and files verify the empty
name, two distinct `price` columns and a unique field by ordinal. Under
the [consumer contract](../../../zdf_arrow/README.md#opening-from-a-layout) only one match
permits name-based mapping. Where an actual consumer maps names, verify
rejection of missing and ambiguous names and selection of the unique
slot. If none exists, document that boundary and verify the metadata
exposes zero, two and one matches respectively. Do not invent a resolver
or add IPC uniqueness checks.

**17. Verify copied metadata.** Document the common stream and file
contract. Release the opening layout and overwrite names and key/value
storage before delayed acknowledgement. Verify original metadata with
schema-only output, records from new storage and the file footer.
Include both outputs whenever either writer changes.

## F · Reconcile the design

**14. Describe native scalar selection.** Update the [scalar exclusions](plan.md#zdf-positional-writes-and-load-migration)
for [Zdf phase 022](../../zdf/022_native_appends/index.md). Describe
[FrameWriter](../../../zdf_db/src/ZdfDBTable.hh#L625) eligibility, acquisition-time
selection and runtime fallback. Successful staging calls each getter
once before dispatch. A conversion failure stops staging before dispatch.
Verify both paths, write order, failure and live delivery.

**15. Describe codec-specific block entries.** Update estimates using
[BlkCache and BlkT](../../../zdf_db/src/ZdfDBBlk.hh#L149). Confirm the
[size assertions](../../../zdf_db/src/ZdfDBBlk.hh#L313) for 32-byte general,
24-byte timestamp and float, and 16-byte direct entries. Verify endpoint
lookup, cache ownership and persisted compatibility through compression
and restart. Keep the current layouts and wire format.

## Verification and closure

Builds and runtime checks remain deferred at the user's request. When
execution resumes, review each slice against the [engineering guidelines](../../../docs/guidelines.md),
[audit rules](../../../skills/audit/SKILL.md) and [testing guidance](../../../docs/testing.md).
Check named heaps, callback lifetimes, dispatch, unnecessary copies and
failure paths. Resolve discrepancies against the production contract.

1. Reuse `build/clang-debug` with `Z_DF_TEST=ON` for incremental checks.
   Verify dictionary growth for C. Run Zdf and ZdfArrow suites for D,
   including plain IPC and both codecs. Run Zdf and ZdfPq unit and
   persistence suites for E and A with binding probes enabled.
2. At final handoff follow the [recorded build and peer commands](implementation.md#final-checks)
   for dependents, examples, Zf, all affected suites, Arrow and Parquet
   interoperability and installed consumers. Verify the AAPL fixture
   where required. Confirm the behaviors documented in F.
3. Meet [build acceptance](../../../docs/build.md#acceptance). The debug
   cache has `Z_ASAN=OFF`. Run the affected suites separately under
   [Clang ASan with leak detection](../../../docs/testing.md#build-and-run)
   with the relevant test controls enabled. Reserve Valgrind Memcheck for
   corruption diagnosis and final leak and ownership checks. Include
   dictionary growth, cancellation, batch ownership and export teardown.
   Require successful runs without memory errors or leaks.
4. Reconcile all 18 items with the dated report, including the scope
   decisions for 4, 8, 13, 16 and 18. Record commands, results and evidence
   for disproved premises. Verify links and run `git diff --check`.
   Close each in-scope item only after its applicable checks pass,
   including behavior underlying documentation corrections.
   Skipped required cases stay pending. Historical passes do not close
   new work.
