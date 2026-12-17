# Zarrow

Zarrow builds native record batches and exchanges them as Apache Arrow IPC
streams and files. Link `Z::arrow` and include `<zof/Zarrow.hh>`. Select
`arrow` in `zconfig` to build the library. The component needs the Z
foundation, Zfb and Zcomp.

## Values

| Arrow type | Native value | Arrow export |
| --- | --- | --- |
| Bool | Byte with false, true and the unsigned-byte null sentinel | Bool |
| Integers through 64 bits | Matching signed or unsigned width | Matching integer |
| Float16, Float32, Float64 | `double` | Float64 |
| Decimal32, Decimal64, Decimal128, Decimal256 | `ZuDecimal` | Decimal128(38,18) |
| Date32, Date64, Time32, Time64, Timestamp | `ZuTime` | Timestamp(ns, UTC) |
| Duration | Signed nanoseconds | Int64 |
| Utf8, LargeUtf8, Binary, LargeBinary | Int32 offsets and payload | Utf8 or Binary |
| Dictionaries of Utf8 or LargeUtf8 | Int32 codes and immutable label dictionary | Int32 dictionary of Utf8 |

Import applies the native null sentinels. Arrow NaNs, empty string or
binary values, empty dictionary labels and null dictionary labels become
null. Signed zero survives. Decimal rescaling truncates excess fractional
digits toward zero and maps out-of-range coefficients to null. An unzoned
timestamp is interpreted as UTC. Zarrow reports unsupported types such as
nested fields, extensions, calendar intervals and native 128-bit integers
when binding the schema. Timestamp export requires the instant to fit signed
64-bit nanoseconds.

`Schema::make` copies names and metadata. A schema addresses columns by
ordinal and permits duplicate names. Use `Array::fixed` or `Array::variable`
for existing buffers and `Array::copy` for transient text or binary spans.
Use `RecordBatch::make` to validate the column types and lengths.

## Reading and retention

A reader moves a batch into its callback. Compatible raw buffers borrow
input bytes through callback return. Converted and decompressed allocations
move with the batch. A slice shares compatible backing.

```cpp
Zarrow::RecordBatch saved;
Zarrow::BatchFn consume{[&saved](Zarrow::RecordBatch batch) {
  if (!batch.rows()) return;

  auto venue = batch.columns()[1].text(0);
  // Read venue now, or copy just this value into an owning string.
  ZtString<ZtStringHeapID<"Example.Venue">> ownedVenue{venue};

  batch.own();
  saved = ZuMv(batch);
}};
```

Call `own()` before retaining a batch or slice beyond the callback.
It detaches borrowed buffers and leaves owned allocations in place.
`StreamReader::feed` accepts arbitrary fragments. Call `finish()` on
transport EOF. Use `FileReader` with an owned bounded image or a path and
published length. Indexed reads decode the selected record directly. A
callback can close the file reader while its input remains stable.

## Writing and codecs

The writers accept an `OutputFn` and a fixed schema. The sink receives
immutable output storage and a completion callback. A writer accepts one
operation at a time. The sink retains its buffer through partial writes and
settles the completion once. The writer retains the submitted batch until
settlement. Call `finish()` to emit the stream terminator or complete the
file footer. Publish the file after that operation completes.

Pass `Compression::Plain`, `Compression::Lz4` or `Compression::Zstd`.
Configure paths to the corresponding installed Zcomp modules through
`Options::lz4` and `Options::zstd`. Plain IPC and raw fallback reads need
no codec module. The IPC body uses complete LZ4 or Zstandard frames.
`Options::bufferLimit` bounds the spans passed to a codec. Share one
`CodecWorker` through `Options::worker` for endpoints running on the
same worker. Drain that worker before releasing the final reference.

## Live transport

Use a worker for decoding and delivery. An Rx transport can call the
`StreamReader::feed` overload with its running `ZiMultiplex` and worker ID.
A retained input is retired back on Rx after its final use. When the
input is a borrow, the overload queues a copy before retiring the
original on Rx. The retirement callback can submit the next input
immediately. Supply an owner or a retirement callback that holds a
shared region stable across the handoff. A late subscriber needs a schema
and the current dictionary state before any dependent records.

Use `txOutput` with a Tx sink that completes on that shard. The adapter
posts completion back to the worker. Transport setup, reuse, admission
and remote acknowledgement are application responsibilities. At shutdown,
stop Rx admission, drain accepted worker operations, and drain transport
completion and retirements before destroying the reader, writer,
multiplexer or its allocator registrations.

[Native integration tests](itest/README.md) ·
[Independent interoperability test](interop/README.md)
