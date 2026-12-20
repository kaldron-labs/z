# Repair plan verification · 2026-12-20

**Review of the original proposal.** The [revised plan](repair.md) incorporates these findings. Runtime verification remains pending.

Reviewed all 18 [drift observations](2026-12-20_DRIFT_REPORT.md)
and the [repair plan](repair.md) with [verify-plan](../../../skills/verify-plan/SKILL.md)
against `616dc43ed` plus the working tree through Zdf phase 024.
The source supports two production changes, removing temporary Arrow label
descriptors (2) and reusing Zdf destination bindings during Parquet export
(9). The other items concern evidence, fixture ownership or
documentation. A failed check alone does not identify a production defect.

The implementation and agreed contracts determine the checks. Replace or
discard fixtures freely, including ones the plan says to keep. Preserve
the behavior being verified. No production or test changes were made.

## Findings addressed in the revised plan

### Scope correction · 16, 18 · Exclude temporal conversions

Neither dictionary growth nor destination binding reuse changes timestamp
optionality or duration conversion. The proposed independent mask check
also assumed a distinction that [factory construction](../../../zf/src/ZfTuple.cc#L149)
and [catalog loading](../../../zf/src/ZfSchemaData.cc#L517) normalize away.
No temporal implementation or fixture work belongs in this repair.

### Scope correction · 5, 6 · Start at the writer result

The proposed rollover injection crosses the scope of [Parquet import](repair.md#a--parquet-imports).
[Series::saveFailed](../../../zdf_db/src/ZdfDBStore.hh#L352) invalidates the
frame and schedules database failure. Zdb handles backend failure and
recovery. Trace how [Import](../../../zdf_pq/src/ZdfPq.cc#L522) translates
the writer result into one load report. Document when Zdf completes
writer stop using [existing evidence](removals.md). Neither task requires
a new storage failure scenario.

### Medium · 2, 3 · Verify dictionary growth

Growth is the acceptance check for the [descriptor optimization](repair.md#c--dictionary-growth).
Extend a dictionary across block and descriptor capacity boundaries.
Verify that earlier versions retain their original lengths, values and
label byte addresses while the current version gains each new label.
Check that [decoding](../../../zdf_arrow/src/ZdfArrowDictionary.cc#L82)
constructs only final spans and copies prior descriptors only on growth.

### Scope correction · 8, 13 · Use framework diagnostics

The original review overreached by proposing separate Arrow allocation
and owner accounting. [Ztc heap telemetry](../../../zm/src/ZtcHeap.hh#L36)
and [hash telemetry](../../../zm/src/ZmHash.hh#L1192) already report
allocator and registry activity. Use those facilities and the final
memory checks for diagnosis.

### Medium · 9 · Scope destination reuse to one export

[Export](../../../zdf_pq/src/ZdfPqWrite.cc#L465) changes the writable
length on the same arrays. [ReadJoin::bind](../../../zdf_db/src/ZdfDBRead.cc#L468)
reselects the series and destination types every fill. Keep the state
local to one frame and one sequential export. A general facility for
swapping arbitrary output arrays, concurrent fills or cross-frame reuse
has no demonstrated caller. Do not expand the API to manufacture those cases.

Bind once, refresh the actual writable extent, and keep [position and pin
charges](../../../zdf_db/src/ZdfDBRead.cc#L554) per join. Verify that destination type selection
occurs once per stored series and never during refresh. [Shift detection](../../../zdf_pq/src/ZdfPqWrite.cc#L454)
also calls [inserted()](../../../zdf_db/src/ZdfDBRead.cc#L24) per series.
Keep the range check and limit the performance claim to destination
binding. Require unchanged output, failure and budget release behavior.

### Medium · Closure omits the sanitizer run

The [recorded final checks](implementation.md#final-checks) cover Clang
Debug and selected Valgrind runs. The current cache has `Z_DF_TEST=ON`
and `Z_ASAN=OFF`. Include the separate [Clang ASan and leak detection
run](../../../docs/testing.md#build-and-run) required by
[build acceptance](../../../docs/build.md#acceptance). Select ownership
and failure paths actually changed for final Memcheck, including dictionary
growth and Parquet export teardown. A skipped required check stays
pending. Historical results cannot close new work.

## Remaining scope

| Items | Source-based disposition |
| --- | --- |
| 1 | The [import initializer](../../../zdf_pq/src/ZdfPq.cc#L614) sets both unknown markers. Setup errors precede the first read and add zero. [Reader::next](../../../zdf_pq/src/ZdfPqRead.cc#L654) assigns coordinates before page decoding. EOF takes the drain path and [writerIssue](../../../zdf_pq/src/ZdfPq.cc#L522) leaves them unknown without a source position. No setup fix is justified. |
| 4 | [Refresh](../../../zdf_db/src/ZdfDBTable.cc#L460) takes the current column and [range](../../../zdf_db/src/ZdfDBTable.cc#L488) reads its current labels. No interchange defect was established. Exclude item 4 from the repair. |
| 7 | [Import](../../../zdf_pq/src/ZdfPq.cc#L218) selects modes by source slot in destination order. Check that boundary by name. No new conversion or supported Parquet type is needed. |
| 10, 17 | [Arrow metadata](../../../zdf_arrow/README.md#opening-from-a-layout) preserves duplicate names by ordinal. Uniqueness belongs to a consumer explicitly requesting a name. Avoid adding a lookup API or testing a resolver invented only for the fixture. Verify copied metadata through both outputs regardless of fixture location. |
| 11 | The [allocation decision](round_4/goldfish_review_report.md#11-state-the-lifetime-of-caller-supplied-batch-headers) applies to surviving asynchronous batch headers. Keep backing storage alive independently of header ownership. |
| 12 | [Storage recovery](../../../zdf_db/README.md#storage-and-caching) assumes ordered persistence. The [SQLite evidence](recovery_checks.md) supports compensation for ordered cuts and demonstrates the limit under selective rejection. Keep historical insert recovery outside positional replay. |
| 14, 15 | Document [scalar selection and fallback](../../../zdf_db/src/ZdfDBTable.hh#L625) and [codec-specific sizes](../../../zdf_db/src/ZdfDBBlk.hh#L313). Getter staging stops on failure. No representation or wire change is needed. |

Static review only. Builds, runtime checks, interoperability and
memory checks remain pending under the [execution deferral](repair.md#verification-and-closure).
