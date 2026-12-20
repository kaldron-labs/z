# 128-bit fixed point and decimal arithmetic

* **Author:** hrogers-kaldron
* **Status:** Approved
* **Date:** 2026-12-15

## Overview

A dataframe must be able to store a 38-digit price, close the series,
reopen it and recover the same mantissa and scale. A database index must
also preserve the order of prices too large for a 19-digit integer part.

Use one 16-byte `int128_t` for the `ZuFixed` mantissa and one for the
`ZuDecimal` raw value. Keep the `ZuFixed` scale separate, with 0 through
19 fractional digits. Give `ZuDecimal` 19 integer and 19 fractional digits.
Share their wide arithmetic in `Zu128.hh`.
Carry the [agreed decisions Q1–Q13](goal.md#questions-and-decisions)
through the [affected storage and wire formats](storage.md).

The [detailed implementation](#detailed-implementation) lists the files
for each step. The [verification milestones](#5-verification-and-handoff)
define when each step is complete.

## The Problem

A decimal column with precision 38 and scale 12 can hold 26 integer
digits. The current [fixed type](https://github.com/kaldron-labs/z/blob/f2f418fefa506c1309209f1faadd295d908ac3ab/zu/src/ZuFixed.hh#L8) allows
18 digits in total. Even after widening it, converting every value
through a 19/19 decimal would still lose part of the column's range.
For example, 10¹⁹ fits at scale 12 but exceeds the decimal integer limit.
The current [PostgreSQL](../../../zdb_pq/src/ZdbPQ.hh#L940) and
[SQLite](../../../zdb_sl/src/ZdbSLCodec.cc#L127) write paths would
turn that value into null under the new conversion rule.

Scale also determines what a stored integer means. A mantissa of 1042
means 10.42 at scale 2 and 1.042 at scale 3. Direct Zdb fields declare
their scale. A dataframe can learn it from a file at runtime. Each path
must preserve the scale that gives the mantissa its meaning.

Only Zdf series compress values. Zdf encodes and decodes each block
while Zdb stores its payload as opaque bytes. Direct Zdb fields and
wire values never pass through `ZdfCompress.hh`.

Within a series, two valid 38-digit mantissas
can differ by more than a signed 128-bit integer can hold. Readers must
reconstruct the original values even when a seek skips over that jump.

## Goals

- **Zdf build policy (Q10).** Apply `-fwrapv` to Zdf and its dependents.
  Propagate it through the CMake target and installed pkg-config metadata
  so application and test instantiations of the codec use signed wraparound.
  Add a prominent comment at the top of [ZdfCompress.hh](../../../zdf_db/src/ZdfDBCompress.hh)
  stating that the codec requires `-fwrapv` because its signed addition,
  subtraction and multiplication must wrap on overflow.
- **Numeric range (Q1, Q7).** Both types accept raw mantissas from
  −10³⁸ + 1 through 10³⁸ − 1 inclusive. Reserve −10³⁸ for reset and
  −2¹²⁷ for null. Widen 64-bit numeric values in the `ZuDecimal` API
  to 128 bits. Exercise both endpoints through parsing and formatting.
- **Conversions and keys (Q2, Q9).** Return null on overflow in
  `ZuFixed::adjust()` and conversion to `ZuDecimal`. Compare across
  scales using quotient and signed remainder. Remove trailing fractional
  zeros before hashing. Require equal hashes for 1.2 and 1.200 and
  distinct ordering for adjacent values outside decimal range.
- **Direct persistence (Q3–Q5).** Require an explicit `NDP<n>` for each
  Zdb `Fixed` and `FixedVec` field. Assert scale agreement for non-null
  values. Store each mantissa as one `int128_t`
  and recover the field scale on read.
  Verify scalar, vector and key round trips in memory, PostgreSQL and
  SQLite, including null, zero and both signs.
- **Series (Q4, Q8).** Allow a `ZfFactory` dataframe to establish each
  series scale at runtime and keep it stable during the run. Preserve
  first and last values as `int128_t` and keep block scales separate.
  Widen both delta stages in `ZdfCompress.hh` to signed `int128_t`.
  Rely on Q10’s `-fwrapv` for wraparound modulo 2¹²⁸ during encoding,
  decoding, seeking, searching and run-length multiplication. Verify exact
  reconstruction in absolute, delta and delta-of-delta modes across
  repeated runs, alternating extremes, seeks, block boundaries and reopen.
- **Dependents.** Propagate the changes through generated bindings,
  codecs, tests and documentation. Verify that FlatBuffers and Protobuf
  carry wide fixed values with their individual scales intact.

## Non-Goals

- Backward compatibility and data migration (Q6). Verification uses
  fresh stores and series. Existing decimal bytes would change meaning
  by a factor of ten under the new scale.
- Automatic rescaling by Zdb or different scales within a directly
  persisted fixed vector. Callers supply values at the declared scale.

## Critical user journeys

| Starting point | Action | Expected result |
| --- | --- | --- |
| A fixed price of 10¹⁹ at scale 12 | Exchange it with a generated client, store it as a Zdb key and look it up after reopening the table. | The key retains its signed mantissa and scale. An explicit conversion to `ZuDecimal` returns null. |
| A PostgreSQL `zfixed(2)` field holding 1.20 | Square the value with `zfixed_mul` at scale 2 and format the result at scale 2. | The result has mantissa 144 and displays as 1.44. |
| A dataframe loaded from a file that establishes scale 19 | Write alternating extremes and repeated values across blocks, reopen the series and seek into a run. | The reader recovers the original signed mantissas and scale. Opening with a conflicting scale fails. |

## Technical plan

The [decision record](goal.md#questions-and-decisions) fixes Q1–Q13.
Each native mantissa occupies 16 bytes. Serialized fields may also
contain scale, alignment padding or message framing.

```text
                         Zu128.hh
                         /      \
                   ZuFixed      ZuDecimal
                      |             |
                      +------ Zf ---+
                              |
           +------------------+-------------------+
           |                  |                   |
   Zfb / Zpb values    Direct Zdb field     Zdf series writer
   mantissa + ndp      field-defined ndp    runtime column ndp
           |                  |                   |
   generated peers     memory / PQ / SL     compressed blocks
                                                  |
                                       Zdb bytes + raw endpoints
```

The diagram shows who interprets each scale. Zdb also uses Zfb for row
transport. Preserve existing shards, callbacks, buffer ownership and
shutdown. No additional per-value allocation, timer or network exchange
is needed.

### 1. Numeric values from text to arithmetic and back

1. Register `zu/src/Zu128.hh` in the [public header list](../../../zu/src/CMakeLists.txt).
   Move the [wide multiply and divide primitives](../../../zu/src/ZuDecimal.hh#L128)
   with their attribution. Keep the header independent of either value
   type. Reuse [powers of ten](../../../zu/src/ZuDecimalFn.hh#L63)
   through exponent 38 and share checked scaling. Keep 64-bit limbs
   where the algorithm splits a wide word.
2. Set the decimal divisor to 10¹⁹ and derive both types’ endpoints and
   reset from 10³⁸. The [specialized division](../../../zu/src/ZuDecimal.hh#L244)
   embeds shifts 68 and 60 for 10¹⁸. Derive normalization from the new
   divisor (64 and 64) and verify against general wide division. Retain
   checked addition and subtraction. Check the high product word before
   division and the decimal bound before restoring sign. Guard null and
   zero divisors before arithmetic.
3. Widen `scale()`, `floor()`, `frac()`, `round()` and corresponding
   integer arguments and results, preserving signedness. Update
   [zu_decimal.h](../../../zu/src/zu_decimal.h#L23) and
   [zu_decimal.cc](../../../zu/src/zu_decimal.cc#L38) together, including
   integer conversion, rounding and text buffer sizes. Extend
   [ndp()](../../../zu/src/ZuDecimalFn.hh#L143) for 19 places and test
   the existing 6 and 9 place uses.
4. In [ZuFixed.hh](https://github.com/kaldron-labs/z/blob/f2f418fefa506c1309209f1faadd295d908ac3ab/zu/src/ZuFixed.hh), widen the boxed value,
   fields, constructors, initialization, parsing and formatting.
   Use Z number scanning and printing with wide accumulators. At scale
   `n`, allow up to `38 - n` significant integer digits. Account for
   the decimal point, sign and C terminator in output lengths.
5. Apply Q2 before multiplication. After handling sentinels, let
   `M = 10³⁸ − 1` and `p = 10^(targetScale − sourceScale)` for an
   increase in scale. Return null outside `[−(M / p), M / p]`.
   Otherwise multiply. Preserve division toward zero for a reduction
   in scale. Fixed-to-decimal uses target scale 19.
6. For Q9, compare equal-scale mantissas directly. Divide the
   higher-scale operand by the positive signed power of ten. Compare
   its quotient to the other operand, then its remainder to zero.
   Reverse the outcome when that operand was on the right. Before
   hashing remove factors of ten while scale remains positive.
   Canonicalize numeric zero to scale zero.

**Acceptance.** Extend [ZuDecimalTest.cc](../../../zu/test/ZuDecimalTest.cc)
and fixed-point tests for C and C++. Check ±M, ±10³⁸, null, reset,
zero, the smallest decimal increment, rounding across an integer
boundary, and the last fitting and first overflowing magnitudes of
either sign. Include a 19-digit integer above signed 64-bit maximum.
Compare −1.21 and −1.2 in both orders. Require 1.2 and 1.200 to hash
equally. Compare wide adjacent values that both convert to null.

### 2. Reflected values through generated messages

[FlatBuffers scalars](https://flatbuffers.dev/schema/#scalars) and
[Protobuf scalars](https://protobuf.dev/programming-guides/proto3/#scalar)
stop at 64 bits for integers. Z already supplies these 128-bit types.

| Format | Existing signed representation | Fixed fields |
| --- | --- | --- |
| [Zfb](../../../zfb/src/Zfb.hh#L969) | Inline `Zf.Int128` struct with two `ulong` words | `mantissa:Zf.Int128` and `ndp:ubyte` |
| [Zpb](../../../zpb/src/Zpb.hh#L372) | `Zf.Int128` message with `uint64 h = 1` and `uint64 l = 2` | `Zf.Int128 mantissa = 1` and `uint32 ndp = 2` |

Reuse each format’s `Int128Map` to split and reassemble the signed bit
pattern. Retain the two-word `Decimal` mappings at the new implicit
scale. Leave `UInt128` available for unsigned fields. Protobuf message
length depends on the encoded words.

- Change both `Values::Fixed` definitions, reflected fields and
  `FixedMap` adapters. Update [zflatc](../../../zfb/src/zflatc.cc#L853)
  and [zprotoc](../../../zpb/src/zprotoc.cc#L1990) to recognize the
  nested signed type and check its descriptor. Derive offsets, vector
  strides and alignment through the existing reflection machinery.
- Update [FlatBuffers fixtures](../../../zfb/itest/flatcdep.fbs),
  [Protobuf fixtures](../../../zpb/itest/zprotoc_values.proto),
  embedded schemas and interop peers. Regenerate outputs through the
  build. Review [Zf numeric formatting](../../../zf/src/ZfASN1.hh#L1310)
  for narrowed integer parts and assumptions about fractional precision.

**Acceptance.** Exchange scalar and repeated values in both directions
with canonical peers. Exercise mapped Protobuf values, runtime tuples,
null, zero, negative values, nonzero high words and scales 0, 12 and 19.
Check mantissa and scale separately. Numeric equality can hide a lost scale.

### 3. Direct Zdb fields through indexed reads

Build on slice 2. Resolve field and key metadata at table open using
[ZfVField::ndp](../../../zf/src/ZfStruct.hh#L1337). Share checks in the
Zdb store layer. Require 0–19 and distinguish absent from explicit zero.
Record logical type and scale in durable schema metadata. Check them
before decoding rows. A physical 16-byte column alone cannot detect a
scale change.

- Apply the same field definition to values, updates, key parameters and
  vector elements. Assert scale agreement for every non-null input.
  Preserve null and reconstruct other values with the field scale.
  Check [memory indexes](../../../zdb/src/ZdbMemStore.hh#L80) first.
- Replace PostgreSQL’s [scalar](../../../zdb_pq/src/ZdbPQ.hh#L940),
  [array](../../../zdb_pq/src/ZdbPQ.hh#L1089) and
  [read](../../../zdb_pq/src/ZdbPQ.hh#L1210) conversions through decimal.
  With the extension map a fixed field to `zfixed(n)` and a vector
  to `zfixed(n)[]` using the declared scale. The portable path uses
  sortable `bytea` and its array type.
  Define [fixed SQL functions](#server-operations-for-zfixed) once
  for all scales. Pass `n` explicitly when the function needs it.
  Retain `zdecimal` for decimal fields. Check explicit SQL integer casts,
  rounding and time conversion in [zdecimal.c](../../../zdb_pq/ext/zof/zdecimal.c)
  and [ztime.c](../../../zdb_pq/ext/zof/ztime.c) against the widened C API.
- In [SQLite](../../../zdb_sl/src/ZdbSLCodec.cc#L127), reuse `saveS128`
  and `loadS128_`. Supply field scale to scalar, vector and key-only
  readers. Preserve sortable big-endian encoding. Update declarations
  without NDP and replace tests that expect rescaling.

**Acceptance.** Insert, update, retrieve and scan ordered keys on each
enabled backend. Reopen fresh durable stores with matching and conflicting
scales. Verify 10¹⁹ at scale 12 survives, null differs from zero and both
signs order correctly across the 64-bit boundary. In an assertion-enabled
build, exercise scale mismatches including a vector element. Check that
open failures identify the table, field and stored and supplied types
and scales. Include the element index in assertion diagnostics where
available. Confirm that the declared scale survives key-only reads.

### 4. Zdf series through compression and reopen

Apply Q10 before widening the delta stages. Add the following public
option after the library declaration in [Zdf CMake](../../../zdf/src/CMakeLists.txt).
Export the same option in `Zdf.pc` using the existing
[pkg-config generator](../../../cmake/ZTargets.cmake).

```cmake
target_compile_options(Zdf PUBLIC -fwrapv)
```

Place this warning prominently above the codec description in
[ZdfCompress.hh](../../../zdf_db/src/ZdfDBCompress.hh#L7).

```cpp
// REQUIRED: Compile every use of this codec with -fwrapv.
// Signed delta and delta-of-delta arithmetic relies on wraparound
// during encoding, decoding, seeking and run-length multiplication.
```

The [series templates](../../../zdf_db/src/ZdfDBColumn.hh#L326) call the
codec inline. Build and run an installed consumer that writes, seeks and
reads through typed series handles, once with `Z::df` and once through
`Zdf.pc`. Check effective compile commands for Zdf, codec tests and
both consumer builds. Consumers that bypass both package entry points
must supply `-fwrapv` explicitly.

1. Widen fixed payloads, previous values, visitor parameters and both
   delta bases to `int128_t`. Keep short forms, sign handling, repeats
   and append reset. Extend full-width little-endian I/O to 16 bytes.
   Check remaining space before touching the payload. Account for the
   prefix and any separate reset marker. A failed write must allow a
   retry on the next block without advancing the predictors.
2. Keep the existing nested stages. Under Q10 each subtraction and
   addition wraps modulo 2¹²⁸. Apply the same rule to [seek and search](../../../zdf_db/src/ZdfDBCompress.hh#L409),
   including a skipped run’s product. Interpret the reconstructed value
   as signed. Intermediate differences may have the same bit patterns
   as numeric sentinels. Never apply Zu range checks to those differences.
3. Widen [Fixed0](../../../zdf/src/ZdfTypes.hh#L66), [Last](../../../zdf_db/src/ZdfDBBlk.hh#L29),
   block initialization and synchronization, reflected [first and last](../../../zdf_db/src/ZdfDBSchema.hh#L51)
   fields and [writer specialization](../../../zdf_db/src/ZdfDBColumn.hh#L353).
   Update fixed-type dispatch on read, write and stop. Preserve block
   offsets, counts, the five-bit scale field, floating-point compression
   and time’s signed 64-bit nanosecond contract. Check the size and
   alignment of the block index after widening the union.
4. In [Zdf.cc](../../../zdf_db/src/ZdfDBTable.cc#L78), accept runtime scales
   through 19. Replace manual scaling and the 64-bit cast with checked
   wide conversion. Preserve the existing error path for a non-null
   input that overflows. Keep the series scale stable during a run.
   On reopen retain the [schema check](../../../zdf_db/src/ZdfDBStore.cc#L495).
   A supplied scale of 3 conflicts with a stored column at scale 2.
   After successful open, read each block at its stored scale.

**Acceptance.** Extend [ZdfCompressTest](../../../zdf_db/test/ZdfCompressTest.cc)
for all three integer modes. Alternate −M, M, −M, repeat after a jump,
and test values either side of each length threshold. Check exact fit,
a one-byte shortage, spill, seek through a repeat, search on sorted
inputs and resumed append. Compare decoded values to original inputs
independently of the predictor. Exercise [series](../../../zdf_db/test/ZdfColumnTest.cc)
and [fresh-process persistence](../../../zdf_db/itest/zdfpersistencetest.cc)
at runtime scales 0, 12 and 19 across multiple blocks. Verify endpoint
metadata, count, order and scale. Compare bytes per value and latency
for repetitions, small changes and extreme jumps in the same build.

### 5. Verification and handoff

Use the [current build configuration](../../../skills/build-and-test/SKILL.md)
and existing artifacts. Batch changes at the following milestones. Keep
the configured compiler, platform, peers and flags apart from Q10.
Defer the general dependent rebuild to the last milestone.

| Milestone | Checks and exit criteria |
| --- | --- |
| Numeric core | Run `make -C zu test`. Pass slice 1 C and C++ boundary cases. |
| Reflected values and stores | Run enabled Zf, Zfb, Zpb, Zdb and backend suites with the [repository test runner](../../../docs/testing.md). Pass slices 2 and 3, including canonical exchange and fresh-store tests where configured. |
| Series | Run `make -C zdf test` and the [configured integration suite](../../../zdf/test/README.md). Pass slice 4 and confirm that installed CMake and pkg-config consumers inherit the flag. |
| Dependents | Rebuild incrementally with `make`, then run `make itest` for configured suites. Review generated artifacts, C callers, schema fixtures and docs. Run the final Valgrind leak and corruption check. |

At each milestone review the diff against [Z guidelines](../../../docs/guidelines.md),
[C++ rules](../../../docs/cpp.md), [style](../../../docs/style.md) and
[framework guidance](../../../docs/framework.md). Use the [audit checklist](../../../skills/audit/SKILL.md)
and repair findings before handoff. Record the commands, outcomes and
unavailable peers or assertion coverage. Reserve earlier Valgrind use
for diagnosing corruption. No compatibility readers or migration tests
are required.

## Alternatives Considered

These choices follow the [brainstorm](concepts_brief.md#analysis)
and [decisions Q1–Q13](goal.md#questions-and-decisions).

### Direct Zdb fields and keys

| Alternative | Benefit | Reason for rejection |
| --- | --- | --- |
| Route fixed values through `ZuDecimal` | Reuses the current 16-byte decimal storage path and gives equal values the same key. | Rejected by author (Q2–Q3). A fixed value of 10¹⁹ at scale 12 fits in 38 digits. At scale 19 it needs a mantissa of 10³⁸, which exceeds the maximum by one. The conversion would store null. |
| Append a scale byte to each key | Preserves the input scale of every value. | Rejected by author (Q4). Keys for 1.2 and 1.200 would differ. Ordering by mantissa would also put 1.2 (12) after 2 (2). Each backend would need scale-aware index comparisons. |
| Rescale exactly on write | Accepts inputs with equivalent values at different scales. | Rejected by author (Q5). Accepting `{1200, 3}` for a scale-2 field silently fixes a caller error. The caller must supply `{120, 2}` for both writes and lookups. |

### PostgreSQL fixed functions

| Alternative | Benefit | Reason for rejection |
| --- | --- | --- |
| Generate SQL overloads for pairs of scales | Separate types would identify both scales during operator lookup. | Rejected by author (Q12). Twenty types would require 2,400 comparison operators. One parameterized type covers the same-scale index operations. |
| Convert to PostgreSQL `numeric` for arithmetic | Reduces extension code. | Rejected by author (Q13). Fixed functions keep precision and truncation consistent with Zu and avoid a conversion for every operation. |

### Compile-time scale for every dataframe

A single declaration rule would let direct fields and series use the
same scale checks. The author ruled this out in Q4 because a file can
supply the scale after compilation. A `ZfFactory` column can establish
that scale at load time. Zdf keeps it stable during the run and records
it with the series and blocks.

### Zdf delta arithmetic

For `M = 10³⁸ − 1`, the sequence −M, M, −M produces successive deltas
of 2M and −2M. The second difference is −4M. A wider integer or a
general-purpose big integer library could represent those differences
exactly, at the cost of wider state or a new dependency. Q8 rules out
that cost because the reader only needs to recover the original values.
Adding a wrapped difference to the previous value recovers all 128 bits.
The same identity holds at each of the two stages.

| Alternative | Benefit | Reason for rejection |
| --- | --- | --- |
| Compute deltas in `uint128_t` | Defines wraparound in the language and removes the compiler flag dependency. | Rejected by author (Q8). Signed `int128_t` keeps the existing signed operations in both stages, including seek and run handling. This choice depends on Q10. |
| Apply `-fwrapv` across Z | Covers codec templates wherever they happen to be instantiated. | Rejected by author (Q10). Scope the flag to Zdf and its dependents. A global flag would also change optimization assumptions in unrelated modules and applications. |

## Detailed Implementation

Use this ordered list for the changes and the acceptance checks in the
[technical plan](#technical-plan) for each handoff. New files are marked below.
Update existing tests and regenerate derived
bindings in the build directory. No tracked files need deletion.

### 1. Establish one set of decimal limits and operations

| Files | Work and reason |
| --- | --- |
| New header `zu/src/Zu128.hh` | Move the high/low word product, scale product and both wide division routines here. Preserve the attribution and keep type-specific null handling in the callers. Provide the checked multiplication by a power of ten used by both types. |
| [zu/src/CMakeLists.txt](../../../zu/src/CMakeLists.txt) | Stage and install the header with Zu so downstream compilation sees the same primitives. |
| [zu/src/ZuDecimalFn.hh](../../../zu/src/ZuDecimalFn.hh) | Reuse the existing powers through 38. Extend fractional digit counting to 19, including its tuple result. Preserve explicit 6 and 9 digit callers. Keep this dependency below the value types. |
| [zu/src/ZuDecimal.hh](../../../zu/src/ZuDecimal.hh) | Move primitive definitions out. Use the shared functions for products, quotients and checked scaling. Set the integer and floating scales to 10¹⁹. Derive the half-unit rounding threshold from the scale. Return signed 128-bit values from integer operations and unsigned 128-bit values from unsigned accessors. Update both formatting paths and the scanner. Preserve truncation toward zero in the existing integer conversion. |
| [zu/src/ZuFixed.hh](https://github.com/kaldron-labs/z/blob/f2f418fefa506c1309209f1faadd295d908ac3ab/zu/src/ZuFixed.hh) | Widen the boxed mantissa, constants, constructors, initializer and arithmetic. Derive inferred scale from fractional digits, capped by 19 and remaining precision. Keep explicit scale zero distinct from inference. Implement Q2, Q7 and Q9 for both conversion directions, comparison and hashing. Use signed divisors when operating on negative values. Handle null before negation. |
| [zu/src/zu_decimal.h](../../../zu/src/zu_decimal.h), [zu/src/zu_decimal.cc](../../../zu/src/zu_decimal.cc) | Update the scale macro, declarations and definitions of integer conversion and rounding together. Allow at least 41 bytes for the longest ordinary C output including sign, point and terminator. Respect the supplied buffer length. |
| [zu/src/ZuTime.hh](../../../zu/src/ZuTime.hh) | Adjust only conversion to and from decimal seconds. One nanosecond corresponds to 10¹⁹ / 10⁹ = 10¹⁰ raw units. Use that factor in construction, assignment and `as_decimal()`. Retain the 10⁹ nanoseconds per second, existing sign normalization and two signed 64-bit fields. |
| [zu/test/ZuDecimalTest.cc](../../../zu/test/ZuDecimalTest.cc), [zu/test/ZuNumConvTest.cc](../../../zu/test/ZuNumConvTest.cc) | Update raw expectations and add the slice 1 cases. Verify 10¹⁹ and 10³⁸ powers, signed and unsigned API widths, exact-fit output and the 19th fractional digit. Compare general and constant-scale division on the same operands. |
| [zu/test/ZuTimeTest.cc](../../../zu/test/ZuTimeTest.cc), [zu/test/ZuTimeCTest.cc](../../../zu/test/ZuTimeCTest.cc) | Check one nanosecond on each side of zero and fractional seconds across a second boundary through the C++ and C conversion paths. Confirm one second still equals 10⁹ nanoseconds. |
| [packaging/tests/u/main.cc](https://github.com/kaldron-labs/z/blob/f2f418fefa506c1309209f1faadd295d908ac3ab/packaging/tests/u/main.cc) | Exercise the installed C declarations with a representable integer above the signed 64-bit maximum to catch an old return type or mismatched library. |
| [zu/README.md](../../../zu/README.md), [zu/src/EGM.md](../../../zu/src/EGM.md), [docs/z_stl_boost_folly_bde_rust.md](../../../docs/z_stl_boost_folly_bde_rust.md) | Record 38 digits, the two scale contracts, shared header, sentinel bounds and scale-independent numeric hashes. Remove the old 18/18 and 64-bit descriptions. |

### 2. Carry wide values through formats and generated types

For fixed fields, parsing through a 19/19 decimal can discard a valid
integer part before the requested scale is applied. Reuse the Zu scanners
and existing format-specific token handling. Keep syntax, range properties
and existing handling of unsupported inputs local to the format.

| Files | Work and reason |
| --- | --- |
| [zf/src/ZfJSON.cc](../../../zf/src/ZfJSON.cc), [zf/src/ZfJSON.hh](../../../zf/src/ZfJSON.hh) | Replace 18-place exponent assumptions with checked scaling. Route both quoted and numeric fixed tokens through a wide fixed path. Exercise integer conversions from the widened result before narrowing to a field type. |
| [zf/src/ZfTreeLoad.hh](../../../zf/src/ZfTreeLoad.hh), [zf/src/ZfTOML.cc](../../../zf/src/ZfTOML.cc), [zf/src/ZfTOML.hh](../../../zf/src/ZfTOML.hh) | Keep the fixed mantissa available until the field scale is known. Update TOML precision, fractional accumulation and exponent bounds. Preserve TOML token rules and existing field range checks. |
| [zf/src/ZfCSV.hh](../../../zf/src/ZfCSV.hh), [zf/src/ZfCLI.hh](../../../zf/src/ZfCLI.hh), [zf/src/ZfURI.hh](../../../zf/src/ZfURI.hh) | Remove decimal intermediates on fixed input. Use the declared scale where supplied and retain the existing escaping, field options and error paths. |
| [zf/src/ZfCBOR.hh](../../../zf/src/ZfCBOR.hh) | Keep the tag-4 signed mantissa at full width, respect scales 0–19 for fixed and use exponent −19 for decimal. Check the combined exponent before a power lookup or multiply. |
| [zf/src/ZfASN1.hh](../../../zf/src/ZfASN1.hh) | Widen the decimal string integer scratch field, its length calculation and output. Use the fixed value directly for fixed strings. Preserve binary REAL semantics and independent time precision. |
| [zf/test/ZfStructTest.cc](../../../zf/test/ZfStructTest.cc), [zf/test/ZfTupleTest.cc](../../../zf/test/ZfTupleTest.cc), [zf/test/ZfConfigTest.cc](../../../zf/test/ZfConfigTest.cc), [zf/test/ZfYAMLTest.cc](../../../zf/test/ZfYAMLTest.cc) | Exercise typed and runtime fields, JSON and tree loading with a 26-digit integer part at scale 12 and a decimal with a nonzero 19th digit. |
| [zf/test/ZfCSVTest.cc](../../../zf/test/ZfCSVTest.cc), [zf/test/ZfCLITest.cc](../../../zf/test/ZfCLITest.cc), [zf/test/ZfURITest.cc](../../../zf/test/ZfURITest.cc), [zf/test/ZfCBORTest.cc](../../../zf/test/ZfCBORTest.cc), [zf/test/ZfASN1Test.cc](../../../zf/test/ZfASN1Test.cc) | Add exact fixed and decimal round trips at each changed format boundary. Check text or integer representations separately from floating-point conversions. |
| [zfix/src/ZfixFmt.hh](../../../zfix/src/ZfixFmt.hh), [zfix/src/ZfixSBETime.hh](../../../zfix/src/ZfixSBETime.hh) | Update formatted fractional scanning, both SBE exponent offsets and the supported power range. Preserve schema-defined wire mantissa widths and exactness checks on conversion back to SBE. |
| [zfix/test/ZfixCodecTest.cc](../../../zfix/test/ZfixCodecTest.cc), [zfix/test/ZfixSBESemanticTest.cc](../../../zfix/test/ZfixSBESemanticTest.cc) | Verify a 19-place decimal and the same published SBE bytes before and after the internal scale change. Check exact and inexact reductions to a narrow wire field. |

#### FlatBuffers and Protobuf

Use the approved [wire shapes](#2-reflected-values-through-generated-messages).
Use both high and low words in fixtures. A value that fits in a signed
64-bit integer alone cannot detect every narrowing error.

| Files | Work and reason |
| --- | --- |
| [zfb/src/Zfb.hh](../../../zfb/src/Zfb.hh), [zfb/src/zflatc.cc](../../../zfb/src/zflatc.cc) | Map the fixed mantissa through the existing signed 128-bit struct. Update both directions of the map and descriptor matching, including namespace resolution. Use reflected inline layout and alignment for vectors. |
| [zfb/itest/flatcdep.fbs](../../../zfb/itest/flatcdep.fbs), [zfb/itest/zfbinclude.cc](../../../zfb/itest/zfbinclude.cc) | Define or reference the signed two-word struct in the fixture and verify that an included schema produces a native wide fixed value in the consumer. |
| [zfb/itest/zfbsave.cc](../../../zfb/itest/zfbsave.cc), [zfb/itest/zfbcheck.cc](../../../zfb/itest/zfbcheck.cc), [zfb/itest/zflatcvec.hh](../../../zfb/itest/zflatcvec.hh) | Share signed wide scalar and vector cases between exporter and generated consumer. Compare raw words and scale after reverse export. |
| [zfb/test/ZfbTest.cc](../../../zfb/test/ZfbTest.cc), [zfb/interop/zfbinterop.cc](../../../zfb/interop/zfbinterop.cc) | Update the embedded canonical schema and JSON fixtures to nest the mantissa. Verify both directions, vector stride and signed reconstruction. |
| [zpb/src/Zpb.hh](../../../zpb/src/Zpb.hh), [zpb/src/zprotoc.cc](../../../zpb/src/zprotoc.cc) | Map field 1 of the fixed message to the existing signed message and preserve field 2 for scale. Resolve its type by descriptor, including repeated and map-value uses. Preserve the independent two-word decimal type. |
| [zpb/itest/zprotoc_values.proto](../../../zpb/itest/zprotoc_values.proto), [zpb/itest/zprotoctest.cc](../../../zpb/itest/zprotoctest.cc), [zpb/itest/zprotocvalues.cc](../../../zpb/itest/zprotocvalues.cc) | Replace the scalar mantissa in the fixture, inline schemas and descriptor builders. Retain the purpose of malformed mapping fixtures. Pass wide values through generated scalar, repeated and indexed fields. |
| [zpb/test/ZpbTest.cc](../../../zpb/test/ZpbTest.cc), [zpb/test/ZpbReflectTest.cc](../../../zpb/test/ZpbReflectTest.cc), [zpb/interop/zpbinterop.cc](../../../zpb/interop/zpbinterop.cc) | Replace direct scalar access with nested word access in both native and canonical fixtures. Check exported descriptors, explicit zero, scales 18 and 19, sentinels and negative high words. Keep structural wire verification separate from numeric validity. |
| [zfb/README.md](../../../zfb/README.md), [zfb/interop/README.md](../../../zfb/interop/README.md), [zpb/README.md](../../../zpb/README.md) | Document the signed struct and message, field numbers, separate scale and decimal factor. Preserve historical benchmark records when updating live examples. |

### 3. Persist direct fields and recover their scale

Build on the wide Zfb row mapping. The direct field owns one scale for
all non-null values. Keep this rule local to Zdb. Wire messages and
runtime series still carry the scales described in slice 2 and slice 4.

| Files | Work and reason |
| --- | --- |
| [zdb/src/ZdbStore.hh](../../../zdb/src/ZdbStore.hh) | Share the fixed-field scale check across stores using the native field descriptor. Check presence separately from range at open. Provide the same assertion for non-null scalar, vector and key values. Do not rescale. |
| [zdb/src/ZdbMemStore.cc](../../../zdb/src/ZdbMemStore.cc), [zdb/src/ZdbMemStore.hh](../../../zdb/src/ZdbMemStore.hh) | Validate fields at table creation, retain native key metadata and check input while extracting values. Keep the memory comparator and key results consistent with disk backends. |
| [zdb/test/ZdbFBTest.cc](../../../zdb/test/ZdbFBTest.cc), [zdb/README.md](../../../zdb/README.md) | Exercise direct fixed fields, equality and ordered keys in memory. Document mandatory NDP, the null exception, caller responsibility in release builds and fresh-store scope. |
| [zdb_sl/src/ZdbSLCodec.hh](../../../zdb_sl/src/ZdbSLCodec.hh), [zdb_sl/src/ZdbSLCodec.cc](../../../zdb_sl/src/ZdbSLCodec.cc) | Pass the declared scale into checked and pointer fixed loaders. Write the signed mantissa with the existing sign-bit transform and load it with the inverse. Preserve the null bit pattern and the 16-byte element size. |
| [zdb_sl/src/ZdbSL.cc](../../../zdb_sl/src/ZdbSL.cc) | Carry field metadata through scalar, vector, update and key paths. Add NDP to the logical field records in `zdbsl_schema`. Update schema creation, column count, SQL bindings and validation together. Use a distinct absent value for fields without scale. Resolve schema disagreements before reading rows. |
| [zdb_sl/test/ZdbSLTest.cc](../../../zdb_sl/test/ZdbSLTest.cc) | Replace decimal normalization expectations with raw signed-word comparisons. Include a nonzero value, zero, null, both signs at the limits and checked load lengths. |
| [zdb_sl/itest/zdbsltypes.hh](../../../zdb_sl/itest/zdbsltypes.hh), [zdb_sl/itest/zdbsltest.cc](../../../zdb_sl/itest/zdbsltest.cc), [zdb_sl/itest/zdbslschematest](../../../zdb_sl/itest/zdbslschematest) | Declare the exact scalar and vector scales used by the fixture. Verify them after reopen and check that changing only the declared scale fails without mutating the store. |
| [zdb_sl/README.md](../../../zdb_sl/README.md) | Describe the fixed BLOB as a sortable signed mantissa. Reserve the decimal inspection function for 19/19 decimal values. |
| [zdb_pq/src/ZdbPQ.hh](../../../zdb_pq/src/ZdbPQ.hh) | Preserve distinct logical fixed and decimal types even when physical OIDs coincide. Bind the signed word directly in scalar and vector parameters. Pass field scale through result, array and key-only reconstruction. Avoid formatting raw fixed words as decimals in diagnostic output. |
| [zdb_pq/src/ZdbPQ.cc](../../../zdb_pq/src/ZdbPQ.cc) | Use `zfixed` and `_zfixed` OIDs with the extension. Render the field scale in column definitions and typed parameters. Read `atttypmod` alongside `atttypid` on reopen. Compare both with the field declaration. In portable mode use `zdb.meta` to distinguish logical type and scale for same-width byte columns. Publish that metadata with table creation. |
| [zdb_pq/test/ZdbPQTest.cc](../../../zdb_pq/test/ZdbPQTest.cc), [zdb_pq/itest/zdbpqtest.cc](../../../zdb_pq/itest/zdbpqtest.cc) | Declare NDP on direct fixed fields, replace the old mixed-scale key fixture and check native or portable bytes as appropriate. Compare raw mantissas and scale in projections and vectors. Reopen with a changed scale and with a same-width integer substituted for a fixed field. |
| [zdb_pq/sql/display-v1.sql](../../../zdb_pq/sql/display-v1.sql), [zdb_pq/itest/display.sql](../../../zdb_pq/itest/display.sql) | Change `decimal_text` to a factor of 10⁻¹⁹. Give `fixed_text` an explicit scale argument because the bytes alone cannot determine it. Test one raw unit at scales 0, 12 and 19, negative values and null. |
| [zdb_pq/README.md](../../../zdb_pq/README.md) | Update fixed and decimal mapping tables, display function calls, and the extension’s precision examples. Specify that changing the declared scale changes the meaning of stored data. |

#### PostgreSQL extension and the C interface

Keep the C changes in slice 1 minimal. [The packed decimal](../../../zu/src/zu_decimal.h#L23)
already contains one signed 128-bit word. Retain its layout, packing
and null representation. Change only the scale, integer signatures
(`zu_decimal_to_int`, `zu_decimal_from_int`, `zu_decimal_round`) and
output capacity. Keep the C wrappers delegating arithmetic to C++.
The [C time fields](../../../zu/src/zu_time.h#L23) and
[conversion wrappers](../../../zu/src/zu_time.cc#L104) need no new
API or arithmetic.

#### Server operations for zfixed

Q11 maps `NDP<12>` to `zfixed(12)`. Register the PostgreSQL
[type modifier](https://www.postgresql.org/docs/current/sql-createtype.html)
for 0–19. Preserve explicit zero as distinct from an unspecified scale.
The stored value and binary payload each occupy 16 bytes. Receive and
send the signed word in network order, without rescaling. Zdb already
knows the field scale when binding a parameter and decoding a result.
Verify the scalar or array type and
[column modifier](https://www.postgresql.org/docs/current/catalog-pg-attribute.html)
on open. A missing modifier on a computed SQL expression does not supply
a default scale.

Q12 uses [zdecimal.sql](../../../zdb_pq/ext/zof/zdecimal.sql) and its
[regressions](../../../zdb_pq/ext/zof/test/sql/zdecimal.sql) as the
reference for behavior and coverage. Write independent declarations
in `zfixed.sql` and PostgreSQL entry points in `zfixed.c`. Register the
type, functions, operators, operator classes and aggregates once for
all 20 values of `n`. Keep the two SQL scripts independent in the
[extension build](../../../zdb_pq/ext/zof/Makefile). Share arithmetic
in Zu through the C wrappers. A fixed value may exceed decimal range.

The [pguint128 generator](../../../zdb_pq/ext/pguint128/generate.py#L519)
handles distinct integer types. Its 91 ordered type pairs require 546
comparison operators. Here `n` is a modifier of one type. Six comparison
operators cover all same-scale uses, including array element comparisons.
Check the installed catalog for one set of signatures and exercise it at
every scale from 0 through 19.

Follow the [decimal comparator](../../../zdb_pq/ext/zof/zdecimal.c#L218).
For values at the same scale, division by the same positive power of
ten preserves equality and order. Use one three-way signed comparison
without subtracting the operands. Subtraction can overflow at opposite
extremes. Keep SQL NULL distinct from the in-band null sentinel.

| PostgreSQL facility | Implementation and verification |
| --- | --- |
| `<`, `<=`, `=`, `<>`, `>=`, `>` | Derive all six from the same comparator. Mirror the commutators, negators and planner support in `zdecimal.sql`. Check both signs, equality and adjacent wide values. |
| Default B-tree operator class | Register strategies 1–5, comparator and sort support. Exercise [unique and mixed-direction indexes](../../../zdb_pq/src/ZdbPQ.cc#L1750), [continuations](../../../zdb_pq/src/ZdbPQ.hh#L190) with inclusive and exclusive bounds, and key-only scans. |
| Default hash operator class | Use the same equality and hash all 128 mantissa bits. Compare hash lookup and sequential lookup on the same fixed-scale keys. |
| `min` and `max` | Follow [smaller and larger](../../../zdb_pq/ext/zof/zdecimal.sql#L244). Return the selected input word intact. Compare against ascending and descending scans. |
| Unary negation, addition and subtraction | Use checked mantissa arithmetic at a common scale. Match [decimal error handling](../../../zdb_pq/ext/zof/zdecimal.c#L160). Exercise both range boundaries and null propagation. |
| `sum` and `avg` | Follow the [decimal aggregates](../../../zdb_pq/ext/zof/zdecimal.sql#L265) for same-scale inputs. Accumulate mantissas and use an unscaled row count for the mean. Test empty groups, SQL NULL, cancellation and overflow. |

**Where the modifier is available.** PostgreSQL can pass a known target
modifier to [input and receive functions](https://www.postgresql.org/docs/current/sql-createtype.html).
A binary parameter can arrive without one. Its bytes already represent
the declared scale. Output and send receive just the datum. PostgreSQL
[discards modifiers in function signatures](https://www.postgresql.org/docs/current/sql-createfunction.html)
and selects [operators by operand type OIDs](https://www.postgresql.org/docs/current/catalog-pg-operator.html).
A cast can receive a [target modifier](https://www.postgresql.org/docs/current/sql-createcast.html)
but cannot rely on it for the source scale.

Zdb binds both sides of a key comparison at the field scale. Verify
indexed queries with typed parameters and no cast on the column.
In general SQL the caller must ensure the operands have a common
scale before using the operators above. PostgreSQL cannot enforce
this through the signatures. Raw 120 at scales 2 and 3 compares equal
even though 1.20 and 0.120 differ. A mixed-scale comparison needs
both scales. Never guess a missing scale from the mantissa.

**Fixed functions (Q13).** Each scale argument is a SQL `integer`.
Validate 0–19 before narrowing or looking up a power of ten. Return
SQL NULL for SQL NULL inputs. Treat the in-band null as in `zdecimal`.
The scale of a fixed result is part of the function contract. Callers
must pass it again when a subsequent operation needs it.

| SQL interface | Contract |
| --- | --- |
| `zfixed_parse(text, n)`, `zfixed_format(value, n)` | Parse a decimal at the requested scale and print exactly `n` fractional digits. Preserve trailing zeros. At zero scale omit the decimal point. Use the Zu scanner and formatter. |
| `zfixed_from_T(value, n)`, `zfixed_to_T(value, n)` | Provide named conversions for each [decimal conversion type](../../../zdb_pq/ext/zof/zdecimal.sql#L28) (`int4`, `int8`, `float4`, `float8`, `numeric`). Use `n` as the destination or source scale respectively. Check narrowing after truncation toward zero. Preserve exact decimal digits for `numeric` without a floating-point intermediate. |
| `zfixed_mul(a, b, n)`, `zfixed_div(a, b, n)` | Both operands and the result have scale `n`. For mantissas `A` and `B`, compute `(A × B) / 10ⁿ` or `(A × 10ⁿ) / B` using the wide operations in `Zu128.hh`. Guard zero divisors, truncate toward zero and check the 38-digit limit before restoring the sign. Follow [decimal errors](../../../zdb_pq/ext/zof/zdecimal.c#L191) for invalid arithmetic. |
| `zfixed_cmp(a, na, b, nb)` | Return negative, zero or positive using Q9. Compare numeric values without scaling either operand up. Retain the two-argument comparator for same-scale B-tree support. |

Keep ordinary text input and output reversible for a bare datum.
Use the signed mantissa as integer text with the same interpretation
whether a column modifier is present or absent. Preserve the decimal
extension’s `NaN` spelling for the null sentinel. Use the named functions
for decimal text. Avoid implicit casts and binary `*` or `/` operators
that would have to assume a scale. The 16-byte Zdb path bypasses text
and all conversions.

**Regression checks.** Round-trip a column through text COPY and verify
the raw word. Parse and format 1.20 at scale 2. Squaring raw 120 must
give 1440 at scale 1 and 144 at scale 2. Check negative division with a
remainder, division by zero, overflow, invalid scales and values beyond
decimal range. Compare raw 120 at scales 2 and 3 as unequal, then raw
120 and 1200 at those scales as equal. Check the fixed functions against
the C++ results at all scales and against `zdecimal` at scale 19.

| Files | Work and reason |
| --- | --- |
| New `zu/src/zu_fixed.h` and `zu/src/zu_fixed.cc` | Expose the signed word through a minimal C wrapper compatible with PostgreSQL alignment. Use existing Zu comparison and hashing primitives. Pass scale explicitly for Q13 and delegate wide products and quotients to the shared Zu helpers. Avoid reinterpreting the word as a complete C++ `ZuFixed`. |
| [zu/src/CMakeLists.txt](../../../zu/src/CMakeLists.txt), [zu/test/ZuDecimalTest.cc](../../../zu/test/ZuDecimalTest.cc) | Build and install the C wrapper. Check the C and C++ views of the same wide positive and negative values, zero and null at each supplied scale. Check comparison and hash consistency within each scale. |
| New `zdb_pq/ext/zof/zfixed.c` and `zdb_pq/ext/zof/zfixed.sql` | Declare the fixed-length type, modifier handling, I/O, functions, operators, operator classes and aggregates independently of `zdecimal.sql`. Use the existing 16-byte network conversion pattern. Never convert a fixed mantissa through `zu_decimal`. |
| [zdb_pq/ext/zof/Makefile](../../../zdb_pq/ext/zof/Makefile), [zdb_pq/ext/zof/zof.control](../../../zdb_pq/ext/zof/zof.control) | Build the new object, include the SQL declarations in the extension script, register the regression and describe the type. |
| New `zdb_pq/ext/zof/test/sql/zfixed.sql` and `zdb_pq/ext/zof/test/expected/zfixed.out` | Adapt the decimal regression cases for fixed values. Check modifier acceptance across 0–19, rejection outside that range and tables and arrays at scales 0, 12 and 19. Check same-scale comparison and index agreement, null, extrema and signed values beyond decimal range. Verify a 16-byte binary scalar and reject a mismatched column scale on Zdb reopen in the backend integration test. |
| [zdb_pq/ext/zof/EGM.md](../../../zdb_pq/ext/zof/EGM.md), [zdb_pq/README.md](../../../zdb_pq/README.md) | Document raw text and binary I/O, the same-scale operator contract and examples of Q13 functions with explicit scales. |
| [zdb_pq/ext/zof/zdecimal.c](../../../zdb_pq/ext/zof/zdecimal.c) | Keep results wide until the SQL return boundary. Check the declared integer range before narrowing casts and rounded results. Preserve PostgreSQL’s existing null and numeric error conventions. Use the C scale and output length helpers. Keep the 16-byte send and receive representation. |
| [zdb_pq/ext/zof/ztime.c](../../../zdb_pq/ext/zof/ztime.c) | At the existing decimal-to-integer call site, keep the widened result until the checked conversion to SQL `int8`. Preserve the two 64-bit time fields and existing SQL signatures. |
| [zdb_pq/ext/zof/test/sql/zdecimal.sql](../../../zdb_pq/ext/zof/test/sql/zdecimal.sql), [zdb_pq/ext/zof/test/expected/zdecimal.out](../../../zdb_pq/ext/zof/test/expected/zdecimal.out) | Refresh the old boundary examples. Cover the full negative rendering, the least decimal unit, both integer cast limits and rounding into overflow. Verify the expected output against the PGXS run. |
| [zdb_pq/ext/zof/test/sql/ztime.sql](../../../zdb_pq/ext/zof/test/sql/ztime.sql), [zdb_pq/ext/zof/test/expected/ztime.out](../../../zdb_pq/ext/zof/test/expected/ztime.out) | Verify that a nanosecond survives a decimal round trip and time subtraction still returns decimal seconds. |

Rebuild the extension against the same headers and library. Check C and
C++ results for identical inputs before interpreting PostgreSQL failures.
Leave unrelated extension types and SQL declarations alone.

### 4. Widen the Zdf series path

Apply the public flag and the header warning together. Scope flag
propagation to Zdf’s dependency interface.
Keep the existing Zdf series and predictor design while widening the
integer representations and the full-width encoding.

| Files | Work and reason |
| --- | --- |
| [zdf/src/CMakeLists.txt](../../../zdf/src/CMakeLists.txt), [cmake/ZTargets.cmake](../../../cmake/ZTargets.cmake) | Make `-fwrapv` a public Zdf compile option. In `z_install_pkg_config`, append it to `pc_cflags` for the `df` component so the installed `Zdf.pc` exports it. Check inherited flags for the codec unit and integration test targets linked to Zdf. |
| [zdf/src/ZdfCompress.hh](../../../zdf_db/src/ZdfDBCompress.hh) | Put the warning from slice 4 at the top. Widen the integer encoder and decoder, signed predictor state, callbacks, `last()`, `base()`, seek products and intermediate differences. Preserve the short forms through 40 bits. Extend the full-width branch to one prefix and 16 little-endian payload bytes. Replace its old 8-byte copies, 9-byte availability checks and bit counts together. Use loads and stores valid at arbitrary byte offsets. Preserve the floating codec’s 64-bit operations. |
| [zdf/src/ZdfTypes.hh](../../../zdf/src/ZdfTypes.hh), [zdf/src/ZdfBlk.hh](../../../zdf_db/src/ZdfDBBlk.hh), [zdf/src/ZdfSchema.hh](../../../zdf_db/src/ZdfDBSchema.hh) | Widen `Fixed0`, `Last::fixed`, block initialization and synchronization. Reflect `SeriesFixed.first` and `BlkFixed.last` as `Int128` with separate NDP. Preserve the packed offset/count/scale word. Check alignment, array stride and the cost of a 512-entry index block. |
| [zdf/src/ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh), [zdf/src/ZdfSeries.cc](../../../zdf_db/src/ZdfDBColumn.cc) | Retarget integer reader and writer specializations, fixed detection and stop logic. Retain the existing block behavior. When resuming a partial block, seek its decoder to the stored count and seed the encoder from that decoder. At rollover, start a fresh encoder so the new block decodes independently. Preserve callbacks, pins, ownership and the 64-bit nanosecond range. |
| [zdf/src/Zdf.cc](../../../zdf_db/src/ZdfDBTable.cc) | Accept runtime scales 0–19, use checked widening and remove the 64-bit mantissa cast. Distinguish source null from failed conversion. Preserve the target field’s integer range on projection and the existing column scale comparison on reopen. |
| [zdf/test/ZdfCompressTest.cc](../../../zdf_db/test/ZdfCompressTest.cc) | Test the short-form boundaries, 17-byte form, exact fit and one-byte shortage. Alternate the two 38-digit extremes, include a run across a wrap, and compare sequential decode to seek and resumed append. Include a raw delta equal to the null bit pattern. |
| [zdf/test/ZdfSeriesTest.cc](../../../zdf_db/test/ZdfColumnTest.cc), [zdf/test/ZdfStoreTest.cc](../../../zdf_db/test/ZdfDBStoreTest.cc), [zdf/test/ZdfTest.cc](../../../zdf_db/test/ZdfTest.cc) | Exercise block rollover, partial-block append and monotone search. Build runtime tuple columns from independent metadata. Check scale-19 reads, changed-scale rejection, null handling, wide projections and unchanged epoch-relative keys. |
| [zdf/itest/zdfpersistencetest.cc](../../../zdf_db/itest/zdfpersistencetest.cc) | Close the writer and reopen in a fresh process. Verify raw first and last values, block scale, middle reads and continuation at scales 0, 12 and 19 with fresh SQLite stores. |
| [packaging/tests/storage/df.cc](../../../packaging/tests/storage/df_db.cc) | Exercise typed series writes, seeks and reads using the installed SDK. Build and run through both the CMake and pkg-config storage consumer modes. Confirm that each mode supplies `-fwrapv` through Zdf’s usage requirements. |
| [zdf/README.md](../../../zdf/README.md), [zdf/src/EGM.md](../../../zdf/src/EGM.md), [zdf/test/README.md](../../../zdf/test/README.md) | Correct the 64-bit mantissa limits and the integer projection table. Explain runtime series scales, time units, the propagated wraparound requirement and how to run the boundary cases. |

### 5. Close the change

Use the [verification milestones](#5-verification-and-handoff).
Check installed headers and regenerated consumers against the same
library build. Run the configured backend and peer tests with fresh
data. Check the original decimal and fixed examples as well as the new
limits. Record which backends, assertion checks and canonical peers were
available. Keep ordinary usage sites unchanged when the widened types
already preserve their semantics. Review the final diff for residual
narrowing at I/O boundaries, new allocations and the scope of the
exported Zdf compiler option.

Release the rebuilt libraries, generated peers and PostgreSQL extension
together against fresh stores. Record that reverting to the previous
binaries and untouched old stores would omit writes made after cutover.
