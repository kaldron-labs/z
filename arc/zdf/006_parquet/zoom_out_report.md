# Initial design review

Two fresh-context reviewers examined the goal and mapping against the completed Zdf integer, decimal and double series. Finding IDs are used in the consolidated report.

| ID | Finding | Evidence or proposed check |
| --- | --- | --- |
| Z1 | The pinned input needs Zstandard in production. The goal limits new dependencies to interop. | Read the compressed input in an interop-disabled build on Linux and Windows. [Fixture reader](mapping.md#first-interoperable-reader-and-writer) |
| Z2 | The Decimal example predates the native integer series. A same-width INT64 tuple slot would consume one valid source value as its null sentinel. | Widen present INT64 values into Int128 slots and test both source extrema and null. [AAPL mapping](mapping.md#the-aapl-input) |
| Z3 | The optional timestamp maps to a time series with an epoch-relative range and no writable null time. | Decide how to preserve null and out-of-range source timestamps before any column advances. [AAPL mapping](mapping.md#the-aapl-input) |
| Z4 | Plural key wording in the goal implies more than the specified symbol mapping. | Align the first-release wording with the existing single string ID. [Dataframe identity](goal.md#dataframe-identity-and-non-series-values) |
| Z5 | A higher minor version can add a series whose historical values are null. A required Parquet field cannot represent that history. | Check append compatibility before changing the catalog. Verify that a rejected change preserves the previous export. [Reopen](mapping.md#export-after-reopening-a-frame) |
| I1 | Using native Int128 for Parquet INT64 removes the trade-off between integer compression and preserving the source minimum. | Export requires a range check. [Zdf codecs](../../../zdf_db/README.md#field-and-codec-mapping) |
| I2 | Retaining a writer for every observed symbol ties memory use to file cardinality. | Bound active writers. Exercise interleaved frames with capacity one and wait for stop completion before reusing the key. [Mixed keys](mapping.md#mixed-keys) |
