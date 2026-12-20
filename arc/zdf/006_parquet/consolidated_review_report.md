# Parquet design review for implementation planning

The AAPL round trip gives the first implementation a concrete target. Planning can proceed on the reader, frame catalog and exporter once their shared input and failure contracts are agreed. Native integer, decimal and double series are available in Zdf. Commit `7a267445d` and the [current codec table](../../../zdf_db/README.md#field-and-codec-mapping) establish the integer baseline. The remaining work concerns the Parquet adapter and frame metadata.

The following table records the original review. The subsequent author
decision supersedes the source-schema retention suggestions in P2, P5 and
P9. Load uses the source footer for decoding; save derives its output types
from Zdf. The frame JSON extension holds only non-key dataframe values.
The [implementation plan](plan.md) records the current contract.

## Findings at the time of review

| ID | Priority | Decision and acceptance evidence |
| --- | --- | --- |
| P1 | 🔴 Blocker | **Production decompression.** The AAPL fixture uses Zstandard on every chunk. Name a production Zstandard provider for Linux and Windows and distinguish it from the canonical Parquet dependency used by interop tests. Build without the canonical library, read the compressed input, then verify the exported file in a separate canonical reader. [Dependency constraint](goal.md#interoperability-testing) · [Fixture encodings](mapping.md#first-interoperable-reader-and-writer) |
| P2 | 🟡 Major | **Use the native integer path.** Bind a present Parquet INT64 to an `Int128` tuple slot before any same-width sentinel conversion. A missing value uses the Int128 null. Export against the saved INT64 declaration with a range check. Test null, INT64_MIN and INT64_MAX in adjacent rows after reopening. Retain Decimal for OHLC and volume. [AAPL field table](mapping.md#the-aapl-input) · [Zdf binding](../../../zdf_db/src/ZdfDBTable.cc) |
| P3 | 🔴 Blocker | **Timestamp semantics.** The fixture's optional integer nanos can express values the time writer rejects, including null and dates before its epoch. For an exact raw-integer round trip, a native integer series is one option. If the application requires a Zdf time series, define its epoch, range and row-error policy. Test both the raw fixture and a specifically declared logical TIMESTAMP with unit and UTC-adjustment flag. [AAPL input](mapping.md#the-aapl-input) · [Logical timestamp fixture](goal.md#interoperability-testing) · [Time writer](../../../zdf_db/src/ZdfDBColumn.hh) |
| P4 | 🟡 Major | **Frame identity and error outcomes.** Document the agreed single UTF-8 symbol ID. Treat the plural key wording as an editorial fix. Specify whether import continues after a null symbol or conflicting frame constant, what was committed, and what the caller receives. Contrast this with the agreed decimal conversion result: a null field, a flagged error and an identifiable source row. Test a bad AAPL row followed by a valid MSFT row. [Frame identity](mapping.md#frame-identity-and-append-checks) · [Goal](goal.md#dataframe-identity-and-non-series-values) |
| P5 | 🟡 Major | **Catalog compatibility and reopen.** Export by frame key loads the stored version and mapping. Define append and export outcomes for an ordinary Zdf frame with no Parquet metadata. Keep Parquet interpretation in the adapter. Define append checks before any catalog upgrade. A new required field on a populated frame cannot be exported for historical rows without a historical value. Test an incompatible change and verify the old version, constants, mapping and exported rows are preserved. [Reopen](mapping.md#export-after-reopening-a-frame) · [Existing version behavior](../../../zdf_db/README.md#opening-a-table) |
| P6 | 🟡 Major | **Supported inputs.** Publish the first reader's supported shapes, encodings, codecs and failure behavior. Include an optional group containing one scalar, a repeated field, and a varying string. If FLOAT/DOUBLE are included, specify what an input NaN and a source null each produce and verify them independently. The existence of double series settles storage availability only. [Schema mapping](goal.md#schema-mapping) · [First reader and writer](mapping.md#first-interoperable-reader-and-writer) |
| P7 | 🟡 Major | **Mixed-key writer lifetime.** Bound active writers and wait for a frame's pending stop/open before reusing its key. Test interleaved input with capacity one and multiple row groups. Assert per-frame order after reopen. The accepted round-trip contract needs no ordering metadata across frames. [Mixed keys](mapping.md#mixed-keys) · [Zdf open contract](../../../zdf_db/README.md#opening-a-table) |
| P8 | 🟡 Major | **Input bounds and completion.** Validate file ranges, decompressed sizes, dictionary indices and row counts before consuming the corresponding data. Bound in-flight buffers and keep borrowed data alive through its last use. Test truncated input, a declared page larger than the budget, and mismatched column counts. Report the relevant source location and which rows completed. [Reader](mapping.md#first-interoperable-reader-and-writer) · [Binding](mapping.md#binding-and-persistence) |
| P9 | 🟢 Nit | **Wording and decision record.** Specify that the decimal threshold applies to the numeric value after applying the source scale. Name `symbol` the frame-ID field. Explain tuple ownership and the two storage choices that affect the public contract: native integer series preserve INT64 and null, and catalog metadata permits key-only export from a fresh process. [Decimal rules](goal.md#schema-mapping) · [Reopen](mapping.md#export-after-reopening-a-frame) |

A frame containing only constants also needs an explicit outcome under P6. The current dataframe requires at least one series and otherwise has no row history from which to reconstruct repetitions. An early unsupported-schema result suffices unless a use case calls for storing row counts. [Schema binding](mapping.md#binding-and-persistence) · [DataFrame::describe](../../../zdf_db/src/ZdfDBTable.cc)

### Review disposition

**P1 resolved after review.** The selected production codec is `libzstd`.
Both `zconfig` frontends provision the development library through the
foundation dependency resolver. Import of the pinned file with interop
disabled remains an acceptance test for the planned reader.

**P3 epoch and binding settled after review.** Historical bar time supplies the primary time index. The default epoch is 2020-01-01 00:00:00, with an explicit application override at frame creation. A present timestamp before the frame epoch fails the import. The plan treats a missing primary event time as an import error. [Timestamp mapping and boundary tests](mapping.md#timestamp-decision-for-the-first-import)

At review time the input documents contained no implementation plan. Stages 5–8 ran with seven independent reviewers. Stage 9 remains pending until a plan exists. The review used repository sources and the documented fixture inspection. It did not rerun the binary round trip.

The structural reviewer rated missing alternative analyses a blocker against the feature-spec rubric. The specific trade-offs are covered in P1, P2 and P5. A separate sidecar or a composite-key scheme would add scope without a stated use case.

### Traceability

| Raw review | Findings and consolidated actions |
| --- | --- |
| [Initial design review](zoom_out_report.md) | Z1 → P1 · Z2, I1 → P2 · Z3 → P3 · Z4 → P4 · Z5 → P5 · I2 → P7 |
| [Comprehension](comprehension_report.md) | C1, C3 → P4 · C2 → P5 · C4 → P6 · C5 → P3 · C6 → P9 |
| [Design critic](critic_report.md) | D1 → P1 · D2 → P3 · D3 → P2, P6 · D4 → P5 · D5 → P7, P8 · D6 → P8 · D7 → P1, P5, P9 · D8 → P4, P6 |
| [Structure and style](critic_report.md) | S1 → P2, P5, P9 · S2 → P7, P8 · S3 → P3, P6 · S4, T2 → P5 · T1 → P2 · T3, T4 → P9 |
| [Final design review](intermediate_zoom_out_report.md) | F1 → P1 · F2 → P3 · F3 → P5 · F4 → P4 · F5 → P4, P6 · F6 → P2, P6 |
