# Zdf value conversions

## External types to Z

An adapter reads the logical type and value from Arrow, Parquet or another
source and selects a [`ZfFieldTC` code](../../../zf/src/ZfStruct.hh#L203).
For example, a timestamp carried in an integer column follows the timestamp
rule. Apply these rules to the types the adapter supports.

| External logical type | Z field code | Value conversion |
| --- | --- | --- |
| Boolean | `Bool` | Preserve false and true. Null and overflow both yield false, indistinguishable from an explicit false. |
| Signed integer | `Int8`, `Int16`, `Int32`, `Int64`, `Int128` | Preserve the logical width and sign. |
| Unsigned integer | `UInt8`, `UInt16`, `UInt32`, `UInt64`, `UInt128` | Preserve the logical width and sign. |
| Floating point | `Float` | Convert to `double`. Preserve signed zero. Both NaN and an external null yield NaN, the Z null sentinel. |
| Decimal | `Decimal` | Rescale to [`ZuDecimal`](../../../zu/src/ZuDecimal.hh) with 18 decimal places. Truncate excess fractional digits toward zero. Underflow gives zero and overflow gives null. |
| Date or timestamp | `DateTime` | Convert to `ZuDateTime` using the source unit and time origin. |
| Time of day | `DateTime` | Combine the time with the date the application supplies separately at conversion time to form a `ZuDateTime`. |
| Duration or fixed-length interval | `Time` | Convert to `ZuTime` using the source unit. |
| Text, including dictionary-encoded text | `String` | Resolve dictionary codes to labels and preserve the UTF-8 bytes. |
| Binary | `Bytes` | Preserve the bytes without interpreting them as text. |

For fields with a distinct null sentinel, an external null and a present
sentinel both become the same Z null. Empty strings and zero-length byte
sequences denote null. Check integer sentinels **before widening**.
The value 255 is null for `UInt8` and remains 255 for `Int32`.

For dictionary input, apply the column's logical type to the referenced
value. The index width has no bearing on that type. A source null
consumes no index. Count conversions when the operation reaches each
[referencing row](examples.md#count-dictionary-values-by-row), including
repeated references. Unused entries contribute nothing.

## Z types to Zdf

The mapping extends [Zdf's current field support](../../../zdf_db/README.md#field-and-codec-mapping)
to `Bool` and `DateTime` while retaining six storage representations.
The `DateTime` field takes over the timestamp role in
[`SeriesType::Time`](../../../zdf/src/ZdfTypes.hh#L43). The `Time` field
represents a duration. The frame's keys determine how Zdf stores a string,
independently of any dictionary in the source.

| Z field code | Zdf representation | Stored value |
| --- | --- | --- |
| `String` in any key | Dictionary string | Look up or intern the label in the series dictionary and store its code. Null has no dictionary entry. |
| `String` outside all keys | String | Store the UTF-8 bytes directly. |
| `Bytes` | Bytes | Store the binary payload directly. |
| `Bool` | Signed 128-bit integer | Store false as 0 and true as 1. `Bool` has no distinct null sentinel. |
| `Int8` through `Int128`, `UInt8` through `UInt128` | Signed 128-bit integer | Preserve the field's width and signedness in the schema. Store the value as `int128_t`. |
| `Decimal` | 128-bit decimal | Store `ZuDecimal` with 38 significant digits and 18 decimal places. |
| `DateTime` | 128-bit decimal | Store seconds relative to the series epoch at scale 18. The [offset in nanoseconds](../../../zdf_db/src/ZdfDBColumn.hh#L2026) must be nonnegative and fit in `int64_t`. |
| `Time` | 128-bit decimal | Store the signed duration in seconds with nanosecond precision at scale 18, without applying an epoch. |
| `Float` | Double | Store the `double` value unchanged. |

Reject missing or invalid timestamps. For other fields with a distinct
null sentinel, translate it to the series null before converting the value.
For `UInt128`, 2¹²⁸−1 is null. Reject any other value above 2¹²⁷−1 before
writing the row.

Use `String` for text IDs, constants, series and projections. A bulk
`StringVec` supplies `ZuCSpan` elements. Reject `CString` and `CStringVec`.
Length-delimited strings preserve embedded zero bytes. A Parquet PLAIN
string or dictionary entry can borrow its page bytes without adding a
terminator.

`UDT` and the vector codes have no direct series mapping. A producer must
convert those fields to a supported Z type before writing them.

### Boolean columns in WriteSeries

Supply a Boolean column as a [`UInt8Vec`](../../../zf/src/ZfStruct.hh#L836)
bound to a `Bool` series. Zero means false. Every nonzero byte, including
255, means true. The adapter supplies zero for an external Boolean null
or overflow. Zdf stores the resulting Boolean as 0 or 1.

The destination selects the conversion at binding time. For a `Bool`
destination, test the raw byte for zero before any integer conversion.
For an integer destination, 255 retains its usual `UInt8` null meaning.

## Shared operation context

Define `Zdf::SeriesIOContext` and its public derivative `Zdf::DFIOContext` in [ZdfTypes.hh](../../../zdf/src/ZdfTypes.hh).
This is the shared context for dataframe bulk reads and writes. Both
`zdf_arrow` and `zdf_pq` use the same type for the whole import or export.

```cpp
struct SeriesIOContext {
  uint64_t			rounded = 0;
  uint64_t			clamped = 0;
  uint64_t			nulled = 0;
  uint64_t			zeroed = 0;

  SeriesIOContext &operator +=(const SeriesIOContext &v) {
    rounded += v.rounded;
    clamped += v.clamped;
    nulled += v.nulled;
    zeroed += v.zeroed;
    return *this;
  }
};

struct DFIOContext : public SeriesIOContext {
  uint64_t			inRows = 0;
  uint64_t			outRows = 0;
  ZuUnion<void, ZeException>	error;

  DFIOContext &operator +=(const SeriesIOContext &v) {
    SeriesIOContext::operator +=(v);
    return *this;
  }
};
```

Start each operation with zero counts and the `void` alternative.
Set `inRows` from the input range. Count each successfully processed
row once in `outRows`, including rows containing adjusted values.
A partially written tuple contributes no output row. On failure retain
the counts alongside the first `ZeException`. An adjustment alone
leaves `error` empty.

Count rows once across the selected columns. Count conversion outcomes
per cell at the stage that can still see the original value. When an
adapter uses several bulk operations, combine progress across disjoint
ranges without recounting its own input or the same conversion.
[`Zdf::DFWriteContext`](plan.md#bulk-write-context) publicly extends
`DFIOContext` with the source retry offset, original destination rank,
pre-row count, failing series, a diagnostic `partial` flag and a
`retryable` flag settled after drain. Keep the frame key, version
and owned binding description with the recovery coordinates.

Each dataframe bulk reader owns a [`Zdf::DFReaderContext`](plan.md#bulk-reader-context)
which publicly extends `DFIOContext` with `Offset next`. Expose
`const DFReaderContext &context() const`. Finite reads pass this
reference to completion. Bulk subscribers inspect `FollowCtrl::context()`
for cumulative counts, any terminal error and the logical position
to resume from. A seek or historical insert can move `next` without
increasing `outRows`.

`DFWriter` owns one `DFWriteContext` and exposes it through
`const DFWriteContext &context() const`. The application keeps the writer
handle and requests retry after its component writers drain. Retry uses
the retained coordinates and counts. A new submission starts fresh.
The writer's `rowsSubmitted()` and `rowsCompleted()` span submissions
on that handle. A loader restarting from a snapshot on a new handle
counts only the requested suffix.
Individual series readers and writers have no dataframe context.
Keep physical cursors and decoder state private. Keep format-specific
diagnostics outside the common type.
See the [operation boundaries](plan.md#shared-bulk-io-context).

## Conversion counters

Use [`Zdf::SeriesIOContext`](../../../zdf/src/ZdfTypes.hh#L86) for all conversion
paths. Its four `uint64_t` counters start at zero. `+=`
combines only these counters and leaves row
progress and errors unchanged. Classify a present value
while the original value and destination range are both available.
Each converted cell contributes to at most one counter.

| Counter | When to increment | Example |
| --- | --- | --- |
| `clamped` | A value is replaced by a range endpoint. | Exporting a present −2⁶³ as −(2⁶³−1) to `Int64`. |
| `nulled` | A present value becomes null during conversion. | Importing a valid UInt8 dictionary index 255 into a native UInt8 index span. |
| `zeroed` | A nonzero magnitude is too small to retain and becomes zero. | Converting ±10⁻²⁰ to scale 18. |
| `rounded` | The result remains nonzero and loses precision, including truncation toward zero. | Converting ±1.01 × 10⁻¹⁸ to ±10⁻¹⁸. |

Count a clamp to zero in `clamped`. Never clamp dictionary indices. Removing only
trailing zeros is exact. An exact zero, a source null and recognition of
a source type's own null sentinel add nothing. Count occurrences, even
when several cells share a dictionary entry or repeat a constant.

Counting leaves the conversion and error rules unchanged. On decimal
import only overflow to null increments `conversionErrors` and invokes
the diagnostic callback. Underflow and truncation are successful.

## Range handling for all Zdf exports

Every Zdf exporter gives the application a runtime choice of `Clamp` or
`Null` for each export. The choice applies whenever a present value falls
outside the usable range of the destination type. It is independent of
the file format, compression and batch size.

1. Recognize an existing source null first. Export it as a logical null
   without counting it as an adjustment.
2. Check the full source value against the destination's logical range
   before narrowing. Exclude any value reserved for null by the corresponding
   Z type. For integers, [`ZuCmp` minimum and maximum](../../../zu/src/ZuCmp.hh#L87)
   give the usable endpoints. Preserve values within the range.
3. For a value outside the range, apply the selected mode and continue.
   Leave the source frame unchanged.

**Always clamp required values.** The output field stays required in
both modes. An existing null in a required field still fails validation.
Clamping only applies to a present value outside the usable range.

| Mode | Optional output field | Required output field |
| --- | --- | --- |
| `Clamp` | Write the nearest usable endpoint. | Write the nearest usable endpoint. |
| `Null` | Write a logical null. | Write the nearest usable endpoint. |

For example, −2⁶³ is present in an `Int128` field. When exporting to
an optional `Int64`, `Clamp` produces −(2⁶³−1) and `Null` produces an
absent value. A required `Int64` receives −(2⁶³−1) in either mode.
Each adjustment adds one to `clamped` or `nulled` according to its effect. If the source itself was
`Int64`, −2⁶³ already meant null on input and adds nothing to the counters.

Expose the [operation context](#shared-operation-context) to the application
at completion. Accumulate the counters across all columns, batches and row
groups for that export. A conversion adjustment alone must never abort
an export or trigger an immediate error. The application decides whether
to accept the result, warn or report an error after completion.
Format and I/O failures retain their own error handling.
