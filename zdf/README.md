# Zdf

Zdf provides native tables, typed columns and I/O results for Arrow and
Parquet. Select `df` and link `Z::df`. Persistent tables and columns
are provided by [ZdfDB](../zdf_db/README.md).

## Native tables and columns

Use [ZdfTable.hh](src/ZdfTable.hh) for contiguous bulk data. A
`Zdf::Table` groups a row count and a list of column references. The
producer and consumer agree on the logical schema and column order.
Bind each `Zdf::VColumn::data` tag once and access its typed span directly.
For dictionary encoding, the span holds native integer indices. Skip the
null sentinel before indexing the separate dictionary's published labels.

For heap tuning and telemetry, native tables use `Zdf.Batch`, column
objects use `Zdf.VColumn`, and the column array uses `Zdf.Columns`.

A column's `size` counts available slots. Its span length counts published
elements, so `rows <= length <= size`. Supply the backing owner even for a
zero-length output span with reserved slots. For example, given a
reference-counted buffer owner and a pointer to 32 doubles, construct
`Zdf::Column<double>{ZuSpan<double>{ptr, 0}, owner, 32}`. The two-argument
constructor takes the capacity from the span length. To reuse the buffer
after completion, reset the span to `ZuSpan<double>{ptr, 0}` and clear
the batch row count. Truncating to zero loses the data pointer.

Holding the owner keeps the slots alive. String and byte slots contain
descriptors whose payloads can borrow callback scratch. Before retaining
these past callback return, call `column.retain(storage)` with a separate
heap-tagged `ZtCArray` or `ZtBArray`. This copies the published payloads
and updates the descriptors in place, which requires exclusive access.
Keep the destination alive and stable. For dictionary labels, retain
the label payloads at the producer before sharing the dictionary.
Fixed-width columns and dictionary indices leave the destination unchanged.

## Conversion results

[`Zdf::TblIOContext`](src/ZdfTypes.hh#L101) tracks `inRows`, `outRows` and
`error` for dataframe operations, [Arrow](../zdf_arrow/README.md) and
[Parquet](../zdf_pq/README.md). It inherits four per-value counters from
[`Zdf::ColIOContext`](src/ZdfTypes.hh#L86). Each is a zero-initialized
`uint64_t`.

| Member | Increment once when |
| --- | --- |
| `rounded` | Precision is lost and the result remains nonzero, including truncation toward zero. |
| `clamped` | A value is replaced by a range endpoint, including a clamp to zero. |
| `nulled` | A present value is replaced by null during conversion. |
| `zeroed` | A nonzero value loses all significant digits and becomes zero. |

Exact conversions and source nulls contribute nothing. Each adjustment
increments one counter. On a native read into a `float` span, a nonzero
`double` that becomes zero increments `zeroed`. Other inexact finite
conversions within range increment `rounded`.
Count every occurrence of a repeated constant
or dictionary value. Use `+=` to combine these counts
without changing row progress or the error.

<a id="reading-and-aligning-columns"></a>
