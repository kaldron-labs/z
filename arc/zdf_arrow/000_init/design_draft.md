# ZdfArrow · Apache Arrow interchange for Z

- **Author** hrogers-kaldron
- **Status** Draft
- **Date** 2026-12-16

## Overview

`zdf_arrow` will let Z components share native record batches in memory.
Applications can exchange data with other Arrow implementations through
IPC streams and files. A record batch groups equal-length columns under
one schema. Applications can use the same batch in all three cases.

The main reasons to build a native library are vertical integration
and heap tracking. Z applications can use one batch representation
from column construction through [Zfb](../../../zfb/README.md) metadata
encoding and [Zi](../../../zi/README.md) I/O. Operators can see which
Z heaps still hold allocations when a consumer retains a batch and
tune those heaps with the rest of the application.

The first use case in the [project goal](goal.md) is a future export from
Zdf. A batch of trades might include a timestamp, a price and a venue.
Arrow can carry the venue as plain UTF-8 strings or as integer indices
into a dictionary of UTF-8 labels. The `zdf_arrow` adapter will
[follow trades](#live-follow) from historical replay through live delivery
on one stream. Applications with columns already in memory can use
in-process exchange, streams and files without opening a database.

## The Problem

Z applications can already produce typed columns. For example,
[Zdf reads selected series into caller-supplied spans](../../../zdf_db/src/ZdfDBRead.hh#L35).
A span tells the caller where the values are. It cannot tell another
library which slots are null, how to interpret a decimal, or how long
the storage will remain available.

Each [Zdf string series](../../zdf/011_strings/plan.md#design-decisions)
has its own persistent dictionary. Code `0` might mean `XNAS` in the
venue series and `AAPL` in the symbol series. Exchanging the codes alone
would lose both meanings. [`StringSeries`](../../../zdf_db/src/ZdfDBString.hh)
keeps the codes private and returns borrowed text views. An Arrow
batch needs its own buffers or a reference that keeps compatible storage
alive for as long as the consumer holds the batch.

These differences can change results. An Arrow column can contain both
a valid floating-point NaN and a null. Converting both to a Zdf null
would lose information. Likewise, Arrow distinguishes a valid empty
string from a null, while Zdf uses empty text as its null sentinel.

Today, each application would have to solve those problems itself or
bring in another library. The [Arrow columnar format](https://arrow.apache.org/docs/format/Columnar.html)
defines the layout that independent implementations can share. Z needs
one implementation that preserves those semantics across memory, streams
and files.

## Goals

1. **Preserve the meaning of each column.** For supported types, preserve
   field names, type parameters, metadata, row order, values and validity
   across import and export. Test a valid NaN beside a null, signed zero,
   decimal precision and scale, and timestamp units and time zones.
2. **Round-trip plain and dictionary-encoded UTF-8 strings.** Use offsets
   to delimit each string and validity to distinguish empty text from
   null. For [dictionary arrays](https://arrow.apache.org/docs/format/Columnar.html#dictionary-encoded-layout),
   preserve the index type, ordering flag, indices and their validity
   together with the dictionary values and their own validity. Test
   repeated labels, non-ASCII text, empty strings and nulls. Include
   two columns whose dictionaries assign different labels to index `0`.
3. **Share native batches in memory.** Pass batches by `ZmRef` between
   Z components. A batch retains its schema, buffers and dictionaries.
   Verify that sharing a batch preserves the addresses of compatible
   buffers and that the last reference releases their storage.
4. **Deliver successive batches asynchronously under one schema.**
   A retained batch must remain readable after the stream advances or
   closes. Verify that its indices still resolve to the original labels
   when a later batch uses a larger or different dictionary. Test idle
   periods and cancellation without blocking Z I/O threads.
5. **Read and write uncompressed Arrow IPC streams and files.** Process
   streams incrementally, applying dictionary batches by ID before the
   first use of each index. For direct file access, load the required
   dictionaries and apply their deltas in footer order without decoding
   earlier record batches. Allow dictionary replacement only in streams.
   Verify both directions with an independent Arrow implementation,
   including a label first used in a later batch. For both streams and
   files, round-trip a schema with no batches and a schema with one
   zero-row batch. Preserve the schema and batch count in each case.
   Report an error if input ends before any bytes arrive.
6. **Keep production builds independent.** Build, run and test the native
   library with Zdf and without Apache Arrow, an external FlatBuffers toolchain
   or any new external dependency. Keep the independent Arrow peer in
   the optional interoperability suite.
7. **Track Z-owned allocations.** Give batch storage, dictionaries and
   IPC scratch space distinct, stable [heap IDs](../../../zm/README.md#heap-tuning).
   Reused Zi buffers retain their allocator. Account for mapped bytes
   separately from the Z heap objects that describe them.
   In an isolated test, hold a record batch with a dictionary column
   past stream shutdown, then release it. Check that the
   [outstanding block counts](../../../zm/README.md#statistics)
   across each affected heap ID return to baseline after work drains.
   Applications can use these measurements to tune reserves.

## Non-Goals

- **Applications own memory policy.** Each application decides how
  much input to accept, how much dictionary storage to use,
  how long to retain batches and what to do when a budget runs out.
  `zdf_arrow` checks IPC ranges and representable sizes, reports format
  errors and releases storage when the last owner lets go.
- The `zdf_arrow` adapter belongs to a separate project. It will own
  decompression, sentinel conversion, epoch conversion and projection.
  It will build Arrow arrays from borrowed labels on export and
  resolve incoming indices to text for
  each destination series on import. It must make any loss of the
  empty-string distinction explicit. [Live export](#live-source-order)
  assumes append-only input. Zdf storage and follower APIs stay unchanged.
- This initial release excludes compressed IPC bodies, GPU memory
  interchange, Parquet conversion and query execution.
- Full coverage of every Arrow type and extension is outside the initial
  scope. The technical plan will specify the supported string offset
  and dictionary index widths, the remaining types and how callers
  learn that an input requires an unsupported feature.

## Alternatives considered

One native batch model lets Z components and IPC writers share ownership
rules and heap tracking. The cost is maintaining the supported Arrow
layouts and testing them against independent implementations.

| Alternative | Benefit | Why we chose the native shared batch |
| --- | --- | --- |
| External Arrow runtime | Existing format support reduces implementation work. | We would have to integrate a second runtime's allocation and lifetime rules with Z heap tracking and I/O. It also adds a production dependency. |
| Zdf-only exporter | Less work for the first trade export. | Other Z producers would need their own interchange and allocation paths. |
| Separate in-memory and IPC models | Each path can specialize its layout. | Conversion adds another ownership boundary and can require a second allocation for the same values. |

## Standalone batch ownership

A Z producer builds a record batch from columns in memory and passes
a `ZmRef` to a consumer or an IPC writer. Each batch retains its schema,
the dictionary versions its indices reference and the owners of the
bytes it uses. A slice retains the same backing as its parent. Closing
the reader drops the reader's references. A consumer can keep reading
its batch without keeping the reader open.

| Backing storage | Who keeps the bytes valid | When storage can be reused |
| --- | --- | --- |
| Z heap allocation | A reference-counted owner allocated on a named Z heap | After the final reference to the allocation is released |
| Memory-mapped IPC file | A process-local owner holds the [`ZiMMapFile`](../../../zi/src/ZiFile.hh#L266) | The last local reference closes the mapping. The publisher keeps the file immutable for all readers. |
| Transport buffer | A retained buffer or a transport guarantee that prevents reuse | After all dependent reads and writes finish and the transport permits reuse |

### IPC writes and shutdown

The writer encodes Arrow metadata with [Zfb](../../../zfb/README.md)
and submits the metadata and column buffers to [Zi](../../../zi/README.md#buffers-and-streams).
Once the write is accepted, the caller can release the batch. The
pending operation retains every buffer it still uses, including the
backing for any metadata view. With `IOBuilder`, detach the finished
buffer and take its span from the returned owner. Release those
references when output completes. On cancellation or failure, drain
any outstanding I/O before releasing them.

The workload must return dependent Zi buffers before tearing down
their allocator. If a consumer can keep a batch beyond that point,
copy the affected buffers into independently owned Z storage before
delivery. Apply this rule to dictionaries as well as column values.

### Shared memory with an Apache Arrow sender

1. An [Apache Arrow C++ file writer](https://arrow.apache.org/docs/cpp/ipc.html)
   writes an uncompressed IPC file into a mapping accessible to both
   processes. Finish the file, including its footer, before publishing
   the location and exact byte length. Keep those bytes unchanged
   until all readers are finished.
2. The Z receiver maps the published region read-only with `ZiMMapFile`.
   Verify the FlatBuffers metadata with Zfb and check buffer ranges
   against the published length. Resolve IPC offsets within the local
   mapping. The receiver can read compatible column and dictionary
   buffers without copying, even at a different mapping address.
3. The shared region contains standard Arrow IPC bytes. Each process
   keeps its own objects and reference counts. No shared `ZmHeap` arena
   is required. The last local owner [closes the mapping](../../../zi/src/ZiFile.cc#L760).
   A local `ZmRef` cannot prevent another process from overwriting or
   truncating the file.

For a live stream in reusable shared memory, the transport must also
coordinate discovery, publication of complete messages, reader
attachment and retirement, and shutdown. A producer may reuse a
region only after all readers have released it. If a reader needs to
retain data beyond that point, it must copy the data before retiring
the read. [`ZiRing`](../../../zi/README.md#shared-memory-rings) is an
option when both peers implement its protocol. A standard Arrow IPC
writer alone supplies no ring coordination.

### Standalone checks

Run these checks in `zdf_arrow` without opening a Zdf store.

- Retain a batch and a slice across dictionary growth, an idle period
  and reader closure. Verify the original labels and buffer addresses.
  Cancel an idle stream and check that outstanding work drains.
- Delay output and release the producer's reference immediately after
  submission. Check metadata and values on success. Exercise failure
  and cancellation, then verify that dependent Zi buffers return before
  allocator teardown. Read an independently backed batch after teardown.
- Map a completed file, close its reader and verify that compatible
  buffers still point into the mapping. Release the last dependent
  view and check that the mapping closes. In the optional interoperability
  suite, repeat with Apache Arrow C++ as the publisher in another process.
- For a reusable transport, hold a read across an attempted reuse.
  Verify that the producer cannot overwrite borrowed bytes and that a
  copy retained past retirement survives reuse.

The [adapter checks](#adapter-checks) belong to `zdf_arrow` and cover
Zdf subscriptions, file loading, arrival order and retention gaps.

## Live follow

**Adopted decision.** Each live export through `zdf_arrow` uses one
[bulk Zdf subscription](../../../zdf_db/README.md#following-batches) for historical replay
and live updates. This avoids a gap between finishing a scan and
subscribing to new rows. Zdf fills the adapter's selected series
buffers directly during replay and live delivery. The adapter passes
each completed Arrow batch to a Z callback or an IPC stream writer.
Neither library queues completed batches.

Callers can start at an offset (`follow`), an indexed value (`followBy`)
or a timestamp (`followTime`). Use `follow(MaxOffset, …)` to start at
the current end. Both output paths follow the same rules.

1. **Build batches on the dataframe shard.** This is the execution
   context that runs the dataframe's [follower callbacks and control
   operations](../../../zdf_db/src/ZdfDBRead.hh#L153). Fix the projection and
   schema at subscription time. Supply `ReadSeries` buffers and consume
   the first `ReadRange::filled` slots of each buffer as an array.
   Skip tuple materialization. Copy borrowed payloads before the batch
   callback returns. Pause the follower until any transferred buffers
   can be reused, or transfer from separately owned storage.
   Keep a separate Arrow dictionary per projected symbol series. Map empty
   Zdf text to a null index. When a new venue appears, give the next
   batch the expanded dictionary. For IPC, send the initial dictionary
   or its delta before the batch. Earlier batches keep their original
   dictionaries.
2. **Keep the stream open at the replay boundary.** Flush batches at
   the application's row or byte limit. The adapter supplies a
   [`CaughtUpFn`](../../../zdf_db/src/ZdfDBTable.hh#L133) when subscribing. Zdf
   calls it once at the end of replay. The adapter flushes pending
   rows and notifies the local application. IPC carries no replay marker.
   Bound the delay before flushing a partial live batch so a lone trade reaches
   the consumer. An idle stream stays subscribed. Signal clean completion
   only after the final batch drains.
3. **Leave flow control to the owner.** The application can process,
   retain or queue a batch and decide when to pause or resume its
   subscription. Zi handles [slow network receivers](../../../docs/io.md#slow-receivers).
   On cancellation, stop the [follower](../../../zdf_db/src/ZdfDBRead.hh#L154)
   on its shard and retain callback state through stop completion.
   Previously delivered batches remain valid.
4. **Detect retention gaps.** After the first row, compare each offset
   with the next expected position. If retention skips unread rows,
   stop before delivering the discontinuous row and report both offsets.

### Live source order

The application appends live trades in arrival order. Arrival time is
the primary key and increases monotonically. A trade with an earlier
exchange timestamp still goes at the end. Existing rows keep their
positions throughout replay and live delivery.

Loading a disordered file may require [positional insertion](../../../zdf_db/src/ZdfDBRead.cc#L612).
Complete those inserts before subscribing to the affected dataframe.
Concurrent positional edits fall outside the live export contract.
Consecutive offsets alone cannot identify a repeated trade after an
edit. The adapter needs no edit generation under this contract.

### Completion and failure

For either output path, the adapter reports completion to the local
application. A source error or retention gap ends the subscription
with an error. A gap includes the expected and observed offsets.
Use Zi's existing error path for output failures.

[Arrow IPC](https://arrow.apache.org/docs/format/Columnar.html#ipc-streaming-format)
allows a stream to end by closing between batches. A remote reader
cannot infer producer success from a close alone. Applications that
require explicit confirmation must provide it through their transport
or application protocol. The adapter adds no private IPC messages.

### Adapter checks

Test the adapter by holding the last historical batch across an idle
period. Append one trade on a new venue and verify that it arrives once
and the retained batch still resolves its original labels. With empty
history, verify that the first live row reaches the waiting consumer.
Pause and resume from the application and check row order. Purge
unread rows during a second pause and verify the offset error.

Load a disordered file before subscribing. Verify ordered replay, then
append a trade whose exchange timestamp predates the last replayed trade.
Check that it arrives once at the next offset. At a batch boundary,
exercise clean completion, a source failure and a lost connection.
Check the local completion and Zi error paths independently of what
the remote reader can infer from the bytes it received.

*Drafted with EGM*
