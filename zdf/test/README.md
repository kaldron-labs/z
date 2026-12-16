# Zdf tests

Run the registered unit tests with the in-memory backend.

```sh
make -C zdf test
```

| Program | Coverage |
| --- | --- |
| `ZdfCompressTest` | Exact prefix and payload bytes for both integer and decimal histograms, signed predictor wrap, short-buffer retry, and resume for each predictor mode |
| `ZdfStoreTest` | Catalog opens across two shards, native and runtime integer bindings, projection bounds, timestamp providers, epoch defaults, and schema compatibility |
| `ZdfOpenFailureTest` | Startup scan, catalog lookup, integer and decimal block-index failures, block-save failures, and contention for the last usable series ID |
| `ZdfSeriesTest` | Integer and decimal reads, later-block lookup, resumed append, purge and abort recovery, cold block failures, and reader cancellation |
| `ZdfTest` | Typed buffers and keys, retention, direct writer notifications, reentrant appends, and repair |
| `ZdfFloatTest` | Mixed integer and floating-point projections, indexed continuations, and native and runtime subscribers |
| `ZdfStatsTest` | Incremental statistics, including count and extrema |

The integer series tests cover nulls, both usable signed 128-bit limits,
wrapping predictor differences and a difference with the null bit pattern.
For plain, delta and delta-of-delta encoding they force byte-limited and
4,096-value rollover independently, then check resumed writes and lookup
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

The binding tests round-trip nulls and usable limits for every signed and
unsigned integer field through native rows and runtime tuples. A non-null
`UInt128` above the signed 128-bit maximum reports the field and logical
offset before any column advances or subscriber receives a row. The tests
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
callback. Retained handles to a sibling column reject reads, lookups and
writes. Paused subscriptions report closure on the frame and the sibling.
A separate backing-store fault exercises the Zdb callback after local commit
acceptance. The interrupted-extension SQLite fixtures verify that same-minor
`FindOnly` preserves the catalog and series IDs before a `CreateIfMissing`
retry completes the frame.

Run the registered integration tests with the SQLite backend enabled.

```sh
cmake --build build/clang-debug --target ZdfPersistenceTest ZdbSL
ctest --test-dir build/clang-debug -L '^zdf-integration$' --output-on-failure
```

The integration driver creates a disposable database per scenario. It runs
each phase in a fresh process and reuses the database within that scenario.
The TAP harness supplies the SQLite backend through `ZDB_MODULE`.
The driver passes the database path to each worker. Key-only opens recover
the saved catalog, row layout and column starts. Upgrade scenarios confirm the new
schema is durable even when the upgrading process appends no rows.
Decimal scenarios reopen stored values spanning both ends of the 38-digit
range.

Standalone integer scenarios reopen a partial last block for each predictor
in a fresh process. They verify typed block endpoints and counts, reject
conflicting family and predictor opens, resume appending at the saved
offset and reopen again to read the combined sequence. Separate scenarios
verify ID recovery across value families, ID exhaustion and retained
offsets after purge.

A mixed dataframe scenario stores an indexed `Int128` sequence, a decimal,
a timestamp and a floating-point value. After restart, lookup finds the
first of two identical keys spanning the 4,096-value boundary. The
follower replays both rows and delivers one subsequent live append at
offset 4,097. A final process verifies that all 4,098 rows persist and
checks the last three through the restored runtime schema.

See [ZdbSL](../../zdb_sl/README.md) for backend configuration.
