# Zdf direct String and Bytes series with optional compression

- **Author** hrogers-kaldron
- **Status** Proposed
- **Date** 2026-12-17

## Overview

Phase 014 adds direct text (`String`) and binary (`Bytes`) series.
Standalone callers choose `Raw`, `Lz4`, `Snappy` or `Zstd` for new writes.
The choice can change on every open. Each value records the compression
actually used, so a single block may contain all four representations.
Zdf delegates compression to [Zcomp](../../../zcomp/README.md).

Applications write uncompressed values. Standalone readers receive a
`Zdf::CArray` for text or a `Zdf::BArray` for bytes. A raw value shadows
pinned data until callback return. An encoded value decompresses into
an owned array that moves to the callback. Symbols use dictionary codes
and never pass through Zcomp.

## The Problem

Zdf currently assigns a code to each distinct nonempty string and keeps
the dictionary in memory while the series is open. This works well for
recurring labels. For a series of unique identifiers, each value adds an
entry. Once the [dictionary limits](../../../zdf_db/README.md#string-dictionary-limits)
are reached, a new identifier can prevent the caller from appending a tuple.

[Phase 011](../011_strings/index.md) measured the difference. For 8,192
four-byte values, one repeated label took 420 bytes of Zdb records and
metadata. Distinct labels took 381,536 bytes for 32,768 bytes of input.
These figures exclude backend and replication overhead. They illustrate
the cost of unique labels and give a baseline for measuring direct storage.

Binary payloads have a separate problem. A value such as a serialized
record can contain any byte sequence. Zdf expects callers to supply UTF-8
for strings and currently has no series type for arbitrary byte sequences.

A single message can contain enough repetition to benefit from
compression. Short or high-entropy values can grow when encoded.
The [original goal](goal.md) calls for optional compression. A loader
may also change codecs as its input changes. Readers need to identify
each stored value independently of the current writer configuration.

## Goals

- Append and read `String` and `Bytes` values without creating dictionary
  entries. A series must be able to exceed the configured dictionary entry
  and text budgets through successive appends.
- Preserve input order, value boundaries and embedded zeros across close and
  reopen. A `Bytes` value must also round-trip sequences that are invalid UTF-8.
- Fit the tag, two-byte length and payload in 4,096 bytes. Allow up to
  4,093 input bytes per value or 1,365 nulls per block. Store a raw
  value whenever encoding would save no space.
- Reopen with any write policy. Resume a partial tail and insert offline
  without re-encoding existing values. Preserve mixed tags across restart.
- Support raw-only stores without plugins. Report unavailable codecs,
  unknown tags and malformed values through the relevant operation.

## Non-Goals

- Tune the dictionary or raise its limits to accommodate unique values.
- Implement a codec or parse a plugin format in Zdf. Leave Parquet
  compression and numeric predictors unchanged.
- Expose compression settings on symbol series, dataframe opens or fields.
  Dataframe writers use tag zero for direct fields.
- Keep obsolete APIs through compatibility shims. Update affected callers
  if the design changes an API.

## Design decisions

- **Q1. Resolved.** The opener selects the representation. Rename
  `openStringSeries` to `openSymSeries` and update its callers. A symbol
  series stores a dictionary index per value. Use `openStrSeries` for direct
  strings and `openByteSeries` for direct binary values.
- **Q2. Resolved.** Support all three representations in dataframes.
  Membership in any `ZfStruct` key is the sole selector for symbol storage
  on a `String` series field. Otherwise the field stores text directly.
  A `Bytes` series always stores binary values directly.
  Only a non-series `String` in key 0 can supply the series name.
  Non-series fields in secondary keys alone go into the catalog JSON.
- **Q3. Resolved.** Zero length means null for direct strings and bytes,
  matching symbols. Empty and missing values are indistinguishable.
- **Q4. Resolved.** Only `openStrSeries` and `openByteSeries` accept
  the series compression setting. Use the common Zcomp interface.
- **Q5. Resolved.** Keep the single `String` ID limit. Key 0 can also
  contain series fields, which do not contribute to the name.
- **Q6. Resolved.** Each direct value, including its framing, must fit in
  a single block. Reject oversize values before appending to any series.
- **Q7. Resolved.** Prefix each direct value with its compression byte
  and a two-byte stored length. Random reads skip earlier entries by
  stored length without loading their codecs.
- **Q8. Resolved.** Borrowed data expires at callback return. Copy any
  borrowed tuple fields or spans needed later. For standalone direct
  values, the stored tag determines ownership. Raw values shadow pinned
  bytes, including raw fallback. Encoded values move owned arrays into
  the callback. Call `own()` before retaining a shadow. See [A3](#read-ownership).

- **Q9. Resolved.** Out-of-order inserts occur during offline file loads
  with no readers. Finish callbacks and drain reads before loading.
- **Q10. Resolved.** Share `zdf.blk_bytes` between direct strings and
  bytes. Keep symbol codes on `zdf.blk_int`.
- **Q11. Resolved.** Compare each complete encoded value with the
  original input. Store raw on a tie or expansion. Nulls are always raw.
- **Q12. Resolved.** Pass one optional `libdir` to `Store::init`.
  Append the standard Zcomp filename for each requested codec and
  reuse one instance per codec per shard on demand.
- **Q13. Resolved.** Use `Compression::T` on each direct series open,
  defaulting to `Compression::Raw`. Any change, including to or from raw,
  is valid for subsequent writes. Historical values retain their tags.
  This replaces the earlier requirement to match a creation-time flag.

## Critical User Journeys

### Write and reopen a capture

Point `libdir` at the directory containing all three plugins. Open a
direct byte series with `Compression::Lz4`. Append a null, one zero
byte and 4,093 copies of one byte. Drain and release the handle. Reopen with `Snappy`, then
`Zstd`, then the default `Raw`, appending after each open. Keep the
encoded and short raw entries in one partial block. Read the mixed
history under each policy. Verify the tags, lengths, offsets and original
bytes. Retain selected values by calling `own()` and moving the arrays.

### Open without the plugin

Restart with a test `libdir` missing the LZ4 plugin. Open the mixed
series with the default policy. Read a raw value beyond an LZ4 entry
by offset and append raw data. Requesting the LZ4 value must report
a read error. Selecting LZ4 for new writes must fail the open before
modifying data. Restart with the complete directory and verify both
historical and newly appended values.

### Read a frame containing labels and unique text

Given a keyed venue string, an unkeyed message and a binary attachment,
append distinct messages past the dictionary budget while repeating a
venue. Only the venue consumes a dictionary entry. Read across a block
boundary. Copy the venue, message and attachment inside the callback.
Advance the cursor and check the copies after the callback returns.

### Receive a partial live batch

Subscribe with two slots per selected series. Append one tuple and
immediately reuse the input buffers. When the posted flush runs, the
subscriber must see the original bytes. Copy them inside the callback.
Repeat with two appends that fill the batch before the flush runs.
Both values must survive even when the second append rolls the block.

### Reject an oversized attachment

Given a dataframe with a new venue and a final binary field, submit an
attachment of 4,094 bytes. The writer must identify the field and offset
and leave every series and the dictionary unchanged. After the writer
stops, acquire a new one and write a valid tuple at the same offset.

### Load historical values out of order

Given a closed set of input files and exclusive access to the dataframe,
insert a tuple inside a full block. Reopen it in a fresh process. The new
tuple must appear at the requested rank. Each subsequent tuple must retain
all of its original fields, including the first tuple in the next block.

## Technical Plan

### Standalone series

The three public openers on `Zdf::Store` tell callers how Zdf stores each
value. The dictionary index identifies a label within one symbol series.
It does not define a sort order or a dataframe search index.

| Store opener | Value | Stored representation |
| --- | --- | --- |
| `openSymSeries` | Symbol | An index into the series dictionary |
| `openStrSeries` | String | The text bytes directly |
| `openByteSeries` | Bytes | The binary payload directly |

Keep the type check in [ZdfStore.hh](../../../zdf_db/src/ZdfDBStore.hh).
Opening a name with the wrong opener must fail before reading any values.
The two direct formats both carry bytes. The opener checks the stored
type because the payload alone cannot distinguish them.

Keep the existing `StringSeries` handle for symbols. Use `StrSeries` and
`ByteSeries` for direct text and binary. Like `openTimeSeries`, each opener
takes a compile-time create flag. The direct openers accept shard, name,
a callback receiving the typed handle and a trailing
`Compression::T compression = Compression::Raw`. The selection belongs
to this handle and governs new appends and offline insertions. Reopening
with another selection leaves the existing type, history and offsets
intact. An omitted selection always requests raw writes. A read-only
caller can use the default regardless of how the series was written.

Follow the [symbol handle convention](../../../zdf_db/README.md#symbol-column).
Share the returned handle among readers and the writer of a direct series.
Drain readers, callbacks and saves and release the handle before reopening
the same name. Independent opens build separate indexes, so one could
miss a tail rewrite by the other. No handle registry is required.

### Store configuration and codec lifetime

Declare the [public enum](../../../docs/cpp.md#enums) in namespace
`Zdf` in [Zdf.hh](../../../zdf_db/src/ZdfDBTable.hh).

```cpp
ZtEnumNS(ZdfAPI, Compression, uint8_t, Raw, Lz4, Snappy, Zstd);
```

The enum values are persisted bytes. Preserve the order and test the
numbers. Map explicitly to [Zcomp kinds](../../../zcomp/src/Zcomp.hh),
whose numeric order differs. Reserve `Compression::N` for the count.

Use `Store::init(Zdb *, DictLimits, Zi::Path libdir = {})`. Keep one
store-owned path to the trusted directory containing the three
[Zcomp plugins](../../../zcomp/README.md#build-and-install). Pass the
directory itself, typically the installed library directory on Linux
or `bin` on Windows. An empty `libdir` disables plugin loading.
Configuring the directory leaves the default write policy raw.

| Byte | Zdf selection | Plugin kind | Linux filename | Windows filename |
| ---: | --- | --- | --- | --- |
| 0 | `Compression::Raw` | None | — | — |
| 1 | `Compression::Lz4` | `Zcomp::Kind::Lz4` | `libZcomp_lz4.so` | `Zcomp_lz4.dll` |
| 2 | `Compression::Snappy` | `Zcomp::Kind::Snappy` | `libZcomp_snappy.so` | `Zcomp_snappy.dll` |
| 3 | `Compression::Zstd` | `Zcomp::Kind::Zstd` | `libZcomp_zstd.so` | `Zcomp_zstd.dll` |

```cpp
store.init(db, limits, libdir);
// After store startup
store.openByteSeries<true>(shard, name, onOpen, Zdf::Compression::Lz4);
```

A later open can select `Zstd` using the same `libdir`. On the owning
shard, resolve the selected write codec before creating a series record
or returning a handle. For historical values resolve the codec on
demand from the stored tag. Raw values, index scans and skipped entries
need no plugins.

On first use of a codec on a shard, select its fixed platform filename
from the table. Use [`ZiFile::append(libdir, filename)`](../../../zi/src/ZiFile.hh#L248)
and pass the resulting full path to [`Zcomp::Codec::load`](../../../zcomp/src/Zcomp.cc).
Handle `ZeException` and verify the returned kind. Cache the instance
on that shard. Never share a workspace across shards. Zcomp binds each
kind to its first successful path for the life of the process.

Report an invalid selection, absent `libdir` for a required codec,
missing file, failed load or wrong kind once through the requesting
open or read. Return an empty handle on open failure. Keep unrelated
codecs and raw operations available. Drain users and saves before
releasing shard references. Checksum coverage depends on the plugin.

### Block index and persistence

Add `DB::BlkBytes` in [ZdfSchema.hh](../../../zdf_db/src/ZdfDBSchema.hh).
Use the same key order and grouping as `DB::BlkInt`. Store the series ID
and block number as the key. The mutable fields are the first logical
offset and value count. Omit the numeric endpoint. Register
`zdf.blk_bytes` in store configuration and initialization. Keep payloads
in `zdf.blk_data`. Its used length bounds the stored entries. The index
needs no codec, decoded length or plugin name.

```text
Symbol        -> zdf.blk_int   -> integer codes -> zdf.dict
Direct String -> zdf.blk_bytes -> tagged entries in zdf.blk_data
Direct Bytes  -> zdf.blk_bytes -> tagged entries in zdf.blk_data
```

Keep `DB::Series::type` immutable. Use tag 9 for symbols, 10 for direct
text and 11 for direct binary, independent of write policy. Preserve
the representation through catalog JSON save and reload. Dataframe
direct fields always write raw entries.

Share framing between both direct types. In [ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh)
and [ZdfBlk.hh](../../../zdf_db/src/ZdfDBBlk.hh) use only offset and count for
direct block lookup. Leave numeric endpoints, searches and statistics
unavailable for these types.

On reopen, scan the byte index from the first retained block. Load
payloads on demand. Resume appending after the last complete entry in
the tail block. Preserve the existing shard, save failure and stop paths.
Purge advances the retained head without invalidating an active callback.

Use 64-bit `BlkOffset` throughout page addressing and retained block
counts. Complementing a 32-bit page mask would clear the high bits of
absolute positions from 2³² onward, even with only two pages retained.
The entry count within one block stays bounded by the block format.

### Dataframe series

Change `DataFrame::Codec` selection in [Zdf.cc](../../../zdf_db/src/ZdfDBTable.cc) and series
opening in [ZdfStore.cc](../../../zdf_db/src/ZdfDBStore.cc) together. Apply the
selection only to series fields. A string used to name a frame keeps its
existing meaning.

```text
Series field              Storage              Read value
String in any key      -> dictionary index  -> text from dictionary
String in no key       -> direct text       -> text
Bytes                  -> direct binary     -> bytes
```

In `DataFrame::describe`, test whether the field's `keys` mask is nonzero
after filtering for series fields. A secondary or composite key qualifies
just as a primary key does. Add no symbol flag. The `Index` property still
does not enable ordered searches on strings.

Check existing label schemas for key membership. Reopening a symbol
series with a non-key string declaration must report a type mismatch.
Only symbols participate in dictionary budget checks during tuple append.

### Null values

Every zero-length input occupies one offset and reads back as a zero-length
value. Apply this rule to standalone series, bulk reads, runtime tuples
and native objects. A one-byte payload containing zero is a non-null value.
Test both cases between nonempty values to catch offset errors.

### Block capacity and append order

Use the 4,096-byte capacity of [DB::BlkData](../../../zdf_db/src/ZdfDBSchema.hh)
for both direct types. Measure text in bytes. Check the full input length
before narrowing it or copying any data. An entry that fits an empty block
but exceeds the remaining space starts a new block. Never split a value.

Each direct entry uses this layout, including dataframe fields.

```text
[compression: 1 byte][stored length: 2 bytes LE][stored payload: length bytes]
```

The length excludes the three-byte prefix. Use byte copies for the
unaligned length following the [little-endian convention](../../../zdf_db/src/ZdfDBCompress.hh).
A raw null is `00 00 00`. One raw zero byte is `00 01 00 00`.
There is no terminator or padding. Reject inputs above 4,093 bytes
before compression, even if they would shrink. An all-null block holds
1,365 entries with one byte left. Determine rollover from the actual
stored length plus three.

Find the block by offset. Advance over each preceding entry by its
prefix and stored length. Check boundaries against the used length.
Retain the cursor for sequential reads. Skipping an encoded entry
requires no decompression.

For a standalone oversize write, fail without advancing the writer. For a
dataframe, fetch each direct field once, check its length and copy it
before the next getter can reuse scratch. Stage each append independently,
including nested appends. Validate every field before committing a symbol
or appending to any series. Persist those same bytes and bind live spans
to the appended blocks. Report the offending field. Verify that a rejected last
field leaves all series lengths and dictionary budgets unchanged and that
the next valid tuple takes the rejected tuple's position.

### Saving and loading a block

**Prepare one entry.** Accept uncompressed input. For raw writes or
nulls use tag zero. Otherwise, on the series shard, call the selected
codec's [`compressLen`](../../../zcomp/src/Zcomp.hh) with the input
length. Check the signed bound before sizing heap-identified `ZtScratch`.
The bound may exceed the block capacity. Call `compress` once into
disjoint storage. Compare the complete result with the input length.

- A strictly shorter positive result uses the selected tag and the
  returned byte count. A tie or expansion stores the original bytes
  under tag zero. The framing cost is identical in both cases.
- A failed sizing or conversion, zero result for nonempty input or
  result beyond the bound fails the write before rollover or mutation.
  Discard failed output and report the series and offset.
- Put the complete entry in the current tail or a new block. Consume scratch before it expires. Copy the complete entry
  into edit-owned storage before any asynchronous insertion wait.
  The caller can immediately reuse the original input.

**Save framed bytes.** Rollover and stop save the exact bytes readers
see in the tail. Keep the original Zdb payload record and derive insert
versus update from its state. A resumed tail updates its existing record.
Before detaching it, make the frozen block discoverable by absolute
block number in the series' pending saves. Retain its matching header
and payload through both commit callbacks. Keep the pending-save count
and writer stop semantics.

Resolve a read on the owning shard against the active tail, then pending
saves, then storage. Recheck late load completions. On success retire
the pending entry and let delivery pins drain. On failure signal affected
users through the existing save failure path. Never fall back to stale
storage. Fresh cursors must see the same values across a successful commit.

**Load on demand.** Check index counts from 1 through 1,365. Bound the
used payload by 4,096 bytes. Check that the declared number of entries
consumes it exactly. Reject unknown tags, truncated prefixes or payloads,
trailing bytes and encoded zero-length entries. Read a raw payload as
a shadow. For an encoded entry, resolve the stored tag on the shard and
pass exactly the stored bytes to [Zcomp](../../../zcomp/README.md#use-a-codec).

Use `decompressLen` to size the final `CArray` or `BArray`, checking
for errors and capping a positive estimate at 4,093 before allocating.
The estimate can exceed the actual size. Decompress into that array's
writable bytes, disjoint from the source. Check that the signed result
is positive, fits the destination and exceeds the stored length. Set
the array length to the actual count and move it into delivery. Never
retry malformed input as raw. Report the offending series and offset
through the read error path without delivering the invalid value.

### Tail resume and offline edits

Resume after the last complete entry using the stored byte count.
Preserve published bytes and their addresses while delivery pins exist.
Append only beyond them. Keep an unchanged tail intact on stop. No
plugin is needed to copy, move or skip existing framed entries.

In `Reader::loaded` and `Reader::drain`, take the decoder start and end
from the same block. If a load completes late or a paused reader resumes
after the backing changes, rebind to the current block at the next
logical offset. Extend a cursor only on the same buffer.

For offline insertion, encode the new value once under the current
write policy. Copy existing entries unchanged, including their prefixes.
Moving a successor preserves its payload byte for byte.

### Read ownership

**A3 resolved.** Each standalone direct series has one value callback
type. Text and binary use these declarations in namespace `Zdf`.

```cpp
using CArray = ZtArray<char, ZtArrayHeapID<"Zdf.CArray">>;
using BArray = ZtArray<uint8_t, ZtArrayHeapID<"Zdf.BArray">>;

using CArrayFn = ZmFn<void(CArray), ZmFnHeapID<"Zdf.CArrayFn">>;
using BArrayFn = ZmFn<void(BArray), ZmFnHeapID<"Zdf.BArrayFn">>;
```

Give every `ZmFn` in Zdf a `Zdf.` heap ID, including internal adapters.
Use the same [array type and heap ID](../../../zt/src/ZtArray.hh#L359)
through delivery so a move transfers an owned allocation. Each value's
stored tag determines ownership at runtime, including during live
delivery before the first save.

| Standalone operation | Direct text | Direct bytes |
| --- | --- | --- |
| `seek` value callback | `CArrayFn` | `BArrayFn` |
| `follow` value delivery | `CArrayFn` calls `value(CArray)` | `BArrayFn` calls `value(BArray)` |
| Bulk `read` destination | `ZuSpan<CArray>` | `ZuSpan<BArray>` |

Keep control on the returned reader. Deliver each direct value by
move with a `void` callback. Keep error, caught-up and completion
events separate. Reuse the same callback and destination types for
every write policy. Callers need no ownership selector.

**Tag zero.** Pin the source block, then use
[`value -= span`](../../../zt/src/ZtArray.hh#L741) to shadow the exact
payload. This also applies when a compression attempt did not shrink
the input. Moving a shadow preserves the borrow. Treat the bytes as
read-only. To retain a shadow, call [`own()`](../../../zt/src/ZtArray.hh#L605)
before callback return and move it into application storage.

**Tags 1–3.** Decompress directly into the final owned array. Move
that allocation into the callback or destination slot without another
payload copy. Release the reader's source reference when decoding
finishes unless other reads or shadows still need the block.

A caller can use the same retention code for every tag.
[`own()` leaves an owned allocation in place](../../../zt/test/ZtArrayTest.cc#L504).

```cpp
auto textReader = text->seek(first, [&savedText](Zdf::CArray value) {
  value.own();
  savedText = ZuMv(value);
});
auto byteReader = bytes->seek(first, [&savedBytes](Zdf::BArray value) {
  value.own();
  savedBytes = ZuMv(value);
});
```

Here the saved arrays have the corresponding Zdf types and outlive
the readers. For a bulk read, apply the same rule to each filled slot
inside completion. An owned slot survives completion until moved,
overwritten or destroyed. A shadow expires on return even if the slot,
reader or [`ReadRange{filled, next}`](../../../zdf/src/ZdfTypes.hh) survives.

**Dataframes and symbols.** Keep dataframe bulk buffers as spans and
deliver native objects or `ZfVTuple` to tuple callbacks. Keep symbol
text borrowed. Copy borrowed data before the callback returns. Preserve
the direct path from series blocks to dataframe buffers without staging
arrays or building tuples for bulk subscribers.

### Pinning direct values

Use Zdb's [`pin()` and `unpin()`](../../../zdb/src/Zdb.hh#L444) on the
owning shard. Retain a strong reference to the actual `DB::BlkData`
row and pin it before exposing a shadow array or span. For an individual
value, call the reader and unpin on return. The delivery pin is independent
of the cursor's pin so a nested seek or stop cannot release it early.
Nulls have no payload to pin.

For a batch, pin each distinct contributing block when its first
shadow or span enters the batch. The reader or batch tracks these pins explicitly.
Keep them across block changes, pauses and posted flushes. Release each
pin once after the last callback using its bytes returns, or when the
undelivered batch is discarded. A seek, stop or error during delivery
must leave the active callback's pins intact until it returns.

Pins prevent ordinary cache eviction. Preserve the published byte range
and its address across append, rollover and save. Defer any operation
that could invalidate the backing while a callback uses it. Follow
[Zdb's aborted update rule](../../../zdb/README.md#ordinary-operations)
if a pending row is aborted. Fail the affected read, discard the invalid
reference without reading or unpinning it and release the other pins.
Decoded arrays own their data and need no delivery pins.

### Offline insertion

Use the ordinary append path at the end. For earlier ranks the loader
has exclusive use of the affected series or frame. Finish subscriptions
and wait for active callbacks to return before starting. No concurrent
reader snapshots or copy-on-write scheme are needed for these edits.

Check all direct lengths before editing. Retain each prepared entry
through asynchronous saves. Locate the insertion boundary by scanning lengths.
Pack the prefix of existing entries, the new entry and the suffix in
order, starting a new block whenever an entry cannot fit. Each original
portion fits alone. This bounds the result at three blocks. For example,
inserting a raw 4,093-byte value between two raw 2,045-byte values
requires three blocks including the prefixes. Test with a following block.

Prepare the new entry and all replacement headers and payloads
before moving successors. If conversion fails, the original blocks
and offsets are still intact. Move successors tail first by the
output count minus one. Publish the replacement index after the saves.

A later-added dataframe series has an implicit null prefix. For rank
`R` before its old start `S`, inserting null advances the start to
`S + 1` without writing a value. Inserting a present value sets the
start to `R`. Write that value at physical offset zero followed by
`S - R` nulls. For example, with `S = 10` and `R = 6`, offsets 7–10
become four explicit nulls and the old first value moves to 11.
Offsets below 6 remain implicit in both cases.

This prefix can exceed three blocks. Compute the number of new blocks
from the value length and gap, shift all old blocks by that count and
stream the uncompressed prefix one block at a time. Keep the gap private
to dataframe insertion. Verify alignment after reopening.

### Series names and constants

Allow at most one non-series field in the primary key (key 0). It must
be a `String` and supplies the name. Secondary keys never contribute to
naming. A `String` field with `Series` and `Keys<1>` stores a symbol per tuple.
Remove `Series` and its value becomes a constant in the catalog JSON.

| Non-series field membership | Where the value comes from on reopen |
| --- | --- |
| Key 0, including fields also in a secondary key | The name |
| Secondary keys only | The frame JSON `constants` object |
| No key | The frame JSON `constants` object |

[ZdfStore.cc](../../../zdf_db/src/ZdfDBStore.cc) already separates these cases
in `idField` and `encodeValues`. It currently accepts at most one ID field
and requires it to be a string. The reader restores that field from the
name and rejects a duplicate copy in `constants`.

### Frame reads and writes

Extend the series, writer and reader alternatives in
[Zdf.hh](../../../zdf_db/src/ZdfDBTable.hh) and [ZdfRead.hh](../../../zdf_db/src/ZdfDBRead.hh).
Use the same text buffer for symbols and direct strings. Add a binary
buffer of `ZuBSpan` values and populate `Bytes` fields in `ZfVTuple`.
Dispatch readers and writers by the stored `SeriesInfo::codec`.
The per-value compression tag is independent of the field representation.
For dataframe direct fields require tag zero before exposing a span.

For a read into a native object or runtime tuple, match selected fields
by ID. A destination `String` can receive either decoded symbol text or
direct text regardless of its own key mask. Keep the logical type,
primary role, index, enum and flags checks. Never bind text to `Bytes`.
Reject incompatible buffers before starting. A writer still requires
the ordered schema and matching representation. Catalog opens must
match the stored schema and component tags. Keep `Index`, `Delta` and
`Delta2` unavailable on all three representations.

In [ZdfRead.cc](../../../zdf_db/src/ZdfDBRead.cc), cover finite reads, replay
and live delivery. Supply nulls before the start of a later series.
Keep the [bulk subscription](../../../zdf_db/README.md#following-batches)
path for `follow`, `followBy` and `followTime`. Replay fills the caller's
aligned buffers directly. Live delivery places spans into those buffers
using the pinned bytes of the appended blocks. A full batch can run
inline. A partial batch can outlive writer notification and flush later.

## Alternatives Considered

The Q numbers refer to the [design decisions](#design-decisions).

### Public API and schema

- **Keep `openStringSeries` or add a mode argument (Q1).** Keeping the
  old meaning would save dictionary callers a rename. A mode argument
  would put both text formats behind one entry point. Rejected by author:
  separate symbol and string openers identify the representation at the
  call site and give each callback a specific series type.
- **Limit direct storage to standalone series (Q2).** This would leave
  dataframe operations unchanged. Rejected by author: a frame would still
  exhaust its dictionary on unique text and lack a binary series type.
- **Select symbols with a separate field option (Q2).** This would let
  callers dictionary-encode repeated labels independently of key membership.
  Rejected by author: key membership already determines the representation.
  A second selector would need rules for conflicting declarations.
  Non-key labels therefore use direct storage even when they repeat.
- **Distinguish empty values from nulls (Q3).** A caller could preserve
  a present but empty binary record. Rejected by author: that distinction
  would have to survive storage, spans and tuple mappings. Both direct types
  follow the existing zero-length rule for symbols.
- **Expose compression on fields or dataframe opens (Q4).** Per-field settings
  allow selective compression. A frame setting gives all direct series
  one policy. Rejected by author: keep the setting on standalone direct
  series so compression does not change dataframe schemas or mappings.
- **Build names from several non-series key fields (Q5).** This could
  represent compound identities directly. Rejected by author: it would
  require a reversible naming format and changes to catalog loading.
  Key 0 can still combine the single string ID with series fields.

### Storage and reading

- **Split a value across blocks or store overflow separately (Q6).**
  Both would admit payloads above 4,093 bytes. Rejected by author:
  fragments need reassembly for a contiguous read, and separate payloads
  add lookups and cleanup. The single-block rule allows contiguous reads
  and lets writers reject oversize values before modifying a series.
- **Use variable-length prefixes or an offset directory (Q7).** A short
  prefix saves one byte below 128 bytes. A directory lets readers jump to
  a value. Rejected by author: fixed two-byte lengths keep append and decode
  simple. Random access pays for a scan within one block.
- **Return a block owner with each bulk read (Q8).** Rejected by
  author. Keeping a small span could pin a whole block. Zdf manages
  pins internally. The callback copies any borrowed values it needs
  later before it returns. Decoded arrays own their bytes independently
  of block storage.
- **Maintain reader snapshots during out-of-order inserts (Q9).**
  Snapshots would allow reads while an edit replaces blocks. Rejected by
  author: these edits occur during offline file loads with no readers.
  Exclusive access removes the need for snapshots. A middle insert can
  still require three output blocks to preserve input order.
- **Reuse `zdf.blk_int` for direct values (Q10).** A zero placeholder
  for the last integer would avoid another table. Rejected by author:
  direct values have no integer endpoint. The shared `zdf.blk_bytes`
  index omits that field at the cost of one additional table. Symbol
  codes remain integers and continue to use `zdf.blk_int`.

### Compression

- **Always store encoded output (Q11).** Encoding can expand the input
  beyond the block capacity. A raw tag keeps the full value limit and
  avoids paying decoding costs on expansion.
- **Accept a caller-supplied factory (Q12).** Applications could build
  their own codecs. One `libdir` lets Zdf load standard plugins on demand
  and manage per-shard reuse.
- **One codec per store or block (Q13).** Either choice reduces the
  tag overhead but complicates changing codecs in a partial tail.
  Per-value tags let new writes change policy without rewriting history.
  The trade-off is one byte per entry and less opportunity to compress
  repetition across values.

## Compatibility and resource limits

- Register the eighth Zdb table on every host before enabling direct
  series. Rebuild clients for the public union changes. Keep the existing
  `ReadRange` layout. Zdf links the Zcomp library. Raw-only deployments
  can omit `libdir`. Keep plugins for historical values in the configured
  directory until those entries have been purged or rewritten.
- Each shard can hold up to three codec workspaces. Allocate them on
  demand. Keep tag assignments stable across releases. `libdir`
  may change across process restarts if the format stays compatible.

- Existing standalone symbols retain tag 9. For dataframes, check the
  persisted schema as well as the application declaration. An older
  unkeyed `String` field can point to a dictionary component. Its stored
  key mask now implies direct text, so opening that component must fail
  before reading or writing payloads. Editing the caller alone cannot
  change the catalog. Preserve such data by exporting with the previous
  build and importing under a fresh name with the intended key masks.
  No in-place conversion or automatic fallback is planned.
- **Index.** Opening scans every retained header. A million maximum-size
  values need a million headers, about 24 MB at the current
  [24 bytes per block](../../../zdf_db/src/ZdfDBBlk.hh#L165) before page and
  allocator overhead. Purge releases whole 512-block pages. Retention
  controls this cost independently of the payload cache.
- **Pending saves.** Each outstanding save retains its framed block
  and index state. Producers can bound outstanding work
  by writing in batches, stopping and waiting for completion before
  reacquiring the writer. Delivery pins can outlast the saves.
- **Delivery.** The shortest caller buffer sets bulk subscription
  capacity. At one value per block, 65,536 slots can pin 256 MiB of
  payload per direct field, including while paused. Smaller buffers
  reduce this cost. A mixed standalone batch can hold both pins and
  owned arrays. Applications control the lifetime of retained arrays.
- A rejected length is a validation failure. Once physical edits begin,
  the existing save failure policy applies. Stop the failed writer, signal
  the application and invalidate a partially edited frame. Do not promise
  atomic recovery across independently saved series.

## Detailed Implementation Plan

Paths below are relative to the repository root. Modify existing files
unless marked new. Before editing, record the starting revision and save
`scripts/zverify --json` results for the existing files in scope, including
`zdf_pq/src/csnappy/csnappy.h`. At each handoff,
review the slice against [the engineering guidelines](../../../docs/guidelines.md),
[C++ rules](../../../docs/cpp.md), [naming rules](../../../docs/style.md)
and [audit checks](../../../skills/audit/SKILL.md). Fix findings and
rerun affected checks before moving on. Follow the [build and test
constraints](../../../skills/build-and-test/SKILL.md). Reuse the current
configuration, batch builds at the milestones and defer consumer builds
and the final Memcheck run to step 4.

### 1. Make existing dictionary users explicit

- In `zdf/src/ZdfTypes.hh`, name tag 9 `Sym`. In `zdf/src/ZdfString.hh`
  and `zdf/src/ZdfString.cc`, keep the existing dictionary implementation,
  code ordering, budgets and purge behavior. Use the symbol tag for the
  dictionary class. In `zdf/src/ZdfStore.hh`, replace `openStringSeries`
  with `openSymSeries` and keep the existing create flag and callback
  contract. Remove the old spelling from callers.
- In `zdf/src/Zdf.hh`, `zdf/src/Zdf.cc` and `zdf/src/ZdfStore.cc`, identify
  the dictionary codec as a symbol in series dispatch, dictionary
  preparation and commit, component opening and type comparison. Update
  `zdf/src/ZdfRead.hh` and `zdf/src/ZdfRead.cc` to keep the symbol cursor
  paired with the text buffer. Keep existing dictionary reads working
  throughout this slice. Switch unkeyed strings to direct storage in step 3.
- In `zdf/test/ZdfSeriesTest.cc`, `zdf/test/ZdfStoreTest.cc`,
  `zdf/test/ZdfOpenFailureTest.cc`, `zdf/test/ZdfTest.cc` and
  `zdf/itest/zdfpersistencetest.cc`, update dictionary opens and mark
  fixtures that exercise dictionary behavior with key membership.
  Preserve non-series identity fields. Update runtime schema fixtures
  alongside native declarations to keep the same field masks.
- In `packaging/tests/storage/df.cc`, move the installed dictionary
  round trip to the new opener. Defer the consumer build to step 4.
- **Handoff.** Build the Zdf unit and integration targets once. Run both
  suites. Require the existing dictionary limits, failed saves, retained
  labels, partial tail and SQLite reopen tests to pass.

### 2. Deliver standalone direct series with optional compression

- Declare [`CArray` and `BArray`](#read-ownership) in `zdf/src/ZdfTypes.hh`
  and the corresponding value callbacks in `zdf/src/ZdfSeries.hh`.
  Give every Zdf `ZmFn` a named `ZmFnHeapID` with the `Zdf.` prefix,
  including open, read, follow, error, stop and completion paths. Follow the
  [callback guidelines](../../../docs/framework.md#callbacks).
- In `zdf/src/Zdf.hh`, declare the [compression enum](#store-configuration-and-codec-lifetime).
  Add `ZtEnumImplNS(Compression)` beside `OpenMode` in `zdf/src/ZdfStore.cc`.
  Keep public policy configuration in the store API. The lower-level
  framing code can pass the one-byte tag to library helpers without
  including `Zdf.hh` recursively.
- In `zdf/src/ZdfTypes.hh`, assign series types 10 and 11 to direct text
  and binary. Keep one handle type per logical value type. Preserve
  `ReadRange` and existing structured bindings.
- In `zdf/src/ZdfSchema.hh`, declare and derive the byte index table.
  Match the series ID, block number, offset and count widths of
  `DB::BlkInt`. In `zdf/src/ZdfStore.cc`, instantiate the reflected
  record and FlatBuffers form, register the eighth table in `dbCf`
  and initialize it with the other block tables.
- In `zdf/src/ZdfStore.hh`, hold and return the typed table, select it
  before the float fallback and add both public openers. Keep the shard,
  name, callback and create flag conventions. Add
  `Compression::T compression = Compression::Raw` after the callback.
  In `openSeries_` and `insertSeries`, keep series type checks independent
  of the selection. Pass the selection to the new handle for future
  writes. Use raw for dataframe components.

- In `cmake/ZComponents.cmake`, add `comp` to `Z_PRIVATE_df`. Keep concrete
  plugins out of Zdf's production dependencies. For unit and integration
  tests, add `comp_snappy`, `comp_lz4` and `comp_zstd` to the existing
  `df` role dependencies. In `zdf/test/CMakeLists.txt` and
  `zdf/itest/CMakeLists.txt`, depend on all three plugin targets as in
  the [Zcomp test setup](../../../zcomp/itest/CMakeLists.txt). Pass their
  shared directory via `$<TARGET_FILE_DIR:Zcomp_lz4>` to the test
  harness. Preserve the SQLite `ZDB_MODULE` setting. Only the harness
  reads the environment.
- In `zdf/src/ZdfStore.hh` and `zdf/src/ZdfStore.cc`, add the optional
  `Zi::Path libdir` parameter to `Store::init`. Store the directory once
  and [append the standard filename](#store-configuration-and-codec-lifetime)
  on first use. Provide slots for all three plugins on each shard.
  Resolve the requested write codec on the shard before opening or
  creating a direct series. Resolve historical tags during reads.
  Keep the mapping, kind check and Zcomp calls
  inside the library. The index scan worker never touches a codec.
  Release references in `Store::final` after work drains.

- Add `zdf/src/ZdfBytes.hh` (new) for shared tag and length framing and typed
  text and byte decoding. Expose the `StrSeries` and `ByteSeries` aliases
  for the two decoder specializations. Register it as a public header in
  `zdf/src/CMakeLists.txt` so installed Store users can instantiate both
  types. Use `ZuCSpan` and `ZuBSpan` for writer input and internal framing.
  Encode a complete entry or leave position and count unchanged. Distinguish
  a full tail from an invalid input before invoking rollover. Verify
  resume against the used length and stored count.
- In `zdf/src/ZdfSeries.hh`, define `IndexBlkMask` as a `BlkOffset`
  before complementing it in `pushBlk`, `setBlk` and `purge`. Widen
  `blkCount()`, its local count in `length()` and the forwarding method
  in `zdf/src/ZdfString.hh` to preserve the full width. Keep page-local
  indexes and per-block entry counts separate.
- In `zdf/src/ZdfBlk.hh` and `zdf/src/ZdfSeries.hh`, factor endpoint
  handling away from offset and count. Specialize the series traits for
  direct decoders. Share block lookup, rollover, pending saves, purge and
  shutdown with the existing series. Cover forward and reverse seeks,
  block resume and offline insertion. Keep numeric predictor and splice
  paths unchanged. For an asynchronous edit, prepare the new framed
  entry before waiting and keep its bytes in edit-owned storage.
- In `zdf/src/ZdfSeries.cc`, implement shared [per-value conversion](#saving-and-loading-a-block)
  for the two direct types. Declare helpers in `zdf/src/ZdfBytes.hh`.
  Select raw or encoded bytes once, before testing tail space. A
  rollover retries the prepared entry without repeating compression.
  Bound decoded capacity and write directly into the final array.
- In `zdf/src/ZdfSeries.hh`, save complete framed blocks unchanged.
  Derive insert versus update in `saveBlk` and `editSave` from the
  original record. In `Reader::loadBlk` and completion, consult the
  pending block until both saves commit. Keep the pending count
  through completion and release the save's pin independently of
  delivery pins.

- In `zdf/src/ZdfSeries.hh`, keep writer inputs and decoder views as
  spans. For standalone direct readers, use the [array callbacks](#read-ownership)
  in `seek` and move the array through the `follow` event to the
  receiver's value method. In `Reader::drain`, use `ZuMv` at each
  handoff, including assignment to a bulk slot. Avoid passing an
  lvalue through the event or callback. Keep pause, resume and stop
  on the reader. Reuse cursors only on the same series. Preserve the
  value type across callback replacement, replay and live delivery.
  Leave the numeric and symbol callback signatures unchanged.
- Use the tag of each entry, including in live and pending blocks.
  Shadow raw payloads. Decode all other payloads into owned arrays.
  Preserve the same heap ID through delivery. Use
  [`ZtArray::own()`](../../../zt/src/ZtArray.hh#L605) for retention.

- In `zdf/src/ZdfSeries.hh`, implement [delivery pins](#pinning-direct-values)
  using the existing block references and Zdb pin counts. Pair each
  delivery pin with explicit release on the shard. Keep cursor and
  writer pins independent. For bulk reads, collect one pin per distinct
  backing block and transfer responsibility to the join or batch before
  component completion. Avoid any unpinned interval during the handoff.
  Exclude `readVec` for both direct types because it can accumulate
  shadows across callbacks.
  Exclude `locate()`, `find()`, `Ctrl::findFwd()`, `Ctrl::findRev()`
  and decoder search for both direct types.
  Check these exclusions at compile time in `zdf/test/ZdfSeriesTest.cc`.
- In `zdf/src/ZdfSeries.hh`, replace the two fixed edit outputs for direct values
  with capacity for three. Prepare all N outputs of an ordinary splice
  before shifting successors by N minus one. Handle a [new prefix](#offline-insertion)
  separately. For stored length L followed by G = S − R nulls,
  the first block fits `floor((4093 - L) / 3)` nulls. Pack the rest
  in groups of up to 1,365. Shift by the full prefix block count and
  stream the prefix without allocating an array proportional to G.
  Save all replacements before publishing the new head, offsets and tail.
- In `zdf/test/ZdfCompressTest.cc`, assert the four numeric tags,
  unaligned little-endian lengths, empty input, 4,093 and 4,094 bytes,
  input above 65,535, 1,365 nulls and rollover on the next entry.
  Test equal, shorter and longer encoded output. For each plugin check
  a repetitive maximum-length value, short inputs and incompressible
  data. Verify disjoint buffers, unchanged input and one compression
  attempt across rollover. Exercise inflated decoded bounds, malformed
  frames, trailing bytes, bad lengths, invalid tags and count mismatches.
- In `zdf/test/ZdfSeriesTest.cc`, exercise both openers, wrong-type
  opens, all four policies, embedded zeros, invalid UTF-8 in bytes,
  reverse positioning, partial tails, purges and three-block insertion.
  Verify offset and count after rejected writes.

  Seed a small retained window with a nonzero head just below block 2³².
  Load, append across the boundary, seek, purge a page and reopen.
  Check absolute positions, retained count and length without allocating
  the preceding pages.
- In `zdf/test/ZdfOpenFailureTest.cc`, exercise byte-index scan, header
  commit and payload save failures separately. Verify error completion,
  stop and release. Fail compression of the new entry before a splice
  and check that no successor moved and no replacement was submitted.
  Delay a resumed tail's payload commit across rollover. Read the same
  offsets with fresh cursors before and after commit. Check one header
  and payload per block across updates to a tail containing several tags.
  Hold several saves outstanding. Check that stop waits, that failure
  reaches affected readers and that a successful drain allows writer
  reacquisition without leaked pending entries.
- In `zdf/test/ZdfStoreTest.cc`, omit `libdir` for raw operations, then
  load all three codecs from one directory. Verify that each standard
  filename resolves under that directory. Check missing files, wrong
  kinds, invalid selections, two shards and reuse per kind on the same
  shard. Verify a failed create leaves
  the name free. Reopen existing direct series with every pair of
  old and new policies, including empty series and after purge.
  Confirm the stored type and earlier bytes never change.
- In `zdf/test/ZdfSeriesTest.cc`, use identical seek, follow and bulk
  callback types across policies. Check callback heap IDs, cursor reuse,
  callback replacement and bulk slot reuse. Mix all four tags in a
  block and across a rollover. Include live, pending and persisted data.
  For tag zero, including fallback, verify a move preserves the shadow.
  Stop or reposition during delivery, call `own()` before return and
  verify detachment and retention after eviction. For each encoded
  tag verify the decoder's destination address survives delivery,
  `own()` and a subsequent move. Check independence after reader stop.
  Exercise a mixed bulk completion under cache pressure. Pins must
  balance whether or not the application retains values.
- Share a handle between readers and writer. Pause a follower and delay
  another load across rollover. Verify unchanged earlier values and one
  delivery per new offset. Drain all users before reopening the name.
  Check immediate writer input reuse. Insert with a different codec
  in the middle and verify unchanged predecessor and successor bytes,
  including the tag and length of each original entry.
- In `zdf/itest/zdfpersistencetest.cc`, pass `libdir` to child processes.
  Use fresh processes for alternate test directories so existing Zcomp
  bindings cannot mask missing files. Run the
  [mixed history](#write-and-reopen-a-capture) and
  [missing plugin](#open-without-the-plugin) journeys for both types
  across restarts. Inspect index and payload independently. Exercise
  an unchanged tail, a resumed tail and a cold read-only SQLite open
  with separate workers. Put the first encoded entry after 512 headers.
  Check codec access only on the owning shard, including a read that
  fails once on a missing historical plugin. Raw entries and entries
  using available codecs remain readable.
- **Handoff.** Run Zdf unit and integration suites. Require smaller
  payloads for compressible values, raw fallback without expansion,
  exact logical values, no direct dictionary entries, unchanged numeric
  results and clean stop after injected failures.

### 3. Bind direct fields to dataframe tuples

- Give existing untagged dataframe callbacks in `zdf/src/Zdf.hh` and
  `zdf/src/ZdfRead.hh` Zdf heap IDs too. Cover `FollowCtrl::DeliverFn`,
  native tuple and writer callbacks, `DataFrame::LocateFn`, and
  the function parameters of `run`, `invoke` and `saveStarts`. Propagate
  the types to `zdf/src/Zdf.cc`, `zdf/src/ZdfStore.cc` and callers.
- In `zdf/src/Zdf.hh`, extend `DataFrame::Codec`, the series handles and
  the writer handles for both direct types. Route native objects containing
  a `Bytes` series through the checked path alongside strings. Preserve
  the fast path for purely numeric native objects.
- In `zdf/src/Zdf.cc`, make `DataFrame::describe` select the codec from
  the series field type and key mask. Reject unsupported index and predictor
  properties before component creation. In `zdf/src/ZdfStore.cc`, dispatch
  all three codecs when finding and creating components. Compare the
  restored codec with the supplied schema and the component tag. Keep the
  existing primary ID and constants logic. Check key masks after JSON
  decoding, including a key containing both ID and series fields.
- In `zdf/src/Zdf.cc`, dispatch by concrete writer at compile time
  in `DFWriter::start` and `DFWriter::Insert::apply`. Only
  `StringSeries::Writer` gets a label slot and calls `writeCode` or
  `insertCode`. Both symbol and direct text take `ZuCSpan`, so testing
  the value type would route direct text to the dictionary. Direct
  writers use `write` and the private `insertAt_` with their actual
  spans. In `Insert::validate`, exclude `ZuCSpan` and `ZuBSpan` at
  compile time before instantiating numeric `Neighbors<Value>`.
- Select the staged append path for every frame containing symbols,
  direct text or bytes. Once direct fields exist, a frame can require
  staging even with an empty `m_labels`. Keep the numeric fast path.
  In `DFWriter::prepare`, fetch each direct value once, validate its full
  length and copy it into storage local to that append before the next
  getter can reuse its temporary buffer. Complete all checks before
  `commitLabels`. In `appendTuple`, capture each direct span from the
  bytes just appended and retain its pinned block through notification,
  including nested appends. Pass the backing references internally so
  each bulk follower can acquire its own pins before notification ends.
  Never queue spans into getter scratch or append-local storage. Apply
  the same rule to an insertion at the end. Send notifications only
  after every series has advanced. On validation failure, discard
  staged state and follow the existing writer error and stop path. Include
  the field and logical offset so a new writer can retry at that offset.
- In the same file, make `DFWriter::Insert` own the direct inputs before
  the first asynchronous wait. A series writer may start much later than
  the call to `insertAt`. Preserve present values and implicit nulls when
  updating series starts. Finish validation for every series before
  committing a new symbol or moving a block.
- In `zdf/src/ZdfRead.hh`, add `ZuBSpan` to `SeriesValue` and the matching
  destination span to `SeriesBuffer`. Keep their alternative order aligned
  with the arrays in `ReadBatch`. Add both direct cursor types. In
  `zdf/src/Zdf.cc`, map both text codecs to the existing text buffer
  and bytes to the new binary buffer. Fill dataframe spans directly
  from pinned block views, bypassing standalone array construction.
  Use the reflected `String` and `Bytes` accessors in `DataFrame::Mapping`
  for native and runtime objects.
  In the read mapping alone, allow the two text representations to
  match under the [logical field checks](#frame-reads-and-writes).
  Keep `DataFrame::compatible` strict for writers and catalog opens.
- In `zdf/src/ZdfRead.cc`, exclude both span types from ordered lookup
  dispatch. Check the selected buffer type and bounds before dispatching
  reads. Keep the component pins in `ReadJoin` through finite bulk
  completion. For replay, transfer them to the receiving batch before
  `loaded()` returns, even when the outer pump is already running.
  Preserve the logical range across an implicit null prefix.
- In `zdf/src/ZdfRead.hh` and `zdf/src/ZdfRead.cc`, track pins with
  the batch in `FollowCtrl`. In `append`, pin each newly contributing
  block before filling the first slot that refers to it. In `deliver`,
  keep the active pins through callback return, including nested writes.
  Preserve pending pins while paused. Release discarded pins on seek,
  stop or failure, including cancellation before a posted flush. A stale
  flush must never access released storage. Keep `BatchFn` delivery
  free of tuple construction, field setters and per-tuple callbacks.
  Preserve native and projected tuple delivery for tuple subscribers.
- In `zdf/src/Zdf.cc`, keep the finite read batch alive while
  the reader populates and delivers each callback's object. Owning
  fields copy through their setters. Applications copy any borrowed
  values they need before returning.
- In `zdf/test/ZdfStoreTest.cc`, exercise primary, composite and secondary
  keys, a secondary constant, a second non-series primary field, keyed
  bytes and unkeyed strings. Compare native and runtime schemas, including
  a reopen by name alone. Reject codec mismatches, invalid properties and
  incompatible buffers. Read stored symbols into unkeyed strings in a
  smaller, reordered native schema and a runtime tuple schema. Check
  finite and live reads. Reject text versus binary, a conflicting writer
  and a catalog reopen with a changed representation. Check a later
  series introduced by a minor version.
- In `zdf/test/ZdfTest.cc`, mix symbols, direct text, bytes and numbers.
  Exercise a computed getter, oversize final fields, nulls and zero bytes,
  projections in a different order, native borrowed and owning fields,
  pause and resume across the 32-tuple batch boundary, and reentrant live
  delivery. Repeat the rejection with a bytes-only native tuple and a
  direct-only runtime tuple to catch either unchecked path. Check first
  append, insertion at the end and middle insertion in mixed and
  direct-only frames. Only symbols may consume dictionary entries.
  Copy selected symbols, strings and bytes within tuple and bulk
  callbacks. Advance the cursor, purge and check the copies. Verify
  that retaining `ReadRange` keeps no payloads alive.
- In `zdf/test/ZdfFloatTest.cc` and `zdf/test/ZdfTest.cc`, extend
  bulk subscriptions by offset, index and time with mixed symbols,
  direct text and bytes. Exercise the [partial live batch](#receive-a-partial-live-batch)
  and a full batch across appends. Reuse getter scratch and overwrite
  inputs immediately. Cover two subscribers with different capacities,
  pause across rollover, nested append, seek and stop before flush.
  Check the active spans inside the callback under cache pressure.
  Verify balanced pins on delivery, discard and error. Replay with
  capacity above 32 and check one callback per batch, consecutive
  offsets and one caught-up event.
- In `zdf/test/ZdfOpenFailureTest.cc`, inject a failed direct read after
  another series completes. Verify one error completion and release of
  retained blocks. In `zdf/itest/zdfpersistencetest.cc`, reopen mixed frames
  in a fresh process. Check the stored type tags, key masks, ID, constants,
  implicit prefixes, three-block insertion and subsequent append.
  For a direct field starting at 10, insert at 6 in separate fixtures
  with a present value and a null. Verify starts of 6 and 11 respectively
  and the old first value at 11 after reopen. Repeat with a prefix
  exceeding three blocks. Include a legacy unkeyed catalog entry backed
  by tag 9 and require a clean open failure without overwriting it.
- **Handoff.** Run Zdf unit and integration tests. Check every tuple
  against the input sequence after each reopen. Verify that a symbol
  budget failure or an oversize direct field advances no series. Verify
  that a direct-only read never needs dictionary entries.

### 4. Check consumers and publish the contract

- In `packaging/tests/storage/df.cc`, exercise the three public openers
  using installed headers and libraries. Round-trip text and binary through
  the existing helper. Exercise the same array callbacks with and
  without compression. Call `own()` to retain shadows before return.
  Move decoded arrays out directly. Check retained contents after stop.
- In `zdf_pq/test/ZdfPqLoadTest.cc`, extend the varying-text export
  rejection case to keyed text, direct text and bytes. Verify that each
  native frame opens and export identifies the unsupported field. Keep the
  Parquet format and supported field set unchanged.
- In `zdf/README.md`, update the standalone calls, field mapping, table
  inventory and lifetime examples. Show a keyed symbol, direct string and
  byte field in one dataframe. Document `Compression::T`, `libdir`,
  per-value fallback, the 4,093-byte limit, retention with `own()`,
  offline edits and catalog checks. Show changing write policy on
  reopen and reading mixed history. Use all three plugins in the
  deployment example. Update `zdf/EGM.md` and `zdf/src/EGM.md` with the
  public contract and internal invariants.
- In `docs/framework.md`, replace the old opener and explain when to use
  each representation. Add the binary read buffer and lifetime rule to
  `docs/z_stl_boost_folly_bde_rust.md`. In `zdf/test/README.md`, document
  the plugin test environment and how to measure stored block sizes. In
  `arc/zdf/014_bytes/index.md`, link the implementation evidence and
  record any remaining limits when the work lands.

### Verification plan

1. Use the configured Clang debug build. At steps 1 through 3 build
   `zdf-unit-tests` and `zdf-integration-tests` and run the corresponding
   CTest labels with failure output. At step 4 also build `zdf-examples`,
   `zdf_pq-unit-tests` and `zdf_pq-integration-tests`. Run all four suites
   and compare the four examples with their [documented output](../../../zdf_db/example/README.md).
2. Use the same binary for direct text and bytes with all four write
   policies. In a fresh process compare values and offsets, then inspect
   `zdf.blk_bytes` and `zdf.blk_data` independently of the public reader.
   Check each tag, stored length and payload against the original input.

   | Configuration or input | Expected behavior |
   | --- | --- |
   | Omitted selection, with or without `libdir` | Tag 0, no writer plugin load |
   | LZ4, Snappy or Zstandard, shrinking value | Tag 1, 2 or 3 respectively, owned decoded array |
   | Null, tie or expansion | Tag 0, raw bytes, shadow for nonempty values |
   | 4,094 input bytes, even if repetitive | Rejected before compression |
   | Missing or wrong plugin for new writes | Open fails without changing storage |
   | Policy changes in a partial block | Old bytes unchanged, new entries use the new policy |
   | Missing historical plugin | Skip by stored length, error on decoding that entry |
   | Unknown tag, truncated entry or invalid frame | Read fails without delivering the invalid value |

   Repeat the [phase 011 workloads](../011_strings/index.md#storage-and-memory)
   in fresh stores for each policy. Use 8,192 copies of `XNAS`, 8,192
   alternating `XNAS` and `ARCX`, and distinct decimal strings from
   `1000` through `9191`. Each four-byte value remains raw with these
   plugins. Expect 57,344 framed bytes in 15 blocks of up to 585 entries.
   Separately repeat a long, internally repetitive value. Require each
   plugin to shrink that value. Measure actual used bytes and block
   counts since compression can change block boundaries.

   In `ZdfOpenFailureTest.cc`, match the latest committed header and
   payload by series ID and block number after stop. Require matching
   keys and count each final block once. Report serialized series,
   index and payload record bytes and their total alongside phase 011.
   Separate used payload from record overhead. Measure backend file
   growth separately against an empty initialized store with identical
   settings and the same checkpoint and close procedure.

3. Run Memcheck on `ZdfSeriesTest`, `ZdfTest`, `ZdfFloatTest` and
   `ZdfOpenFailureTest`. Require zero invalid accesses and no lost
   allocations. Verify release of delivery pins on completion, failure
   and cancellation independently of the cursor and writer pins.
4. Build the `df` consumer from `packaging/tests/storage` against a fresh
   install using both CMake package discovery and pkg-config. Run
   `installed-df` in each build, first without `libdir`, then with
   `libdir` pointing to the three installed plugins. Check that no old
   opener calls remain in active sources or guides.
5. Repeat `scripts/zverify --json` on the baseline paths and all new
   files. Compare diagnostics by file and rule. Resolve new findings,
   run `git diff --check` and record any checks that could not run.

*Drafted with EGM*
