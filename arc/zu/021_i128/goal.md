# 128-bit decimal arithmetic and Zdf series

Remove `ZuFixed` throughout Z. Use `ZuDecimal` for exact decimal values,
with one signed 128-bit mantissa and a scale of 18. Keep its wide arithmetic
in `ZuDecimal.hh`. Allow 38 total digits,
of which up to 20 are to the left of the decimal point. Widen integer
conversion APIs where the new range requires it.

Use `ZuDecimal` throughout Zdf's decimal contracts, APIs and internals.
`ZdfCompress` compresses the signed 128-bit decimal mantissa. Keep the
series architecture, predictor stages and independent block decoding.

## Questions and decisions

Numbering follows the original phase. The single-decimal decision
supersedes the earlier variable-scale design.

1. **Numeric types.** Remove `ZuFixed`, its public header,
   `ZfFieldTC::Fixed` and `ZfFieldTC::FixedVec`, and their generated mappings.
   `ZuDecimal` is the sole exact decimal type, at `DECIMAL(38,18)`.
2. **Input conversion.** Validate before increasing the scale or
   narrowing. An import that promises exact decimal round trips reports
   range or precision errors for unrepresentable values. For a scale-12
   source, multiply the input mantissa by 10⁶ only after checking the
   magnitude. A Zdf series stores the result at scale 18.
3. **Database storage.** Use the existing decimal storage path and
   signed 16-byte representation for scalar fields, vectors and keys.
4. **Stored scale.** Decimal scale follows from the type. Zdb fields,
   Zdf series and Zdf blocks require no separate decimal scale.
   File adapters may retain source precision and scale for export.
5. **Field annotations.** A format precision such as `NDP<n>` can
   control presentation. It cannot change decimal storage or comparison.
6. **Compatibility.** Use fresh stores and regenerated schemas. Legacy
   `ZuFixed` APIs, wire mappings and Zdf block layouts are removed.
7. **Mantissa bounds.** Accept ordinary signed mantissas from −10³⁸ + 1
   through 10³⁸ − 1. Keep −10³⁸ reserved for reset and −2¹²⁷ for null.
8. **Compression.** Widen both signed delta stages and raw payloads in
   `ZdfCompress` to `int128_t`. Wrap differences and reconstruction
   modulo 2¹²⁸, including seek, search and repeated-run multiplication.
9. **Keys.** Use the existing signed decimal comparator and raw-word
   hash. Parse numerically equal forms such as `1.2` and `1.200` into the
   same mantissa.
10. **Compiler setting.** Compile Zdf and its dependents with `-fwrapv`.
    Propagate it through CMake and pkg-config. Document the requirement
    in `ZdfCompress.hh` for direct consumers.
11. **PostgreSQL type.** Use existing `zdecimal` and its array type with
    the extension. Use the existing portable decimal encoding otherwise.
12. **PostgreSQL operations.** Use existing `zdecimal` functions,
    operators and aggregate contracts with widened decimal bounds.
13. **Conversions.** Reuse the existing decimal C and C++ interfaces
    and check their callers before narrowing. The C representation
    remains a packed 16-byte word.

## Non-goals

- Migration of existing stores, series, or serialized data.
- Full value coverage for source columns whose precision and scale
  exceed the integer or fractional capacity of `DECIMAL(38,18)`.
- A redesign of Zdf's series and predictor architecture.
