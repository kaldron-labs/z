# 019 · Arrow integration and bulk operations

The [native batch plan](../../zdf_arrow/001_vector_schema/plan.md)
supersedes the original separate-adapter proposal. `zdf_arrow` now
links Zdf and exports `Z::df_arrow`.

The original proposal used
[`ZdfArrow::RecordBatch`](../../../zdf_arrow/src/ZdfArrow.hh#L196) for in-process
interchange and ZdfArrow's IPC streams and files when exchanging bytes.
The [original discussion](transcript.md) used checkout `425f6133e`.

## Where Arrow helps

The [feed comparison](../002_compat/feed_inputs.md#what-goes-in-the-message-body)
identifies ClickHouse `ArrowStream` and new feeds controlled at both ends
as natural uses. A broker message that must survive independent redelivery
can contain a complete IPC stream with its schema, required dictionaries
and batches. A continuous connection can amortize that setup across batches.
Deployed ILP, PostgreSQL COPY, q IPC and Remote Write feeds still need
their own codecs and acknowledgement rules. For example, distinguish a
[Prometheus stale marker](../002_compat/victoriametrics.md#storage-fit-and-remaining-work)
before ZdfArrow's NaN-to-null conversion loses that distinction.

## Should every bulk operation produce a record batch?

The strongest case for a common batch is fan-out. A recorder, an analytics
consumer and an IPC publisher can share one schema and one owned batch.
They can retain or [slice](../../../zdf_arrow/src/ZdfArrow.cc#L419) the same
columns. The adapter can build that batch once for all three. ZdfArrow's
native arrays already use Z sentinels. Only IPC output needs to construct
Arrow validity bitmaps.

The deciding cost is converting columns that callers can already consume
directly. [Zdf bulk reads](../../../zdf_db/src/ZdfDBRead.cc#L232) fill selected,
caller-owned spans at a common logical offset, including null prefixes for
later series. A price-only subscriber can provide a `double` array. A
subscriber comparing labels can read borrowed spans without packing UTF-8
or building a second dictionary. Making every caller receive a record
batch would also restrict which integer fields it could read.

Adding Arrow overloads alongside native reads would preserve that fast
path. It would put projection, dictionary lifetime and conversion policy
inside Zdf without removing a conversion. An adapter can supply the same
destination buffers through the public API. Keep compressed block decoding,
alignment and subscription state in Zdf.

## What the adapter would convert

Bind the projection once from [series descriptors](../../../zdf_db/src/ZdfDBTable.hh#L69)
and the [declared schema](../../../zdf_db/src/ZdfDBTable.cc#L130). Keep frame identity,
constants, indexes, epoch and string storage policy under application and
catalog control. An IPC dictionary alone says nothing about a Zdf key.

| Zdf bulk value | ZdfArrow native batch | Conversion |
| --- | --- | --- |
| `double`, `ZuDecimal` | Same native types | Decode into aligned, adapter-owned arrays and wrap the filled prefix with [`Array::fixed`](../../../zdf_arrow/src/ZdfArrow.cc#L211). IPC emits Float64 and Decimal128(38,18). |
| `int128_t` | Signed or unsigned integer through 64 bits | Restore the declared width, sign and null sentinel with [range checks](../../../zdf_db/src/ZdfDBTable.cc#L253). Reject declared Int128 and UInt128 at binding by default. Decimal128(38,18) cannot carry their full range. |
| Epoch-relative decimal seconds | `ZuTime` | Use [`TimeSeries::time`](../../../zdf_db/src/ZdfDBColumn.hh#L2024) for present values. Check signed Unix nanoseconds on IPC export. Zdf writes require a present time within the frame's offset range. |
| Direct text and bytes | Int32 offsets and packed payload | [Copy spans](../../../zdf_arrow/src/ZdfArrow.cc#L262) during delivery. Respect UTF-8 and Zdf's [4,093-byte direct value limit](../../../zdf_db/README.md#field-and-codec-mapping) on import. |
| Symbol labels | Dictionary of UTF-8 with Int32 indices, or plain UTF-8 | Map by label. Keep a separate immutable dictionary version per projected symbol column and extend it as labels arrive. Zdf's [codes are private](../../../zdf_db/src/ZdfDBString.hh#L79). |

[ZdfArrow normalizes input](../../../zdf_arrow/README.md#values) before the
adapter sees it. Empty text and binary, NaNs and sentinel collisions can
become null. Decimal rescaling can truncate or overflow to null. A recorder
cannot recover those distinctions from a batch. ZdfArrow handles [IPC validity
and timestamp encoding](../../../zdf_arrow/src/ZdfArrowConvert.cc#L315) and
[dictionary deltas](../../../zdf_arrow/src/ZdfArrowStream.cc#L308).

## Integration order

1. **Export a bounded projection.** Follow the [Parquet adapter](../../../zdf_pq/README.md)
   precedent for an optional component. Fix the end offset for a finite
   scan, use [`read`, `readBy` or `readTime`](../../../zdf_db/src/ZdfDBTable.hh#L121)
   to start, then continue by offset. Build batches directly from the
   filled spans. Reuse this conversion for callbacks, files and streams.
2. **Follow history into live appends.** Use [one bulk subscription](../../../zdf_db/README.md#following-batches)
   to avoid a gap. Keep caught-up local and the stream open. Compare
   `next - filled` with the expected offset to detect retention gaps.
   Finish offline positional inserts before subscribing. Keep late event
   time separate from ordered local write time for the live feed.
3. **Record incoming batches.** Bind input ordinals to the complete writer
   schema once, rejecting ambiguous names. Resolve dictionary indices to
   labels. Acquire one [frame writer](../../../zdf_db/src/ZdfDBTable.hh#L576) on its
   shard and reuse a tuple across rows. Report the completed prefix and any
   failing row. [Series can advance independently](../../../zdf_db/README.md#writing-rows).
   A batch conveys neither atomicity nor durable acknowledgement. If
   measurements justify bulk append, add a format-independent input to
   Zdf that preserves validation and completed-tuple notifications.

The [IPC writer](../../../zdf_arrow/src/ZdfArrowStream.cc#L293) rejects borrowed
batches and permits one operation at a time. Give compatible buffers a real
owner and pause the follower until completion before reusing them, or detach
borrowed buffers with `own()`. Pausing never extends the lifetime of Zdf
text or bytes. Bound outstanding rows and bytes. On import, own borrowed
input before posting to another shard.

The [original adapter proposal](../../zdf_arrow/000_init/design_draft.md#live-follow)
and [ZdfArrow scope](../../zdf_arrow/000_init/plan.md#non-goals) anticipated this
split. Verify it with a retained batch across dictionary growth, a pause
across purge, a late live append during replay, and a failed import followed
by reopen. Compare native reads, batch delivery and IPC separately for
latency, allocations and bytes copied. No timings were measured here.
