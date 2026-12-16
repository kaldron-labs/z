# Remove ZuFixed and widen ZuDecimal to 38 digits

* **Status:** Implemented and verified
* **Date:** 2026-12-15

## Overview

Replace `ZuFixed` with `ZuDecimal` throughout Z. Retain the existing
signed 128-bit decimal representation and scale of 18. Expand the valid
mantissa to 38 digits, giving 20 integer and 18 fractional digits.
Use `ZuDecimal` throughout Zdf for decimal series and compress only its
signed 128-bit mantissa. The [goal](goal.md#questions-and-decisions)
records the revised decisions.

The future Parquet import and export use case drives the wider decimal
range and Zdf mantissa compression. This phase delivers the decimal
and Zdf changes. Parquet reader and writer implementation, schema
mapping and interoperability tests belong to the Parquet follow-on
phase in the [Zdf archive](../../zdf/index.md).

## Dependent impacts

| Area | Contract change |
| --- | --- |
| Zu and installed SDK | Delete `ZuFixed.hh` from source, staged headers and installed headers. Remove the type, its scale-aware constructors and adjustment, its comparison and hashing, and its formatting API. Callers with an unscaled mantissa and source scale convert at their input boundary. The existing decimal formatters handle presentation. Rebuild C and C++ callers for the widened decimal integer conversion signatures and check before narrowing their results. |
| Zf application and runtime schemas | Remove `ZfFieldTC::Fixed`, `ZfFieldTC::FixedVec` and their scalar and vector mappings. Migrate compile-time declarations and `ZfFactory` schemas to `Decimal` and `DecimalVec`. Remove fixed dispatch from ASN.1, CBOR, CLI, CSV, JSON, TOML, YAML and tree loading, URI and XML. Preserve supported format syntax and use formatting metadata where callers need a particular display precision. |
| FlatBuffers and Protobuf | Remove fixed mantissa-and-scale types from reflection, generators and authored schemas. Regenerate clients and fixtures against the existing decimal representation with two 64-bit words and implicit scale 18. Old fixed fields require new bindings and a fresh wire payload. Verify scalar, vector, repeated and map-value paths where supported. |
| FIX and SBE | Convert the exact numeric value to and from `ZuDecimal` at the adapter boundary. Preserve the schema's wire mantissa width and exponent, with checked narrowing and exactness on conversion back. |
| Zdb and PostgreSQL SQL | Migrate formerly fixed scalars, vectors and keys to the existing decimal paths in memory, SQLite and both PostgreSQL modes. Keep the base decimal encoding, signed ordering and SQL `zdecimal` interfaces. The decimal type supplies scale 18 for every field. Drop the earlier proposal for `zfixed` and per-column scale metadata. |
| Zdf | Use `ZuDecimal` in decimal readers, writers, typed callbacks, row views, buffers, bindings and persisted endpoints. Remove scale arguments and scale metadata from series and blocks. Compress the signed 128-bit mantissa within the existing predictor and block design. Keep the time and floating-point contracts. Propagate `-fwrapv` to dependents through CMake and pkg-config. |
| Rollout | Update dependent tests, examples and published SDK guidance. Rebuild callers and the PostgreSQL extension, regenerate bindings, and use fresh stores and series for changed layouts. Preserve the historical design and review records in the archive. |

The [implementation file inventory](implementation_files.md) identifies
the source, fixtures, examples, documentation and installed-consumer
checks in the initial scope.

## Technical plan

### 1. Widen the decimal contract

Use mantissas from −10³⁸ + 1 through 10³⁸ − 1. Keep the reserved reset
word at −10³⁸ and the null word at −2¹²⁷. Keep decimal comparison and
hashing on the raw word. Keep the existing 128-bit arithmetic in
`ZuDecimal.hh`, including multiplication, general division and
constant-scale division by 10¹⁸. Carry wide results through arithmetic, parsing,
formatting and C wrappers. Check the 38-digit limit before scaling or
before narrowing from an unsigned intermediate. Include null and reset
in the numeric tests.

Widen `floor()` and `round()` and the three integer C entry points to
signed `int128_t`. Preserve truncation toward zero for integer
conversion and rounding ties away from zero for `round()`. Keep
`scale()` and the unsigned fractional remainder at their current width
because both fit in 64 bits. Scan and format a 20-digit integer part at
full width. Derive C output length from the value, allowing 41 bytes
for a negative endpoint with decimal point and terminator.

For integer construction, compare the signed or unsigned input against
the 20-digit integer bound before multiplying. For floating inputs, check
finiteness and range before converting to an integer, then check the raw
mantissa against the decimal bound. Check null before obtaining a signed
magnitude. Keep raw reset reserved for internal use, outside ordinary
numeric input.

Use `ZuDecimal::Unscaled` for already-scaled words from existing trusted
representations. At external input boundaries check range and scale
before using it. For exact import with a source scale below 18, bound the
mantissa by `(10³⁸ − 1) / 10^(18 − sourceScale)` before multiplying.
For a scale above 18, require exact divisibility by the reducing power
of ten. Bound the exponent before looking up the power. Zero remains
exact at any input scale. Use existing format-specific error paths for
values outside the supported range.

### 2. Remove fixed representations throughout Z

Replace fixed values and vectors with the existing decimal value and
vector types. Delete `ZfFieldTC::Fixed` and `ZfFieldTC::FixedVec` from
the reflected field code definitions and remove their type mappings,
format branches and generated wire representations. Convert fixtures
and generated consumers to the existing two-word decimal representation.
Use decimal formatting metadata for presentation where needed. For
schema-managed formats such as SBE, convert between wire mantissas and
their specified exponents at the format boundary. Preserve published
wire layout and exact narrowing requirements.

Zdb uses its [existing decimal storage paths](storage.md), with one
implicit scale in memory, SQLite, and either PostgreSQL mode. Keep the
existing ordering, index and aggregate contracts. Exercise formerly
fixed scalar, vector and key callers using decimal values.

Keep `zdecimal` aggregate transitions in the existing result type.
Exercise SQL NULL, cancellation within range and transition overflow
to the existing in-band null. Check SQL integer casts and rounding
against the destination type bounds before returning a narrowed result.
Report SQLSTATE `22003` for finite overflow. Use SQL NULL for in-band
null at integer conversion boundaries. For `ZuTime`, truncate to
nanoseconds and normalize signed seconds and the nonnegative remainder
before narrowing, using one path for construction and assignment.

### 3. Widen Zdf series in place

Use `ZuDecimal` in decimal series readers, writers, callbacks, row
views, spans, bindings, schema endpoints and notifications. Keep
`int128_t` at the compression boundary. The dataframe stores decimal
mantissas at scale 18. Remove scale arguments and storage from decimal
series, block indexes, readers and writers. A field's presentation
precision does not enter codec selection or schema compatibility.

Keep the floating series interface and encoding. Preserve `ZuTime` at
timestamp-specific interfaces and the signed 64-bit epoch-relative
nanosecond contract there. In the shared decimal series path, represent
epoch-relative seconds as a scale-18 decimal with the
raw mantissa equal to the nanosecond offset times 10⁹. Convert back by
exact division and check the existing offset range. Keep row binding,
callback, pin, ownership, shard and persistence behavior.

Apply `target_compile_options(Zdf PUBLIC -fwrapv)` before widening the
codec. Export the same flag in `Zdf.pc` and document it at the top of
`ZdfCompress.hh`. Direct consumers that bypass both build interfaces
must provide the flag when compiling the codec.

Widen the existing plain, delta and delta-of-delta integer codecs.
Preserve short forms through 40 bits and use one prefix plus 16
little-endian payload bytes for full-width words. Keep the existing
full-width prefix and sign bit, expanding the complemented magnitude
to two little-endian 64-bit words, low first. Use byte-safe unaligned
loads and stores. Check all 17 bytes before committing the full form.
A failed write leaves the
predictor state available for retry. Use the existing signed-wrap
arithmetic in both delta stages, including skip and repeated-run
multiplication. A raw difference can have a sentinel bit pattern.
Treat it as an integer inside the codec.

Resume a partial block by restoring its predictors from its own
decoder. Keep the base encoder's existing resume reset marker and
check space before writing it. At rollover start a fresh encoder so the new block decodes
independently. Keep the existing Zdf series and predictor design.
Retain the low 47 offset bits, the following 12 count bits and their
current count-minus-one encoding. Leave the former scale bits unused.

### 4. Verification and handoff

| Milestone | Exit criteria |
| --- | --- |
| Decimal core | Run the Zu unit suite. Cover both signs at the endpoints, overflow, 18 fractional digits, exact and short output buffers, signed and unsigned integral input, C integer results above signed 64-bit range, and decimal-to-time narrowing. |
| Dependents and stores | Build affected modules and regenerate peers. Run the Zf, Zfb, Zpb, FIX and Zdb suites. Cover both wire directions, decimal vectors and ordered keys. Use fresh memory, SQLite and PostgreSQL stores. Run extension-backed PostgreSQL and PGXS regressions via `packaging/verify-pgxs` and portable integration with `Z_DB_PQ_USE_PGXS=OFF`. |
| Zdf | Run the codec, series, store and dataframe tests, then fresh-process persistence. Test short and 17-byte forms, a one-byte shortage, opposite extrema, sentinel-bit deltas, repeated runs, seek and search, direct seek into a later block and resumed append. Verify decimal buffers and typed callbacks as well as unchanged timestamp and floating behavior. |
| Installed surfaces | Verify relocated CMake and pkg-config consumers. Exercise Zdf typed series operations and inspect effective compiler commands for `-fwrapv`. Exercise the widened installed Zu C API. Run Clang ASan/LSan and Valgrind per [build acceptance](../../../docs/build.md#acceptance). Record unavailable configurations. |

Use [Z guidelines](../../../docs/guidelines.md),
[C++ rules](../../../docs/cpp.md), [style](../../../docs/style.md),
[framework guidance](../../../docs/framework.md) and the
[audit checklist](../../../skills/audit/SKILL.md) at handoff. Record
commands and outcomes. Reuse the current primary build and batch edits
before building. Complete the reflected type removal and its callers
as one buildable slice. Defer the general dependent rebuild to the
last milestone, then run the configured integration suites. Use
separate verification builds for backend modes and sanitizer checks
that need different settings.

## Detailed Implementation

The [file inventory](implementation_files.md) records the initial write
scope. Repeat its discovery searches after regenerating bindings to
catch indirect consumers. Delete `zu/src/ZuFixed.hh` and remove it from
staging, installation and public documentation.

| Area | Files and changes |
| --- | --- |
| Zu numeric core | Modify `ZuDecimal.hh`, `ZuDecimalFn.hh`, `zu_decimal.h`, `zu_decimal.cc`, `ZuBox.hh`, and `zu/src/CMakeLists.txt`. Keep scale 18 and the scale-specific arithmetic. Use checked wide constructors, scanner and conversions. Widen integer C input, output and round signatures to signed 128-bit and keep the packed C word. Size output for 38 digits, point, sign and terminator. Update Zu unit and installed SDK cases. |
| Time and SQL conversion | Modify `ZuTime.hh` and decimal-to-integer C call sites, including `zdb_pq/ext/zof/zdecimal.c` and `ztime.c`. Compute normalized seconds in wide arithmetic, check the usable signed 64-bit range before assignment, and return time null on out-of-range decimal-to-time conversion. Preserve nanosecond units. Check SQL result width before narrowing and retain existing SQL error conventions. Refresh the PGXS decimal and time regression fixtures. |
| Zf and format adapters | Modify `ZfStruct.hh` and the affected ASN.1, CBOR, CLI, CSV, JSON, TOML, tree, URI and XML adapters in `zf/src`. Remove fixed scalar and vector reflection variants and migrate fixtures to decimal. Preserve supported text syntax. Apply token exponents before testing the final decimal range, and check signed and unsigned target ranges before narrowing. Update `ZfixFmt.hh` and affected FIX and SBE adapters to use decimal with schema-defined wire scales. |
| Generated formats | Modify `Zfb.hh`, `zflatc.cc`, `Zpb.hh`, and `zprotoc.cc`. Remove the fixed mappings and update nested schemas, generated-client fixtures and canonical peers under `zfb` and `zpb`. Reuse the current decimal mapping, including vector, repeated and map paths. |
| Zdb storage | Remove the fixed branches from `ZdbMemStore.hh`, `ZdbPQ.hh`, `ZdbPQ.cc`, `ZdbSLCodec.hh`, `ZdbSLCodec.cc` and `ZdbSL.cc`. Use the existing decimal storage and display paths, including scalar, vector, key-only and ordered scans. Remove fixed-specific SQL inspection examples and update backend fixtures and documentation to decimal. |
| Zdf codec and build | Modify `ZdfCompress.hh`, `zdf/src/CMakeLists.txt`, `cmake/ZTargets.cmake` and the existing Zdf codec tests. Add the flag to the public Zdf CMake target and the `df` pkg-config Cflags. Preserve the existing floating codec. |
| Zdf series and storage | Modify `ZdfTypes.hh`, `ZdfBlk.hh`, `ZdfSchema.hh`, `ZdfSeries.hh`, `ZdfSeries.cc`, `ZdfStore.hh` and `ZdfStore.cc`. Rename fixed series and block descriptors to decimal and reflect endpoints as `Decimal`. Remove the packed scale bits while retaining the offset and count layout and bounds. Replace fixed writer and reader adaptation with decimal, including comparisons, seek and notifications. Verify the existing resume and rollover paths and the widened block index layout. |
| Zdf public API and bindings | Modify `Zdf.hh`, `Zdf.cc`, `ZdfRead.hh`, and `ZdfRead.cc`. Use decimal series accessors, buffers and row callbacks. Map native integer inputs to exact decimal values. On projection back to a native integer field, require an integral decimal value within the field's usable range before narrowing. Preserve the distinction between source null and failed conversion and route projection errors before row delivery. Migrate Zdf tests, examples, installed consumers and documentation. |
| Repository cleanup | Update discovery results across `zv` and all other dependents. Retire live code, examples, fixtures and guidance for `ZuFixed`, `FixedVec` and the removed format mappings. Verify no source or published SDK entry references the deleted type. Preserve historical archive evidence. |

Release the rebuilt libraries, PostgreSQL extension and generated
bindings together against fresh stores. Keep release-wide source and
data migration outside this phase.
