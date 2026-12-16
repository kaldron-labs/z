# Zdf Parquet implementation plan

**Author** hrogers-kaldron

**Date** 2026-12-16

Load Parquet observations into Zdf and save a Zdf dataframe to Parquet.
The loader takes its decoding instructions from the input footer. The saver
takes its types from the Zdf schema. The two operations can run in different
processes, and the dataframe being saved can have been created directly in Zdf.

| Zdf value | Parquet output |
| --- | --- |
| Integer | Integer. Use the applicable INT32 or INT64 physical type and integer signedness. For the fixture's signed trade count, emit INT64. Check a wider Zdf value against the output integer range before writing it. An out-of-range value is an export error. |
| Decimal | DECIMAL(38,18) on a 16-byte FIXED_LEN_BYTE_ARRAY. Write the signed unscaled Zdf mantissa in big-endian order. |
| Double | DOUBLE. Encode present values as binary64 and use definition levels for Zdf nulls. |
| Primary event time | INT64 TIMESTAMP(NANOS, adjusted to UTC). Reconstruct Unix nanoseconds from the frame epoch and offset with checked arithmetic. |
| Symbol and other frame constants | Emit the ID from the frame key and each additional constant from its dataframe value, using the native field name and type. |

For example, an input `close` price of `123.450000000000` at scale 12
exports as `123.450000000000000000` at scale 18. A Zdf frame needs no
record of the input scale, footer, source field order, dictionary or codec.
[Fixture and conversion examples](mapping.md)

## Technical plan

### Phase 0 · Ordered insertion in Zdf

Deliver positional insertion before the Parquet module. The [insert
design](insert.md) specifies the shared block algorithm and its 252 cases.
A standalone series inserts a value at a rank. A dataframe inserts a complete
row at one rank, even when column starts or block boundaries differ.

1. **Splice one series.** In `zdf/src/ZdfSeries.hh` and `ZdfBlk.hh`, locate
   the retained block, acquire its payload through the existing cache path,
   and decode its recorded value count. Use the existing encoders in
   `ZdfCompress.hh` to pack prefix, inserted value and suffix. Seal an active
   tail before editing it. Split when either the count or encoded bytes exceed
   the block limit. Complete the two-block capacity check for all seven codec
   pairs. Move dense block keys tail-first on a split and advance later row
   offsets on every insertion. Preserve subsequent independently encoded
   payloads. Use the existing tail append path for an append.
2. **Insert a dataframe row.** Expose asynchronous positional insertion through
   the standalone writer and the bound frame writer in `ZdfSeries.hh`,
   `Zdf.hh` and `Zdf.cc`. Keep ownership on the frame shard from rank lookup
   through edit completion. Validate the complete tuple and ordered neighbors
   before mutation. Translate the one rank through each column's start,
   including an implicit null prefix. Respect the retained lower bound after
   purge. Publish the new index and notify followers after all component saves
   complete locally. Coordinate finite readers with the edit in `ZdfRead.cc`;
   a follower that passed the edited rank needs to reopen and replay from it.
3. **Use Zdf's repaired failure path.** A rejected block save is fatal to the
   open series or its owning dataframe and sibling handles. Drain pending
   saves, report the writer error, and signal Zdb's application failure
   callback. A later backing-store error follows the existing Zdb down handler.
   The stop callback establishes local completion. Transactions, durability
   and recovery remain Zdb responsibilities. [Completed boundary repairs](../007_zdb_boundary_audit/index.md#repair-disposition)
4. **Verify before starting the adapter.** Extend `zdf/test/ZdfSeriesTest.cc`
   for the 252-case value oracle, `ZdfStoreTest.cc` for column alignment and
   `ZdfOpenFailureTest.cc` for a failure partway through a split. Extend
   `zdf/itest/zdfpersistencetest.cc` for reopen, range lookup and subsequent
   tail append. Compare warm and evicted runs from the same initial data.
   Record payload reads and insertion latency, including suffix movement
   separately from cache misses. Document the API in `zdf/README.md`.

### Phase 1 · Load and save Parquet

```text
load: input footer + application field roles → ZfFactory → decoded tuple → Zdf writer
save: frame key → reopened Zdf schema, constants and finite series read → Parquet file
```

| Slice | Implementation | Acceptance |
| --- | --- | --- |
| 1A. Frame constants | Use native tuple declarations for the named ID, non-key constants and series. The symbol value lives in the existing frame ID. Extend the typed frame record in `zdf/src/ZdfSchema.hh` with JSON for additional non-series values. Expose those values on creation and key-only reopen through `ZdfStore.hh`, `ZdfStore.cc` and `Zdf.hh`. Reuse Z's JSON and reflection facilities for typed conversion. An empty constants object is valid. | Create a native AAPL frame with `currency = USD`; reopen and recover both values. A constant price over one batch remains a series. A native frame with no additional constants also exports. Verify in `ZdfStoreTest.cc` and the persistence test. |
| 1B. First file load | Register component `df_pq` in `cmake/ZComponents.cmake` and add `zdf_pq/src/CMakeLists.txt`. Put the public operations in `ZdfPq.hh`, footer and page decoding in `ZdfPqRead.cc`, and tuple binding, conversion and shard dispatch in `ZdfPq.cc`. Link Zdf and the existing foundation `PkgConfig::ZZstd` target. | With the canonical library absent, load the pinned Zstandard AAPL file. Read back all 846 observations with the expected ID, event times, decimals and integer counts. Add a separate fixture for double values and nulls. |
| 1C. First file save | In `zdf_pq/src/ZdfPqWrite.cc`, build the output schema from the reopened frame, emit uncompressed PLAIN V1 pages and finish the footer. Share Compact Protocol field and length handling with the reader where applicable. Use bounded finite reads. Serialize rank-changing edits with the export scan so all columns describe the same row range. Complete the output file only after successful finalization. | A canonical reader reads both an imported frame and a natively created frame. Assert output types from the table above. Compare typed values and nulls by field, including the five scale-18 AAPL decimals. Close the input and reopen the store in another process before saving. |
| 1D. Mixed symbols and late rows | In the load path, route each validated row by symbol. Bound decoded buffers and open writers. Wait for pending stop or open before reacquiring a key. Append at or beyond the tail timestamp; otherwise find the first timestamp at least as large and insert the complete tuple using Phase 0. | With writer capacity one, alternate AAPL/MSFT across row groups, insert a 09:31 bar between existing 09:30 and 09:32 bars from another file, then insert two different bars at one timestamp. After reopen verify event-time order, field alignment and multiplicity for each symbol. |
| 1E. Interoperability and delivery | Add `zdf_pq/test` for codec and conversion cases, `zdf_pq/interop` for the canonical C++ fixture writer and independent reader, and `zdf_pq/itest` for the cross-process round trip. Register each directory through its `CMakeLists.txt`. Document supported inputs, save types and completion in `zdf_pq/README.md`. | Exercise both directions on Linux and Windows. The production library loads and saves with interop disabled. The test peer alone links canonical Parquet. Verify foundation libzstd discovery through both zconfig frontends and provision the canonical development library only for selected interoperability tests. |

### Load contract

Import accepts a file, a store, the application namespace and schema version,
the source field roles and an optional creation epoch. The AAPL application
identifies `symbol` as the ID and the raw signed `timestamp` as Unix
nanoseconds. Resolve fields by name and bind them in native schema order.
Use `ZfFactory::finish()` before allocating a `ZfVTuple`. Keep the factory
and any borrowed page values alive through their last use.

Start with flat required and optional leaves, multiple row groups, INT32
and INT64 integers, decimals on supported integer or fixed-array carriers,
FLOAT/DOUBLE promoted to Zdf double, UTF-8 IDs and constants, and an explicit
UTC nanosecond time binding. Support uncompressed and Zstandard V1 pages,
PLAIN values, RLE definition levels and the fixture's RLE_DICTIONARY symbol
indices. Consume validity before values, reset the dictionary per column
chunk, and join columns by logical row across unequal page boundaries.
Validate byte ranges, sizes, dictionary indices and row counts before use.
Report unsupported shapes, encodings and codecs with their field or page
location. Include nested/repeated fields and varying strings as unsupported
cases in the first release.

A present decimal uses `ZuDecimal::fromScaled` at its source scale. A value
whose magnitude reaches `10^20`, or whose conversion loses fractional
precision, becomes null with a conversion diagnostic. A source null becomes
null without that diagnostic. Widen present INT64 values to an Int128 slot
before applying Zdf's null convention. Use Zdf's existing floating-point
null convention for NaN. Test a finite double, signed zero, a source null
and a source NaN explicitly.

### Decisions carried forward

1. **Missing event time.** Use the source event time as the primary index.
   Default the frame epoch to 2020-01-01 00:00:00 UTC. Use an explicit epoch
   at creation and the stored epoch thereafter. Accept offset zero. Fail the
   file at a null event time or an offset outside `[0, INT64_MAX]` nanoseconds.
2. **Supported input.** The first load profile is specified above. Discover
   unsupported footer declarations before opening a writer. Diagnose a
   page-level failure when that page is reached.
3. **Append compatibility.** Compare the incoming native tuple roles, series
   types, application version and per-frame constants before changing the frame.
   Two files with different physical encodings or column order can produce
   the same tuple. An incompatible change leaves the existing definition
   intact. Follow Zdf open semantics: a missing stored component fails
   `FindOnly`; an explicit compatible `CreateIfMissing` retry can repair
   it at the stored start. A higher-minor upgrade may append new columns
   after every old component has been verified. Preserve historical null
   prefixes when a compatible series is added.
4. **Equal event times.** Keep every row. The save order among equal
   timestamps is unspecified. Verify ties as a multiset of complete rows,
   including exact duplicates. Reimporting a file can increase its row count.

Validate ID, time and constants before submitting the row. Stop at the first
fatal input error, drain outstanding work and call completion once. Return
source row group, row and field when known, the frame key when available,
and locally completed counts. Distinguish submitted rows whose writer
failed before its pending saves completed. Exercise a bad AAPL row followed
by a valid MSFT row and verify the latter was never submitted.

## Verification and handoff

The build work for foundation libzstd is already present in
`cmake/ZDependencies.cmake`, `scripts/setup-deps` and
`scripts/setup-windows-tools.ps1`. Verify it via `zconfig.sh` and
`zconfig.ps1`. Add the adapter selector to the component listings and
the canonical peer to the interop provisioning path. Use the existing unit,
integration and interop roles. Batch incremental builds at the Phase 0 and
Phase 1 handoffs, run the affected tests and module audit at each, then rebuild
dependents at the final milestone. The pinned fixture, checksum and numeric
boundary tests are in the [mapping](mapping.md). The current implementation
baseline is native integer, decimal and double series plus the completed
Zdf boundary repairs. Positional insertion and the Parquet adapter are the
planned deliverables.
