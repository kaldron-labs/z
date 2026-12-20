# 014 · Direct String and Bytes series with optional compression

The [implementation plan](plan.md) covers direct series, keyed symbols and
dataframe tuple operations. It includes the optional compression in the
[original goal](goal.md) using [Zcomp](../../../zcomp/README.md).

Standalone direct series select [a write policy](plan.md#store-configuration-and-codec-lifetime)
on each open. `Store::init` accepts one optional `libdir` containing
the standard LZ4, Snappy and Zstandard plugins. Raw is the default.
Changing the policy affects future writes.
Each value carries a compression byte and a two-byte stored length.
One block can mix all four tags. Values are limited to 4,093 input bytes.
Symbols bypass Zcomp and dataframe direct fields use tag zero.

Standalone readers receive [`Zdf::CArray` or `Zdf::BArray`](plan.md#read-ownership)
by value. Tag zero shadows pinned bytes through callback return, including
raw fallback. Other tags decode directly into an owned array that moves
into the callback. Calling `own()` before retaining a value detaches a
shadow and leaves an owned array in place.

Borrowed tuples and spans are valid through callback return. Copy any
values needed later, including those delivered in bulk completions.
The [dataframe operations](../../../zdf_db/src/ZdfDBTable.hh) no longer provide a
separate owning read. Its dedicated cases were removed from
[ZdfSeriesTest](../../../zdf_db/test/ZdfColumnTest.cc) and
[ZdfStoreTest](../../../zdf_db/test/ZdfDBStoreTest.cc). No build or tests
were run for this removal at the author's request.

## Implementation and verification

[ZdfBytes.hh](../../../zdf_db/src/ZdfDBBytes.hh) defines the entry format.
[ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh) handles standalone access,
persistence and edits. [Zdf.cc](../../../zdf_db/src/ZdfDBTable.cc) stages dataframe
appends, and [ZdfRead.cc](../../../zdf_db/src/ZdfDBRead.cc) retains the backing
blocks through delivery. The [Zdf guide](../../../zdf/README.md) documents
the public openers and ownership rules.

The [verification notes](verification.md) track the starting audit, the
Clang Debug milestones and final checks. The [dependency audit](dependency-audit.md)
records findings and repairs in Zcomp, Zdb and the SQLite backend. The
[storage measurements](storage.md) report framed bytes and SQLite file growth.

The subsequent implementation review reproduced a purge that skipped 512
unread blocks. The [repair plan](repair.md) covers that defect, delivery and
storage costs, naming, dependency cleanup and false positives in `zverify`.
The [repair verification](repair-verification.md) records the test results and workload counts.
The [callback pin follow-up](repair-verification.md#callback-pins) uses Zdb's
pin count and explicit block boundaries to remove delivery row comparisons.

## Review against Zdf 02a1046b7

The [five-stage review](review_02a1046b7/consolidated_review_report.md)
identified one blocker in deferred bulk delivery. B1 is resolved in the
[plan](plan.md#pinning-direct-values). Zdf pins the blocks backing direct
spans until delivery finishes or a pending batch is discarded. Each
subscriber copies any borrowed payload it needs before returning.
The [resolution summary](review_02a1046b7/consolidated_review_report.md#resolution-status)
tracks all ten findings, now resolved in the plan. [A3](plan.md#read-ownership)
uses one array callback per direct type across all policies.
The review predates the per-value format. Its original block compression
examples are historical.

The five stage reports preserve the findings as reviewed.

1. [Initial zoom out](review_02a1046b7/zoom_out_report.md)
2. [Comprehension](review_02a1046b7/comprehension_report.md)
3. [Design, structure and style](review_02a1046b7/critic_report.md)
4. [Intermediate zoom out](review_02a1046b7/intermediate_zoom_out_report.md)
5. [Implementation readiness](review_02a1046b7/implementation_readiness_report.md)

## Earlier design review

The [consolidated review](consolidated_review_report.md) covers borrowed data during
tail rewrites, shard ownership, series dispatch and verification setup.
The [annotated review](goldfish_review_report.md) tracks all 12 findings.
The local build now selects the required test suites. The revised plan
supersedes the original compression mismatch rule and preserves
the lifetime of borrowed values.

The individual reports cover each stage in order.

1. [Initial zoom out](zoom_out_report.md)
2. [Comprehension](comprehension_report.md)
3. [Design, structure and style](critic_report.md)
4. [Intermediate zoom out](intermediate_zoom_out_report.md)
5. [Implementation readiness](implementation_readiness_report.md)
