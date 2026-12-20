# Implementation plan verification · 2026-12-20

Reviewed the [implementation plan](plan.md) against [verify-plan](../../../skills/verify-plan/SKILL.md)
and the working tree at `91360692d` with local changes. This is a separate
check after the completed four-round review. The observations below
distinguish design gaps from costs already present in the code.

## Changes made during verification

* **Dictionary growth.** [`appendLabels`](../../../zdf_arrow/src/ZdfArrowDictionary.cc#L16)
  allocates a combined offset array and payload, then copies both prefixes
  for each delta. With one fixed-size label per delta, total copying grows
  quadratically. The [revised plan](plan.md#arrow-dictionary-updates)
  builds labels in owned `ZtArray` blocks using offsets. Published views
  pin stable bytes. Geometric growth moves descriptors only when capacity
  runs out. The acceptance check requires zero prior payload bytes copied
  and linear total descriptor work, including with earlier batches retained.
* **Allocation.** [Named heaps](plan.md#heap-identification) apply to every
  dynamic allocation made by the planned Z code. Verify the concrete
  allocator behind each owning type, alias, capture and scratch fallback.
  [Arrow's buffer balance](../../../zdf_arrow/src/ZdfArrow.cc#L43) covers
  only its own buffer owners. Use [heap telemetry](../../../zdf_arrow/itest/zdfarrowheaptest.cc#L14)
  to include the new arrays.
* **Acceptance.** Each [implementation slice](plan.md#detailed-implementation-plan)
  requires passing results. A skipped required case remains unverified.
  Legacy tests impose no design requirements.

## Findings resolved in the implementation plan

All three findings are closed at the design stage. Runtime acceptance
checks remain part of implementation.

### 1. Preserve dictionary information before the first record

The original [reader metadata](plan.md#arrow-native-batches-and-borrowed-views)
gave a name, logical type, ordering and keys. An ordinary UTF-8 field
and an unordered dictionary of UTF-8 labels can have identical values
for all four. The [current field](../../../zdf_arrow/src/ZdfArrow.hh#L55)
distinguishes these cases. A schema-only input has no batch from which
the application can recover the missing index type.

**Resolution.** The [revised metadata](plan.md#arrow-native-batches-and-borrowed-views)
includes `FieldMeta::indexType`. Direct fields use `-1`. Dictionary fields
use the integer vector code for the [bound width and sign](../../../zdf_arrow/src/ZdfArrowWire.cc#L159).
Opening spans determine the writer's index type. Schema-only stream and
file checks distinguish direct text and unordered UInt8 and Int16
dictionary text before any record.

### 2. Bind dictionary slots once

[`find`](../../../zdf_arrow/src/ZdfArrowDictionary.cc#L10) scans dictionary
entries for [each encoded column](../../../zdf_arrow/src/ZdfArrowDictionary.cc#L96).
For D independent dictionaries ordered like the columns, this takes
D(D + 1) / 2 ID comparisons per batch. The [schema reader](../../../zdf_arrow/src/ZdfArrowWire.cc#L165)
also scans prior fields for shared IDs. The revised payload ownership
alone leaves both scans possible.

**Resolution.** The [reader](plan.md#arrow-dictionary-updates) follows
[Zdf’s dictionary hash](../../../zdf_db/src/ZdfDBString.cc#L21). A named
`ZmHashKV<int64_t, unsigned, …>` maps sparse wire IDs to shared slots at
binding and routes each dictionary message with one lookup. Columns read
their slots directly. The acceptance check requires zero ID lookups in
the record loop. Writers use ordinals. A separate load-local hash indexes
[Parquet positions](plan.md#zdf-positional-writes-and-load-migration)
once, with one cursor lookup per key run.

### 3. Avoid a separate validity pass on converted columns

The [current decoder](../../../zdf_arrow/src/ZdfArrowConvert.cc#L264)
counts set bits one row at a time before conversion. The conversion
loop reads the same bits.

**Resolution.** The [decoder plan](plan.md#arrow-native-batches-and-borrowed-views)
counts source nulls during the existing value loop and compares the
count once before delivery. Only raw paths without a value loop use a
bulk bitmap count. Checks cover missing bitmaps, padding, count errors
and sentinel collisions in both read modes, with no conversion prepass.

## Scope, API and naming

The native batch boundary, frame-owned semantics, per-column `ConvMode`
and `DFReadFn` naming are consistent. The [tuple Boolean adapters](plan.md#native-zf-columns)
have their own scope. Native I/O needs the logical Boolean distinction,
but none of its loops requires tuple getters, setters, printing or scanning.
Keep that work independent of the bulk path. No additional validators,
recovery APIs or performance thresholds are proposed.

## Verification evidence

* Clang 21 accepted the proposed dictionary and Parquet aliases with
  compile-time checks of all five `HeapID` types against the configured
  Clang debug headers. A second syntax check accepted the dictionary
  hash and its `findPtr` and `add` calls, the string and integer vector
  codes and the hash and node IDs for both lookups. These checks cover
  declarations and type selection only.
* `scripts/zverify` passed 10,680 checks across 267 files when invoked
  on the 61 existing C++ paths named in the plan. The parser reported
  syntax recovery in some files. Its [array rule](../../../tools/zverify/syntax-rules#L75)
  covers only part of the allocation surface. A passing scan cannot
  establish runtime allocation coverage.
* The implementation, allocator measurements, CTest suites and
  interoperability runs remain pending. The [milestone constraints](../../../skills/build-and-test/SKILL.md)
  keep this plan on the configured Clang debug build. It has `Z_DF_TEST`
  enabled and `Z_ASAN` disabled. Record [sanitizer verification](../../../docs/testing.md#build-and-run)
  separately from ordinary debug results under the [build acceptance rules](../../../docs/build.md#acceptance).
