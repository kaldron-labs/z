# Native integer series and codec histograms

The [plan](plan.md) is **approved for implementation**. The
[readiness review](implementation_readiness_report.md) has no open findings.
Work toward the [goal](goal.md) starts with
[shared series metadata](plan.md#1-share-metadata-across-the-existing-series),
followed by standalone `int128_t` series, dataframe bindings and consumer
verification. The codec and direct open changes below are already in place.

## Direct dataframe opens

[Store::openDF_](../../../zdf_db/src/ZdfDBStore.cc) starts each open directly
on its shard. This restores the scheduling used before `119510e15`.
The per-key waiters and their storage have been removed. The runtime
catalog, database-wide schema major check and active frame reuse remain.
[Callers](../../../zdf_db/README.md#opening-a-table) wait for the open
callback before reusing a key. [ZdfStoreTest](../../../zdf_db/test/ZdfDBStoreTest.cc)
opens distinct keys on two shards and then checks that a sequential
reopen returns the same frame with its original epoch.

The Clang Debug build of `zdf-unit-tests`, `zdf-integration-tests` and
`zdf-examples` passed. CTest passed all seven unit programs and twelve
SQLite scenarios. Valgrind reported no errors or lost blocks for
`ZdfStoreTest`. Clang warned about an existing unused `shard` capture in
the find-only standalone path. The scoped `scripts/zverify --change HEAD`
audit found no violations in the edited files. It reported 140 member
alignment issues across 16 unchanged dependency headers. These findings
must be fixed and rechecked for [phase 1 acceptance](plan.md#detailed-implementation-plan).

## Integer and decimal codecs

[ZdfCompress.hh](../../../zdf_db/src/ZdfDBCompress.hh) pairs `IntEncoder` with
`IntDecoder` for raw integers and `DecimalEncoder` with `DecimalDecoder`
for scale-18 mantissas. Both select the payload with a leading-zero count
and a compile-time table. Each decoder names its matching encoder, including
when wrapped in one or two delta predictors.

The [codec table](../../../zdf_db/README.md#field-and-codec-mapping) lists the
widths and byte counts. With the codec changes alone, whole numbers and
time offsets still use decimal series. The plan moves integer fields to
the integer histogram and keeps time offsets in decimal seconds. The two formats
share prefix codes, so readers must use the same histogram as writers.

[ZdfCompressTest](../../../zdf_db/test/ZdfCompressTest.cc) checks both signs
at the width boundaries, short buffers, predictor wrap, seeks and resumed
writes. An independent byte comparison covered 33,028 values per codec,
including signed limits and scaled values from 0.01 through 10⁶.
