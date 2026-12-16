# Goldfish annotated review report

**Target** Round 1 of the earlier variable-scale design. Line numbers refer to the original review input. The [plan snapshot](reviewed_plan.md#detailed-implementation) includes the subsequent B1 and B2 corrections.

**Status** The author resolved B1 and B2 before replacing the design with the [single-decimal plan](plan.md). The remaining entries are historical proposals. The [readiness report](implementation_readiness_report.md) records findings, severities, and evidence.

## Blockers

### B1 · Define the compiled Zdf codec boundary

**Resolved by author.** Extend Q10 so Zdf and its dependents compile with `-fwrapv`. The plan specifies a public CMake compile option, the corresponding `Zdf.pc` compiler flag, and installed-consumer checks through both package entry points. [Q10](goal.md#questions-and-decisions) · [Updated series plan](reviewed_plan.md#4-zdf-series-through-compression-and-reopen)

### B2 · Reset predictors at rollover

Replace the writer-state instruction with “Resume a partially written block by seeking its decoder to the stored count and seeding the encoder from that decoder. Initialize both predictors for a fresh block on rollover. Each block decodes using its own bytes and metadata.” Test a direct seek into a second block after a first block ending with a nonzero predictor, then repeat after reopen. [Scope, lines 588–592](reviewed_plan.md#4-widen-the-zdf-series-path)

## Major findings

### M1 · Check decimal-to-time narrowing after normalization

Share one path between construction and assignment. Truncate to whole nanoseconds and derive normalized seconds and nonnegative nanoseconds in widened arithmetic. Check seconds against the usable `ZuCmp<int64_t>` bounds before assigning. Return time null for decimal null or out-of-range normalized seconds. Add boundary checks through construction, assignment and the C wrapper. Keep 10¹⁰ raw units per nanosecond. [Scope, lines 396–398](reviewed_plan.md#1-establish-one-set-of-decimal-limits-and-operations)

### M2 · Define reset and null behavior

Propagate the corresponding raw sentinel through adjustment and fixed/decimal conversion before scaling. Order null before reset and reset before the numeric range. Compare equal sentinel kinds independently of scale and hash each kind from its raw word. Apply trailing-zero normalization only to ordinary numbers. Preserve sentinel bits in wire and database round trips, with reset at the field’s declared scale for direct persistence. Add tests for both sentinels and nearby ordinary values. [Scope, lines 393–400](reviewed_plan.md#1-establish-one-set-of-decimal-limits-and-operations)

### M3 · Apply exponents before digit truncation

Keep coefficient digits, sign and lexical fractional digit count until the exponent and destination scale are known. Compute the net shift as exponent minus lexical fractional digits plus destination scale. Discard sub-unit digits toward zero, account for zero padding, and range-check the surviving digits before constructing the mantissa. Bound exponent arithmetic. For JSON integers, check the wide result against the destination’s signed or unsigned range before constructing it. Test `0.00000000000000000001e1` and a coefficient longer than 38 digits that fits after a negative exponent. [Scope, lines 404–417](reviewed_plan.md#2-carry-wide-values-through-formats-and-generated-types)

### M4 · Preserve wide values in formatted FIX fields

Specify direct fixed scanning for ordinary and formatted FIX with existing format-aware number-scanning utilities. Apply the declared or inferred scale directly to the mantissa. Round-trip a formatted field with a 26-digit integer part at scale 12. [Scope, lines 418–419](reviewed_plan.md#2-carry-wide-values-through-formats-and-generated-types)

### M5 · Define the portable PostgreSQL manifest

Specify portable storage version 2 and list `display-v2.sql` with the corresponding display and documentation changes. Store one `zdb.meta` record per relation with the text key `relation/` followed by the hex encoding of the length-prefixed schema and relation names. Encode ordered field identifiers as length-prefixed strings with stable logical type IDs and scale bytes. Use `0xff` for absent scale and network order for multibyte values. Publish the manifest in the transaction that creates the relation and indexes. On open, validate physical layout and the complete manifest before serving data. Fail for missing, malformed or mismatched metadata. Test missing metadata, rollback and a decimal-only version mismatch. [Scope, lines 455–458](reviewed_plan.md#3-persist-direct-fields-and-recover-their-scale)

### M6 · Define SQL aggregate transition state

Specify exact signed 192-bit accumulation, a checked unscaled unsigned 64-bit count and an in-band null flag in PostgreSQL aggregate-context state. Keep arithmetic in Zu. Ignore SQL NULL rows, return SQL NULL for empty or all-SQL-NULL groups, and propagate an in-band null result if one was seen. Divide the sum by count toward zero for the mean. Range-check at finalization and raise a numeric-range SQL error on an out-of-range sum. Test that `avg(M,M)` and `sum(M,1,-1)` return `M`, and that `sum(M,M)` raises the range error. This adopts final-range checking for the new aggregates in place of the reference's bounded transitions. [Scope, line 513](reviewed_plan.md#server-operations-for-zfixed)

### M7 · Specify the dataframe row outcome on conversion failure

Stage checked conversions for the complete row using the existing scratch-value pattern before the first series append. Reuse the staged values for append and notification. On conversion failure, report the field and row offset through the writer error route with all column offsets intact. Distinguish null from projection overflow. Check destination bounds before narrowing and route overflow to the reader error callback before delivering the row. Test a later-column failure followed by a valid append and an out-of-range projection. [Scope, lines 589–591](reviewed_plan.md#4-widen-the-zdf-series-path)

### M8 · Name the backend and sanitizer acceptance checks

Require the extension-backed integration run and PGXS regressions with `Z_PGXS_EXTENSIONS=ON` through `packaging/verify-pgxs`. Require a separate portable integration run with `Z_DB_PQ_USE_PGXS=OFF`. Include Clang ASan/LSan alongside Valgrind. Record any unavailable runs as pending with their missing prerequisites. [Scope, lines 598–606](reviewed_plan.md#5-close-the-change)

### M9 · Make existing-file actions explicit

Add a file-action column to each file table with `Create` or `Modify` for every entry. Retain the statement that no tracked files need deletion. Distinguish build-generated outputs from authored file actions. [Scope, lines 381–389](reviewed_plan.md#detailed-implementation)

### M10 · State the signed comparator directly

Replace the division explanation with “At a common scale, the order of the signed mantissas matches the order of the represented values. Use a direct three-way signed comparison.” Retain the warning about subtracting opposite extremes. [Scope, lines 500–504](reviewed_plan.md#server-operations-for-zfixed)

### M11 · Cover implicit SQL operations in the common-scale contract

Extend the paragraph to comparison, grouping, distinctness, ordering, index expressions and aggregates. State that SQL callers establish a common scale for the values involved and direct mixed-scale comparisons to `zfixed_cmp(a, na, b, nb)`. Add the same rule to the documentation row. [Scope, lines 524–530](reviewed_plan.md#server-operations-for-zfixed)

### M12 · Scope the scale-19 parity test

Replace the final regression sentence with “Check fixed numeric results against C++ at all scales. At scale 19, compare shared numeric results and error cases with `zdecimal`. Check each text operation against its own format contract.” [Scope, lines 558–559](reviewed_plan.md#server-operations-for-zfixed)

## Nits

### N1 · Remove the repeated operator tally

Replace the example with the instruction to check one set of comparison signatures in the catalog and test scalar and array element comparisons across scales 0–19. [Scope, lines 493–498](reviewed_plan.md#server-operations-for-zfixed)

### N2 · Move the computed-expression scale rule

End the stored-column paragraph with the reopen check. Put this sentence under Q13. “Pass the result scale explicitly to every later operation that requires it, including calls on computed SQL expressions.” [Scope, lines 479–482](reviewed_plan.md#server-operations-for-zfixed) · [Destination, lines 532–536](reviewed_plan.md#server-operations-for-zfixed)

### N3 · Make the wrap fixtures reproducible

Specify a seek across a repeated predictor value whose skip multiplication wraps and compare the result with sequential decode. Test a first-order delta carrying the null sentinel bits using the transition from −2¹²⁶ to +2¹²⁶. [Scope, line 590](reviewed_plan.md#4-widen-the-zdf-series-path)

### N4 · Use repository vocabulary in C integration rows

Use “shared Zu routines” for the fixed wrapper and “C scale and output-length functions” for the decimal C interface. [Scope, lines 563–569](reviewed_plan.md#server-operations-for-zfixed)
