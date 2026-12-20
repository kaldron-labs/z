# 008 · Performance audit against December 10

The baseline is the last first-parent commit on December 10, 2026 UTC,
`c74f8efb75cfbaf3f4febc3843d1741dd893c321`. The candidate is the December 16
working tree, including its uncommitted Zdf changes. Findings cover Zdf
library code. The audit did not modify the implementation.

## Findings

1. **High · Historical row scans restart the decoder every 32 rows.**
   A typed read or frame follower limits each batch to 32 rows. Each
   selected series starts another reader, pins the block, and seeks from
   its start. A full Chimp block with 4,096 rows then processes 260,096
   skipped values plus the 4,096 delivered rows, or 64.5 times the
   logical row count. The December 10 series scan kept its decoder
   between values and moved it at block boundaries. On a cached
   4,096-row Chimp payload, the isolated decoder cost was 3.56 ns per row
   for a continuous scan and 238.96 ns per delivered row with restarts.
   This measurement excludes reader allocation, cache lookups, and row
   callbacks. A retained decoder per selected series would keep the
   bounded batching and remove the repeated seeks.
   [Batch driver](../../../zdf_db/src/ZdfDBTable.cc#L834) ·
   [Follower replay](../../../zdf_db/src/ZdfDBRead.cc#L538) ·
   [Reader creation](../../../zdf_db/src/ZdfDBColumn.hh#L565) ·
   [In-block seek](../../../zdf_db/src/ZdfDBColumn.hh#L1988)

2. **High · A historical series reader now looks up its block per row.**
   The decoder loop calls `block(m_blkOffset)`, which performs a skip
   index lookup for a non-tail block. It also recalculates the read end,
   checks payload state, and extends the decoder per value. The old
   reader held its block pointer and iterated the decoder until it
   reached a boundary or the callback asked it to stop. This is an
   additional cost even for a single continuous series scan. The
   index uses the no-lock policy. A block-local fast loop would need to
   preserve the current invalidation and reentrant callback semantics.
   [Reader loop](../../../zdf_db/src/ZdfDBColumn.hh#L1923) ·
   [Index lookup](../../../zdf_db/src/ZdfDBColumn.hh#L1342)

3. **Medium · Timestamp and price payloads can get wider.** The old
   time series used 64-bit nanosecond deltas. The current one stores
   nanoseconds multiplied by 10^9 through the decimal delta codec and
   checks the scaled value on write and projection. On one irregular
   timestamp stream, payload size rose from 1.910 to 3.172 bytes per
   value. On a price stream formerly held at scale 6, normalization to
   scale 18 raised size from 5 to 12 bytes per value. The magnitude of
   the increase depends on precision, variation, and how often RLE
   applies. The timestamp retains the same nanosecond resolution and
   is the clearer candidate for a narrower physical representation.
   [Time-series representation](../../../zdf_db/src/ZdfDBColumn.hh#L1663) ·
   [Decimal codec](../../../zdf_db/src/ZdfDBCompress.hh#L44)

4. **Medium · Native dataframe appends gained runtime dispatch and
   reference traffic.** The old native writer unrolled statically
   bound fields and wrote through its existing writer references. The
   current writer takes a reference to itself per row, invokes bound
   getters, constructs a tagged column value, and copies and dispatches
   a writer reference per column. This applies without followers.
   The reference protects against reentrant stop and failure, so reducing
   the overhead requires retaining that protection. The cost has not
   been measured at dataframe level.
   [Append loop](../../../zdf_db/src/ZdfDBTable.cc#L455)

5. **Medium · The shared in-memory block index grew by a third.**
   On x86-64 the old field layout occupies 24 bytes per block and the
   current type occupies 32 bytes. With 512 entries per index slab that
   adds 4 KiB of entry storage per slab. Float series pay the same increase
   even though their endpoints remain 64 bits.
   [Endpoint and block layout](../../../zdf_db/src/ZdfDBBlk.hh#L29) ·
   [Index slab](../../../zdf_db/src/ZdfDBColumn.hh#L394)

An insertion ahead of the tail has cost proportional to the suffix
block count. A one-block repack still updates each later header. A split
also reads and copies the unchanged compressed payloads to their new
dense keys, with a continuation for each move. This cost belongs to the
new positional editing path. [Suffix movement](../../../zdf_db/src/ZdfDBColumn.hh#L1078)

## Measurements and limits

The codec comparison used Clang 21.1.8 on an Intel Xeon Platinum 8488C,
with `-O3 -DNDEBUG -march=x86-64-v3 -fwrapv`. The same current foundation
headers compiled both versions of `ZdfCompress.hh` to isolate Zdf's
changes. The figures are medians of five alternating runs pinned to
one CPU. Each sample encodes and decodes 64 independent 256-value
blocks, repeated 4,000 times. Every block was round-trip checked before
timed decoding. The timestamp workload uses an initial offset of
4 × 10^15 ns and 1 ms increments with deterministic sub-10 μs jitter.
The decimal workload uses prices around 123.45 with four varying digits.

| Workload | Encode ns/value before → current | Decode ns/value before → current | Payload bytes/value before → current |
| --- | ---: | ---: | ---: |
| Repeated integers | 1.592 → 1.786 | 0.642 → 0.404 | 0.045 → 0.045 |
| Varying signed 32-bit values | 2.900 → 2.408 | 2.993 → 1.999 | 4.969 → 5.000 |
| Timestamp deltas | 1.754 → 1.915 | 1.479 → 1.371 | 1.910 → 3.172 |
| Decimal prices | 2.663 → 2.453 | 2.388 → 2.347 | 5.000 → 12.000 |
| Chimp doubles | 13.235 → 12.768 | 7.843 → 7.974 | 6.854 → 6.854 |

The decoder restart microbenchmark used one current Chimp payload with
4,096 values in runs of 32, 1,671 encoded bytes, and 1,000 repetitions.
The 32-row result constructs the decoder per batch and calls
`seek(first)`. The continuous result decodes the same values using one
decoder per block. Both figures are medians of five runs. These probes
measure codec and replay work in isolation. They provide no end-to-end
storage, application throughput, or tail-latency estimate.

## Restoration

Batch reads retain one typed series reader per selected column. Each reader
reuses its decoder within a block and remembers the boundary of a sealed
block. The native append path again unrolls statically known fields and
calls their writers directly. Runtime bindings resolve their write dispatch
when acquiring the writer. Timestamp appends pass the checked integer
nanosecond offset straight to the compact encoder. The block index stores
the active payload separately and fits its entries in 24 bytes again.

New timestamp and qualifying decimal blocks use the narrow literal widths
for their scaled values. Scaled prices with additional fractional digits
remain lossless. The block prefix distinguishes the compact encoding from
the untagged encoding used by existing stores. Reading new compact blocks
requires an updated Zdf runtime.

| Isolated workload | Dec 10 payload bytes/value | Before restoration | Restored |
| --- | ---: | ---: | ---: |
| Timestamp deltas | 1.910 | 3.172 | 1.949 |
| Decimal prices | 5.000 | 12.000 | 5.008 |
| In-memory index bytes/entry | 24 | 32 | 24 |

In the same isolated codec probes, direct timestamp encoding took
1.93 ns/value and exact price encoding took 3.50 ns/value. The December 10
codec results were 1.77 and 2.65 ns/value respectively. Timestamp and price
decoding took 2.42 and 3.63 ns/value with the restored codec, including
conversion to the current Zdf decimal representation. The December 10
decoder returned its narrower representation in 1.46 and 2.38 ns/value.
End-to-end dataframe latency remains unmeasured.

The Linux Clang Debug Zdf and Parquet unit, integration and interoperability
suites passed, including the pinned AAPL fixture, and the Zdf examples rebuilt.
The regression tests check cursor reuse between finite batches, legacy
decoding, compact sizing, and mixed-precision append after resume. The rebuilt
runtime also inspected a SQLite catalog written before these changes. The
change-scoped repository audit reported zero findings.
