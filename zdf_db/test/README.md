# ZdfDB tests

Run the registered unit tests with the in-memory backend.

```sh
make -C zdf_db test
```

| Program | Coverage |
| --- | --- |
| `ZdfCompressTest` | Exact prefix and payload bytes for both integer and decimal histograms, signed predictor wrap, short-buffer retry, and resume for each predictor mode |
| `ZdfDBStoreTest` | Catalog opens across two shards, native and runtime integer conversions, projection bounds, timestamp providers, epoch defaults, and schema compatibility |
| `ZdfOpenFailureTest` | Startup scan, catalog lookup, integer and decimal block-index failures, block-save failures, and contention for the last usable series ID |
| `ZdfColumnTest` | Integer and decimal reads, later-block lookup, resumed append, purge and abort recovery, cold block failures, and reader cancellation |
| `ZdfTest` | Typed buffers and keys, retention, direct writer notifications, reentrant appends, and repair |
| `ZdfFloatTest` | Mixed integer and floating-point projections, indexed continuations, and native, runtime and bulk subscribers |
| `ZdfWriteColumnTest` | Native vector bindings, range coverage, mixed append and insert batches, explicit ranks and positional replay |
| `ZdfStatsTest` | Incremental statistics, including count and extrema |

`ZdfFloatTest` follows an index into unequal buffers, pauses during
replay and checks consecutive offsets across the captured replay end.
It covers full and partial live batches, nested writes, zero-capacity
rejection and cancellation with a pending flush. `ZdfTest` follows a
timestamp into label and integer buffers across an implicit null prefix.

`ZdfWriteColumnTest` splits 39 observations at every boundary, including
a 32-row batch followed by seven rows in fresh buffers. The first six
observations have duplicate keys. Historical reads must return rows
5, 4, 1, 2, 3 and 6. Instrumented builds check bindings and
interrupt a 35-row append on the second turn. A failed writer rejects
further requests. A native read checks the three rows with null suffixes,
and a follower projects only the short integer series. A new writer
inserts at rank 34, leaves a historical null implicit and appends at
the frame end. Active and paused followers keep the 32 accepted rows,
skip the three padded positions and receive the append at offset 35.
Other cases insert a late timestamp into a short index, append during
a pending typed lookup and check an out-of-range time read with a
one-byte read budget. A separate case fills a
4,096-position gap in direct and dictionary text series.
Covered positions count toward output without a second
mutation. A dispatch probe checks a scalar write with
the integer index last and a bulk append followed by a late insert with
the primary timestamp declared after another index.

The integer series tests cover nulls, both usable signed 128-bit limits,
wrapping predictor differences and a difference with the null bit pattern.
For plain, delta and delta-of-delta encoding they force byte-limited and
4,096-value rollover independently, then check resumed writes and `locate()`
across block boundaries. Duplicate keys return the earliest retained match
after payload eviction, purge and writer reacquisition.

The insertion tests exercise all 252 combinations of codec, position, run
shape, source block state and count capacity through the public series
writer. A live writer inserts before its first stop. The reload path reopens
the series, evicts its cached payload and checks for a backing-store read.
Each case checks the edited values immediately and after reopen, then appends
and verifies the final sequence after a second reopen. Separate cases check
byte-limited splits, saturated physical repeat codes, an empty series, an
exact block seam, a historical split ahead of a live tail, and insertion on
both sides of the retained boundary after purge.

The dataframe tests round-trip nulls and usable limits for every signed and
unsigned integer field through native objects and runtime tuples. A non-null
`UInt128` above the signed 128-bit maximum reports the field and logical
offset before any series advances or subscriber receives a tuple. The tests
exercise two checked fields, a leading external timestamp and a getter that
stops its writer. Narrow projections also reject negative unsigned values,
overflow and values that would narrow to a reserved null sentinel.

`ZdfOpenFailureTest` injects scan errors after one startup ID or block
index row. It also fails a catalog lookup and covers an ordinary missing
key. Each failure reaches the application's down callback before the
open completes. The tests verify that failed opens preserve storage and
that shutdown drains the remaining work.

Block-save tests abort a pinned payload and remove a resumed block's header
before final save or rollover. They check that the dataframe writer reports
the error before stop completes and the application receives the Zdb failure
callback. Retained handles to a sibling series reject reads, `locate()` calls and
writes. Paused subscriptions report closure on the frame and the sibling.
A separate backing-store fault exercises the Zdb callback after local commit
acceptance. The interrupted-extension SQLite fixtures verify that same-minor
`FindOnly` preserves the catalog and series IDs before a `CreateIfMissing`
retry completes the frame.

Run the registered integration tests with the SQLite backend enabled.

```sh
cmake --build build/clang-debug --target ZdfPersistenceTest ZdbSL
ctest --test-dir build/clang-debug -L '^zdf_db-integration$' --output-on-failure
```

The integration driver creates a disposable database per scenario. It runs
each phase in a fresh process and reuses the database within that scenario.
The TAP harness supplies the SQLite backend through `ZDB_MODULE`.
The driver passes the database path to each worker. Key-only opens recover
the saved catalog, tuple layout and series starts. Upgrade scenarios confirm the new
schema is durable even when the upgrading process appends no tuples.
Decimal scenarios reopen stored values spanning both ends of the 38-digit
range.

Standalone integer scenarios reopen a partial last block for each predictor
in a fresh process. They verify typed block endpoints and counts, reject
conflicting family and predictor opens, resume appending at the saved
offset and reopen again to read the combined sequence. Separate scenarios
verify ID recovery across value families, ID exhaustion and retained
offsets after purge.

A mixed dataframe scenario stores an indexed `Int128` sequence, a decimal,
a UTC timestamp, a floating-point value, a keyed label, a duration and a
Boolean. Durations include zero, a negative fraction and null. After
restart, `locate()` finds the
first of two identical keys spanning the 4,096-value boundary. The
follower replays both tuples and delivers one subsequent live append at
offset 4,097. A final process verifies that all 4,098 tuples persist and
checks all seven fields through the restored runtime schema.

See [ZdbSL](../../zdb_sl/README.md) for backend configuration.

<a id="string-series"></a>

## Symbol series

`ZdfColumnTest` checks exact byte identity, empty text, first-use codes,
writer exclusion, partial tails and rollover. Its edit and retention
cases force both block limits, evict payloads, cancel a pending read
and reuse an early code after purging its original block. Run the
memory-backed string cases alone with `ZDF_TEST_STRINGS=1`.

`ZdfDBStoreTest` checks independent application limits and per-series
budgets. It compares native owning fields with runtime
tuples, including a frame ID and constant. `ZdfTest` checks time and
offset projections, label addresses through dictionary growth, historical
and live subscriptions, reentrancy and cancellation. A tail `insertAt()`
delivers a live tuple whose callback appends another tuple. A native follower stays live across two prefix edits and a block split.
It skips all three inserts and sees the next append once. A fresh reader
checks the edited sequence.

`ZdfPersistenceTest` reopens each disposable SQLite store in fresh
processes. The string scenarios check a resumed partial tail, a dictionary
larger than a query page, a new series's null prefix, late insertion,
purge and append. A low byte or entry limit must fail the open. A later
worker restores the budget and checks the original codes and labels.

<a id="measuring-compression"></a>

### Measuring symbol compression

Run the in-memory fault fixture directly to see its diagnostics, or
inspect `logs/ZdfOpenFailureTest.log` after CTest.

```sh
cmake --build build/clang-debug --target ZdfOpenFailureTest
build/clang-debug/bin/ZdfOpenFailureTest -q
```

Each sample starts with an empty store and appends 8,192 four-byte
labels. The samples repeat one label across a block boundary, alternate
two labels or use a distinct label per value. The fixture decodes submitted
integer payloads and checks them against dictionary rows submitted earlier.
It sums serialized series, dictionary, integer header and payload rows
once per sample. Subtract the distinct text bytes and compressed code bytes
from that total to obtain metadata and padding. This excludes the Zdb
replication envelope and backing-store page overhead. The separate split
test rewrites blocks and is excluded from the size comparison.

Compare node bytes, hash slots and occupied span bytes separately from
serialized storage. Heap telemetry reports high-water marks for tracked
size classes. Large arrays can bypass those classes. See the
[phase report](../../arc/zdf/011_strings/index.md) for measurements.

## Direct text and bytes

The ZdfDB unit and integration suite targets build the three Zcomp plugins.
CTest passes their shared directory as `ZDF_LIBDIR`. For direct execution
of a suite binary with codec coverage, set `ZDF_LIBDIR` to the directory
containing the LZ4, Snappy and Zstandard plugins. Preserve the existing
`ZDB_MODULE` value for SQLite-backed tests. Run alternate plugin-directory
scenarios in separate processes because Zcomp binds a codec kind to its
first successful path in the process.
CTest also provides `ZDF_FAILING_CODEC_DIR` for a subprocess that injects
a write codec failure before an offline insertion. The fixture uses its
own test-only LZ4 module.

Build the `df` target in [the installed storage consumer](../../packaging/tests/storage)
against a fresh SDK prefix. Run `ctest -R '^installed-df$'` first with
`ZDF_LIBDIR` unset and again with it set to the installed plugin
directory. Repeat with `Z_CONSUMER_PKG_CONFIG=ON` and the prefix's
pkg-config directory on `PKG_CONFIG_PATH`.

Inspect final headers in `zdf.blk_bytes` and match them to the latest
committed `zdf.blk_data` rows by series ID and block number. Count each
key once. Report the used framed payload bytes and block count separately
from serialized series, header and payload record sizes. Measure any
backing-file growth against an empty initialized store with the same
settings, checkpoint and close procedure. For comparison with the symbol
workloads below, 8,192 four-byte values stored raw occupy 57,344 framed
bytes in 15 blocks.

### Instrumented direct-series tests

Enable the test-only save mock and shard-local operation counters in the
configured Debug build. The `Zdf_TEST` definition is confined to the
build tree and is disabled by default.

```sh
cmake -S . -B build/clang-debug -DZ_DF_TEST=ON
cmake --build build/clang-debug --target zdf_db-unit-tests
ctest --test-dir build/clang-debug -L '^zdf_db-unit$' --output-on-failure
```

`ZdfOpenFailureTest` holds terminal save callbacks across rollover,
reads cached blocks in reverse and verifies that callback destruction
settles each pin once, including disposal without invocation. The test also checks copy, capacity growth, frame visits and
delivery pins for standalone writes and repeated dataframe selections.
The pin workloads include one value per block and densely packed values
with two overlapping subscribers. They cover nulls at rollover and at the
start of a batch within a block. The test log records counts at each
batch size.

For focused Valgrind runs, set `ZDF_TEST_DIRECT=1` on the instrumented
`ZdfOpenFailureTest` process. It runs direct read and save failures,
delayed joins, overlapping saves, frame visits and pin workloads.
The full suite also checks large stores and sizing.

The `readLimits` case logs peak shard usage. Two reads each select 1,024 rows from
one or 32 distinct binary columns. Each payload occupies 4,093 bytes.
The fixture holds completions until the fills overlap, records peak
charged bytes and fills, and checks each limit at its peak and one unit
on either side. It also cancels a follower while a fill is held. Every
run checks that all charges return to zero. Separate delayed joins cross
a successful insert and a partial insert that requires repair.

### Measuring bulk writes

With `Z_DF_TEST=ON`, set `ZDF_WRITE_BENCH=1` for `ZdfWriteColumnTest`.
It compares a reused tuple, scalar getters over the input columns and
bound vectors. It reports 100 submissions of 32 rows for each combination
of width, ordering and follower state. See the
[measurement notes](../../arc/zdf/020_write_series/writer_measurements.md)
for the scope of each counter.

For a focused Valgrind run, use `ZDF_TEST_DIRECT=1` with
`ZdfOpenFailureTest` and the registered plugin directory. Run the full
CTest suite for the two overlapping 32-column reads and limit checks.
Set `ZDF_FAIL_CATALOG=1` for a separate `ZdfDBStoreTest` process to test
loss of the catalog during a prefix edit.


The SQLite persistence suite seeds four series with 0, 5, 9 and 10
values. A fresh process checks the implicit null suffixes and replays
the same ten positions twice. Another process verifies the saved result
by repeating the request. A separate frame with an interrupted insertion
shows that the in-memory guard expires across restart. The mixed insertion
case checks that the catalog row version stays unchanged when all series
starts stay fixed.
