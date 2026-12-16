# Design, structure and style review

Three independent reviewers examined the full goal and mapping. IDs retain each reviewer's findings for traceability.

| ID | Reviewer severity | Finding and evidence |
| --- | --- | --- |
| D1 | Blocker | The fixture needs production Zstandard decoding. Establish a production provider and test both platforms with interop disabled. [Reader](mapping.md#first-interoperable-reader-and-writer) |
| D2 | Blocker | Optional time values can be null or outside the epoch-relative range. Time conversion during a row write can fail after an earlier column advances. Choose a lossless binding or a preflight policy. [Timestamp mapping](mapping.md#the-aapl-input) |
| D3 | Major | Widen INT64 into a native Int128 slot. Declare DOUBLE support or deferral, including source NaN versus null. [Field mapping](mapping.md#the-aapl-input) |
| D4 | Major | Existing Zdf series checks do not cover the Parquet export declaration. Validate changes such as required fields or decimal scale before upgrading the catalog. [Reopen](mapping.md#export-after-reopening-a-frame) |
| D5 | Major | Bound open writers and in-flight buffers. Source pages and tuple storage must outlive their last asynchronous use. [Binding](mapping.md#binding-and-persistence) · [Routing](mapping.md#mixed-keys) |
| D6 | Major | Check footer and page ranges, declared sizes and per-column row counts. Specify resource release and partial-import reporting on malformed input. [Reader](mapping.md#first-interoperable-reader-and-writer) |
| D7 | Major | Explain why catalog storage satisfies key-only export and why codec linkage satisfies the production dependency constraint. [Persistence](mapping.md#binding-and-persistence) |
| D8 | Major | Define the supported ID shape and what happens to a frame with only constants. Zdf requires a series and the row count cannot be recovered from constant values alone. [Identity](goal.md#dataframe-identity-and-non-series-values) |
| S1 | Blocker under the feature-spec standard | Record the trade-offs between Int128 and Decimal slots and between the frame catalog and a sidecar. [Mapping](mapping.md#the-aapl-input) · [Reopen](mapping.md#export-after-reopening-a-frame) |
| S2 | Major | Set bounds on declared page sizes, source offsets and concurrent writers. [Reader](mapping.md#first-interoperable-reader-and-writer) · [Routing](mapping.md#mixed-keys) |
| S3 | Major | Identify supported types, roles, encodings and nesting for the first reader, including logical timestamps and DOUBLE. [Scope](goal.md#schema-mapping) |
| S4 | Nit | State whether export by key requires a caller-supplied version. [Reopen](mapping.md#export-after-reopening-a-frame) |
| T1 | Major | Reconcile the integral series and Decimal slot language for trade counts. [Field table](mapping.md#the-aapl-input) |
| T2 | Major | Use the same key-only reopen contract throughout. [Binding](mapping.md#binding-and-persistence) |
| T3 | Major | The decimal overflow threshold applies to the scaled numeric magnitude. At scale 12 the first overflowing unscaled magnitude is 10³². [Decimals](goal.md#schema-mapping) |
| T4 | Nit | Call symbol the frame-ID field consistently to distinguish it from a non-key constant stored in JSON. [Fixture test](goal.md#interoperability-testing) |
