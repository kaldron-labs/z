## cuDF

**a cuDF column maps naturally to a Zdf series, and a cuDF table maps naturally to a Zdf dataframe.** The important distinction is that Zdf provides persistent, continuously updated storage, while cuDF provides GPU-resident data structures and computation.

## 1. Is cuDF a format or a library?

cuDF is primarily a **library**. It also defines an in-memory data representation, based on Apache Arrow, and provides serialization facilities. It has no equivalent of a standard `.parquet` file format.

There are three relevant technologies here.

| Technology | Purpose | Representation |
|---|---|---|
| Apache Parquet | Persistent storage and interchange | Compressed columnar files |
| Apache Arrow | In-memory interchange | Standardized columnar memory layout |
| NVIDIA cuDF | GPU-accelerated dataframe processing | Arrow-compatible GPU memory |
| Zdf | Embedded time-series database | Indexed, compressed series backed by Zdb |

NVIDIA provides several API layers.

- **`libcudf`** — CUDA C++ library implementing columns, tables and algorithms.
- **`pylibcudf`** — Python bindings to libcudf.
- **`cudf`** — Higher-level Python dataframe library with a pandas-like API.

For Z, **libcudf is the appropriate integration target**. There is no need to involve Python.

libcudf also provides `pack()` and `unpack()` for serializing tables into contiguous memory. I would treat these as library-specific transfer facilities and retain Parquet for portable file interchange.

[NVIDIA cuDF overview](https://docs.nvidia.com/cudf/latest/) · [libcudf serialization](https://docs.nvidia.com/cudf/latest/libcudf/api_docs/copy_split/) · [Parquet file format](https://parquet.apache.org/docs/file-format/)

## 2. Mapping Zdf to cuDF

The correspondence is remarkably close at the logical level.

| Zdf | libcudf C++ | cuDF Python |
|---|---|---|
| `Series<Decoder>` | `cudf::column` | `cudf.Series` |
| `TimeSeries` | Timestamp `cudf::column` | Datetime `Series` |
| `DataFrame` | `cudf::table` | `cudf.DataFrame` |
| Selected series range | `cudf::column_view` over materialized data | Series slice |
| Dataframe projection | `cudf::table_view` over materialized data | DataFrame selection |
| `ZfVSchema` | Column types plus separate metadata | Column names and dtypes |

NVIDIA explicitly describes a column as a homogeneous array and a table as a collection of equal-length columns. These are precisely the logical abstractions Zdf already exposes. [libcudf developer guide](https://docs.nvidia.com/cudf/latest/libcudf/developer_guide/)

There are, however, important differences.

| Property | Zdf | libcudf |
|---|---|---|
| Lifetime | Persistent, potentially indefinite | In-memory allocation |
| Storage | Compressed blocks | GPU buffers |
| Access | Asynchronous readers and writers | CUDA operations |
| Growth | Append, follow, late insertion | Finite materialized columns |
| Nulls | Sentinel values | Validity bitmask |
| Schema | Persisted, named, versioned | Types with separate naming metadata |
| Indexing | Ordered series, logical offsets | Positional rows |
| Computation | Storage-oriented reads and statistics | Parallel analytics |

Consequently, the precise mapping is a **finite snapshot or projection** of a Zdf series or dataframe into a cuDF column or table.

## 3. The current Zdf API is already well suited to this

Reviewing the current implementation, I would build directly on two existing interfaces.

### Series → column

[`ZdfSeries.hh:577`](zdf/src/ZdfSeries.hh#L577)

```cpp
void read(
  Offset first, ZuSpan<Value> dest, ReadDoneFn doneFn,
  ZmRef<Reader> *cursor = nullptr) const;
```

This already supports bounded bulk decoding into caller-provided memory, with optional reader reuse.

An adapter could allocate pinned host memory, decode directly into it, perform the necessary conversions and asynchronously transfer the resulting data to GPU memory.

### Dataframe → table

[`Zdf.hh:135`](zdf/src/Zdf.hh#L135)

```cpp
void read(
  Offset first,
  ZuSpan<const ReadColumn>,
  ReadDoneFn) const;
```

The underlying representation in [`ZdfRead.hh:33`](zdf/src/ZdfRead.hh#L33) is especially useful.

```cpp
using ColumnValue = ZuUnion<ZuDecimal, double, int128_t>;
using ColumnBuffer = ZuUnion<
  ZuSpan<ZuDecimal>, ZuSpan<double>, ZuSpan<int128_t>>;
using ReadColumn = ZuTuple<SeriesIndex, ColumnBuffer>;
```

This is already a column-oriented bulk extraction interface.

Furthermore, [`ZdfRead.cc:168–222`](zdf/src/ZdfRead.cc#L168-L222) handles:

- Common retained row ranges.
- Different logical starting offsets between series.
- Null prefixes for subsequently introduced columns.
- Coordinated completion of all selected column reads.

Those are exactly the semantics needed to construct a rectangular cuDF table.

**I would reuse this interface directly**, avoiding intermediate row objects, tuple construction and row-to-column transposition.

## 4. Type mapping

The current Zdf type system has a good correspondence with libcudf, with one significant exception.

| Zdf storage | libcudf target | Conversion |
|---|---|---|
| `double` | `FLOAT64` | Direct value transfer |
| `ZuDecimal` | `DECIMAL128`, scale `-18` | Preserve the signed mantissa |
| `TimeSeries` | `TIMESTAMP_NANOSECONDS` | Restore epoch and convert to Unix nanoseconds |
| Signed integers through 64 bits | `INT8`–`INT64` | Checked narrowing from `int128_t` |
| Unsigned integers through 64 bits | `UINT8`–`UINT64` | Checked conversion from `int128_t` |
| Full-range `int128_t` | No native integer equivalent | Explicit conversion policy required |
| Null sentinel | Validity mask | Generate bitmask |

[libcudf data types](https://docs.nvidia.com/cudf/latest/libcudf/api_docs/utility_types/) · [libcudf null masks](https://docs.nvidia.com/cudf/latest/libcudf/api_docs/column_nullmask/)

### Decimal

This is a particularly good fit.

Zdf stores an integer mantissa with 18 implied fractional digits. libcudf supports a signed 128-bit fixed-point representation.

The equivalent representations are:

```text
Zdf       ZuDecimal mantissa × 10⁻¹⁸
Parquet   DECIMAL(38, 18)
libcudf   DECIMAL128, scale -18
```

No floating-point conversion is necessary.

### Integer

This is the largest mismatch.

Zdf uses signed `int128_t` internally for all integer series. libcudf provides native integer types through 64 bits.

For dataframe columns, the persisted schema can guide the target type. For standalone integer series, the caller should be able to select the target type.

`DECIMAL128` with scale zero is another possible representation for sufficiently bounded integers, although it changes their computational type and cannot safely be assumed to cover every Zdf integer operation.

I would prohibit silent truncation.

### Time

Zdf's `TimeSeries` exposes epoch-relative decimal seconds. Its existing conversion helpers in [`ZdfSeries.hh:1733–1757`](zdf/src/ZdfSeries.hh#L1733-L1757) provide the necessary semantics.

The adapter should produce absolute Unix nanoseconds with range checking.

### Nulls

Zdf's sentinel conventions require explicit conversion to cuDF validity masks. In particular, Zdf's floating-point NaN convention means that a round trip cannot preserve the distinction between a valid NaN and a null without additional information.

## 5. How this relates to the current `zdf_pq`

The current `zdf_pq` is a file adapter with a native Parquet reader and writer, linking libzstd.

It also implements application-level semantics beyond file decoding.

- Frame selection using an ID column.
- Event-time selection and ordering.
- Frame constants.
- Runtime schema construction.
- Late insertion and duplicate preservation.
- Decimal conversion and diagnostics.

See [`ZdfPq.cc`](zdf_pq/src/ZdfPq.cc) and [`ZdfPq.hh`](zdf_pq/src/ZdfPq.hh).

These semantics are worth preserving independently of any GPU integration.

There are two useful paths between Zdf and cuDF.

```text
                   File interchange

    Zdf  ◄────►  ZdfPq  ◄────►  Parquet  ◄────►  cuDF


                   Direct GPU integration

    Zdf  ◄────►  ZdfCuDF  ◄────►  libcudf  ◄────►  GPU analytics
```

libcudf already implements Parquet reading and writing, including chunked operations. [libcudf Parquet API](https://docs.rapids.ai/api/libcudf/stable/parquet_8hpp)

### Existing Parquet interoperability

The current `zdf_pq` output should be suitable for cuDF consumption, subject to interoperability testing.

The reverse direction needs more care.

| Feature | Current `zdf_pq` reader | cuDF writer |
|---|---|---|
| Uncompressed | Supported | Available |
| Zstandard | Supported | Available |
| Snappy | Unsupported | Default |
| V1 pages | Supported | Available, default |
| V2 pages | Unsupported | Available |
| Nested columns | Unsupported | Supported |
| Varying strings | Unsupported | Supported |

The immediate incompatibility is Snappy. The current reader explicitly rejects it in [`ZdfPqRead.cc:722`](zdf_pq/src/ZdfPqRead.cc#L722).

For cuDF-generated test fixtures, I would start with:

```python
df.to_parquet(
    "ticks.parquet",
    compression="ZSTD",
    header_version="1.0",
    index=False
)
```

The schema, timestamp annotations and encodings must also fit the existing Zdf profile.

[cuDF Parquet writer options](https://docs.nvidia.com/cudf/26.12/cudf/api_docs/api/cudf.DataFrame.to_parquet/)

## 6. Recommended integration

I would introduce a separate optional **`zdf_cudf`** module alongside `zdf_pq`.

```text
zdf/
    Zdf storage and readers

zdf_pq/
    Parquet import/export

zdf_cudf/
    GPU column and table materialization
    CUDA transfer and synchronization
    libcudf type conversion
```

Keep CUDA, RMM and libcudf dependencies confined to the new module.

The two initial operations would correspond directly to the requirements already recorded in [`TODO.md:9–11`](TODO.md#L9-L11).

Conceptually:

```cpp
ZdfCuDF::column(series, first, count, options, done);

ZdfCuDF::table(frame, first, count, selection, options, done);
```

Both should be asynchronous, one-call operations returning owning libcudf objects through completion callbacks. A reader-based overload could additionally consume a bounded range from an existing reader.

For large datasets, support successive bounded batches.

### Execution model

```text
Zdb compressed blocks
         │
         ▼
Zdf bulk column readers
         │
         ▼
Pinned host column buffers
         │
         ▼
Asynchronous CUDA transfer
         │
         ▼
Type conversion / validity masks
         │
         ▼
cudf::column / cudf::table
         │
         ▼
GPU analytics
```

There is no general zero-copy path from existing Zdf storage. The compressed blocks must be decoded and the resulting data made GPU-accessible.

The performance objective should be to minimize intermediate allocations and copies, overlap decoding and transfer, and avoid blocking Zdf shard threads on GPU synchronization.

## Conclusion

I would pursue both integrations independently.

- **`zdf_pq`** for persistent, portable dataset interchange.
- **`zdf_cudf`** for direct GPU analytics over historical and live Zdf data.
- **DLPack** subsequently for tensor-oriented consumers.

The current Zdf bulk-read architecture is already a strong foundation for cuDF integration. I see no need to redesign the series or dataframe abstractions to accommodate it.

This assessment is based on the current working-tree source, including the untracked `zdf_pq` module, and NVIDIA's API documentation. I haven't run GPU interoperability tests or modified the repository.
