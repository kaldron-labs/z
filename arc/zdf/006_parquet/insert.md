# Inserting out-of-order values to series

This is Phase 0 of the [Parquet implementation plan](plan.md#technical-plan).
It delivers ordered insertion in Zdf through its existing Zdb table and row
cache paths. The existing backend store contract applies to every insert.

## Cases

Each supported type and encoding pair has 36 insertion cases across
3 positions, 3 run shapes, 2 block states and 2 capacity outcomes.
The seven pairs give **252 cases** in total.

| Series type | Supported encodings | Insertion cases |
| --- | --- | ---: |
| Integer | Regular, delta, delta-of-delta | 108 |
| Decimal | Regular, delta, delta-of-delta | 108 |
| Double | Chimp | 36 |

### Chunk position
1. beginning
2. middle
3. end

### Run length encoding (RLE) at insert position
1. RLE>1 of the same value - just increase length
2. RLE>1 of a different value - splice RLE
3. non-RLE - insert before value

### Chunk
1. Historical chunk. Acquire its compressed payload from the Zdb row cache or, on a miss, from the backing store. Process and save the edit, splitting the chunk if needed.
2. Current chunk (being appended to, still in memory)

### Chunk capacity
1. Can accommodate new value (depends on encoding, RLE)
2. Cannot accomodate new value - chunk must be split into two chunks

## Insertion flow

Express the operation as `insertAt(row, value)`. The caller chooses the row
once. The series writer owns the codec. For a block containing `n` values,
the entire edit at local position `p` is

```text
old[0:p] + [value] + old[p:n]       0 <= p <= n
```

This gives one splice and one block packer across all 252 cases. The only
storage decisions are where to acquire the original block and whether the
result occupies one block or two.

### Coverage and implementation status

| Dimension | Where it is resolved |
| --- | --- |
| 7 type and encoding pairs | Dispatch once to the series' typed decoder and matching encoder. They own the representation, predictor, repeat codes and finalization. |
| 3 positions × 3 RLE cases | The two half-open slices above handle all nine. Either slice can be empty. Replaying the logical values through the encoder produces the appropriate runs. |
| 2 block states | A historical load and a snapshot of the active writer both supply a counted block to the same decoder. |
| 2 capacity outcomes | The same bounded encoding operation produces either one complete block or two independently decodable blocks. |

For doubles, Chimp XORs consecutive IEEE-754 bit patterns. An exact repeat
uses a two-bit code per value, so the three run shapes exercise the same
logical splice even though Chimp has no run-length counter to increment.
[Schema selection](../../../zdf_db/src/ZdfDBTable.cc) · [Block codecs](../../../zdf_db/src/ZdfDBCompress.hh)

### Locate and acquire

1. For a dataframe, resolve the insertion rank on its primary index and
   validate the complete row before editing any column. The series primitive accepts a rank.
   The Parquet caller keeps both rows at a tie. It may append an equal
   tail timestamp or use the first matching historical rank. Every column uses that same frame
   rank, translated by its own start. Block boundaries may differ by column.
   Check any other column declared ordered against its two new neighbors.
2. Find the containing block by row offset and set `p = row - block.offset`
   in series coordinates. At an internal seam choose the right block with
   `p = 0`. At the series tail choose the last block with `p = n`. The
   block primitive also accepts `p = n` on a historical block. An empty
   series uses the existing first-block writer. A normal tail append keeps
   the existing append and rollover path.
3. Serialize the backfill with writes and purges on the owning shard. Load
   and pin a historical block. For a live block, seal the writer's accepted
   values, including pending bits, and synchronize its count and buffer
   length before decoding. The existing stop-and-reopen path can supply
   that snapshot. Both paths now have the same immutable input for the edit.
   [Series writer and block acquisition](../../../zdf_db/src/ZdfDBColumn.hh) ·
   [Block synchronization](../../../zdf_db/src/ZdfDBBlk.hh)

Repeated inserts into the same historical block or a small set of blocks
should be significantly faster when their payloads stay in the Zdb row
cache. Use the in-memory block index to locate the row and the existing
payload lookup keyed by series ID and block number. Publish replacements
through the same table so the next edit can acquire the latest committed
payload from cache. A hit avoids a backing-store read. Each insert still
decodes, repacks and commits its edit. [Zdf storage and caching](../../../zdf_db/README.md#storage-and-caching)

A column added after the insertion rank may have an implicit null prefix.
An inserted null there simply advances the column start by one. A present
value there starts the column at the inserted row and materializes the null
gap up to the shifted original first value. Keep the retained lower bound
after purge and translate all offsets from that bound.

### Splice and pack

Decode exactly the recorded count into reusable shard-local scratch space.
Expose the two ranges and the inserted value as a single sequence of at most
`MaxBlkCount + 1` values. An indexed view over the scratch values avoids
moving the suffix or decoding again when retrying a split. Reuse the typed
encoder's `write` and `finish` on private output buffers.

```text
values = decode(block, block.count)
edited = concatenate(values[0:p], singleton(value), values[p:n])
if original block is below both limits and pack(edited, output) succeeds:
    replace(block, output)
else:
    choose an interior cut k for which both packs succeed
    replace(block, pack(edited[0:k]), pack(edited[k:n+1]))
```

`pack` starts each block with fresh codec state, enforces both `BlkSize`
and `MaxBlkCount`, finalizes it and records its byte length, count and last
logical value. Both limits are currently 4096. A block already at either
limit goes straight to the split. This can split a byte-full block whose
repeat code could have absorbed the insertion, and saves an encoding pass
when the insertion needs more bytes.
A short buffer is a packing outcome. Decode errors or invalid input fail
the operation before publication.

For a split, use the row boundary at the midpoint of the original **encoded
bytes**, clamped to the interior. Record the boundary during the original
decode. This leaves about half a buffer on each side for restarting its
predictor and encoding the insertion. A cut may bisect a run. Start each
encoder from its first absolute value and keep both successful buffers.
Preserve original Chimp writer reset positions when re-encoding, since a
reset can make the next value cheaper to encode.

The two-block requirement gives each codec a concrete proof obligation.
At a byte-balanced cut, bound the largest indivisible code, the extra codes
at a restart and at the insertion, and final padding against the spare half
buffer. For integer and decimal, a literal takes at most 17 bytes and even
a second-order insertion changes at most the next two residuals. Include
the adjacent repeat codes in the bound. For Chimp, account for the previous
word and leading-zero state. Failure to pack at the midpoint is an invariant
failure and leaves the old block intact.

### Capacity at the byte midpoint

Any interior cut satisfies the row-count limit. The longest integer or decimal
literal takes 17 bytes. The cut can bisect a repeat or fall immediately after
one literal and a reset byte. Starting a new block changes at most two old
residuals, and inserting one row adds a residual and changes at most two more.
Changing one residual can split its repeat into two and change its neighbors'
repeat boundaries. Charging two literals and four repeat bytes per change
still adds less than 256 bytes to either half, including the code at the cut.
Discarding an integer writer-resume reset cannot add bytes to the surrounding
run after accounting for the removed reset byte. A zero run after the reset
can require a one-byte zero literal in its place.

A Chimp code uses at most 69 bits, with another 11 bits for a resume marker.
Repacking preserves those markers. An insertion changes the inserted value's
code and the following value's XOR. A block start changes its first XOR.
After either change, repeats still take two bits and the first unchanged,
nonzero XOR restores the leading-zero state for subsequent codes. Charging
69 bits per affected code, one code and marker at the cut, and final byte
padding adds less than 64 bytes to either half. Both codec bounds fit the
free half of a 4096-byte buffer.

For example, inserting `7` halfway through six `7`s emits seven `7`s.
Inserting `9` at the same position emits three `7`s, one `9`, then three
`7`s. The identical splice works if the input has no repeats. Physical RLE
can also represent repeated *deltas*. Inserting `13` into `10, 12, 14, 16`
changes the first differences after the initial value from `2, 2, 2` to
`2, 1, 1, 2`. Increasing a repeat count in the original bytes would corrupt
the suffix. Re-encoding the touched block restores the first- or second-order
predictor and preserves every later value. Preserve decimal mantissas and
double bit patterns through the splice, including signed zero and NaNs.

### Publish the replacement

For a one-block result, keep its block number. For a split, the second
block takes the next number. With Zdf's current dense block keys, move the
following block records up one slot, working from the tail backward. In
both outcomes, advance every following block's **row offset** by one. Later
blocks already start with independent predictor state, so their compressed
payloads can be reused byte for byte. Rebuild affected in-memory index
entries and writer offsets from the committed records. Reacquire the tail
through the normal writer path so later appends resume the correct state.
[Block keys and row offsets](../../../zdf_db/src/ZdfDBSchema.hh) · [Series index and writer resume](../../../zdf_db/src/ZdfDBColumn.hh)

For backfill into a populated frame, use the existing Zdb table operations
to write the column replacements, shifted records and column starts. Each
local commit has the existing Zdb acceptance semantics. Hold the frame
writer until all component callbacks drain. On a local save rejection,
invalidate the open frame and all its columns, or the standalone series,
and use the existing Zdb failure callback. A backing-store failure after
local acceptance follows the normal Zdb down handler. Report incomplete
work to the caller. The transaction and recovery mechanisms belong to Zdb.
[Repaired save contract](../007_zdb_boundary_audit/index.md#repair-disposition) Coordinate the edit with readers on the owning shard
before changing their indexed offsets. Once the row is complete,
signal active followers that have passed the insertion rank to reopen and
replay from that rank. Standalone insertion uses the same block writes
for one series.

### Verification

Generate 36 tuples for each of the seven type and encoding pairs above.
For each pair,
construct both resident and reloaded inputs, choose the requested gap and
run shape, and force each capacity outcome. Drive position and run shape
with decoded values. Check physical repeat codes separately wherever the
codec uses them. Compare the concatenated decoded outputs with the simple
slice expression, both immediately and after reopening. Check the block
count, byte and row limits, endpoints, subsequent offsets, ordered lookup
and a subsequent append.

Include saturated repeat counts, byte-full and count-full blocks, cuts
inside runs, writer-resume markers, an empty series, block seams and a
historical split ahead of a live tail. For dataframe insertion, use columns
with different block boundaries, distinct payloads at equal timestamps and
a column with an implicit null prefix. Inject a Zdb write failure during
a multi-column split. Verify that the writer reports the error and that
followers receive completion notifications only for completed rows.

Measure the cache benefit by replaying the same sequence of inserts into a
historical block twice from the same initial data. Keep the payload resident
between inserts in one run and evict it between inserts in the other.
Record backing-store payload reads and insertion latency, excluding fixture
setup and forced eviction from the timing.
