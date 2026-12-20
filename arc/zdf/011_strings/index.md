# 011 · Dictionary-compressed string series

The [implementation plan](plan.md) covers the [goal](goal.md) of adding
dictionary-compressed strings to standalone series and dataframe columns.
Each series keeps a persistent dictionary in memory while open. Zdf
submits new entries before the blocks that reference them. Zdb owns
durability and recovery.

The plan sets application defaults of 65,536 entries and 4 MiB of text per
dictionary. Empty text represents null. Persistence checks use fresh stores.
Data migration and backward compatibility are out of scope.

All six [initial architecture findings](zoom_out_report.md) are closed.
The author confirmed that Zdb replicates and stores serially,
closing Z1. Z2 is closed because ordinary write failure handling covers
oversized, invalid or corrupt fields.

For Z3, [component access](../../../zdf_db/src/ZdfDBTable.hh#L105) again returns
the series reference directly, as in the December 9 snapshot
`4af6577dc`. A retained series owns its dictionary independently of
the frame. [Callers avoid duplicate series instances](../../../zdf_db/README.md#opening-a-table)
when reopening a dataframe.

Z4 is closed as out of scope. Mixed frames keep the existing
[decimal write failure behavior](../../../zdf_db/README.md#writing-rows).

Z5 is closed. The plan drops the pending-open queue and the standalone
string registry. Callers share the returned reference under the existing
[standalone series contract](../../../zdf_db/README.md#standalone-columns).

Z6 is closed. An intrusive `ZmHash` owns the labels and codes.
A `ZtArray<ZuCSpan>` indexed by code borrows views of the labels.

The [comprehension review](comprehension_report.md) identifies where
readers need clearer rules for dictionary exhaustion, replay after a
late insertion, UTF-8 input and the lifetime of borrowed text.

## Implementation

[Store](../../../zdf_db/src/ZdfDBStore.hh) now registers seven tables and
passes application limits from `dbCf` to `init`. Limits are parsed wider
than their storage types so a value just past either unsigned maximum
cannot wrap to a small positive budget. Each
[StringSeries](../../../zdf_db/src/ZdfDBString.hh) owns the integer stream
and a dictionary of immutable labels. Empty text uses integer null.
Applications supply UTF-8 without a BOM. Zdf preserves the exact bytes,
including embedded zeros, without encoding checks or normalization.

The [frame writer](../../../zdf_db/src/ZdfDBTable.cc) stages string values before
advancing columns. It validates entry and byte limits, unsigned integer
conversions and timestamps before submitting dictionary rows. Ordered
insertion checks neighboring values first. A local dictionary failure
uses the existing save failure path. Zdb owns durability. Numeric-only
native schemas retain their unrolled append path.

[Readers](../../../zdf_db/src/ZdfDBString.cc) translate up to 32 codes at a
time. They reject unknown codes with a series and offset. Stable node
storage backs caller spans through hash and array growth. Purge changes
the retained block head and leaves every code assigned. The configured
limits bound lifetime dictionary growth even for a fixed retention window.

## Verification

Used the existing Linux Clang Debug configuration and incremental Ninja
build in `build/clang-debug` against baseline `4fd80b844`. CTest registers
one test per suite, so the standalone handoff built the full unit suite
alongside the named targets. Commands from the checkout root follow.

```sh
b=build/clang-debug
cmake --build "$b" --target ZdfSeriesTest ZdfStoreTest ZdfPersistenceTest zdf-unit-tests
ctest --test-dir "$b" -L '^zdf-(unit|integration)$' --no-tests=error --output-on-failure
cmake --build "$b" --target zdf-unit-tests
ctest --test-dir "$b" -L '^zdf-unit$' --no-tests=error --output-on-failure
cmake --build "$b" --target zdf-unit-tests zdf-integration-tests
ctest --test-dir "$b" -L '^zdf-(unit|integration)$' --no-tests=error --output-on-failure
```

The standalone and mixed binding handoffs passed. Fresh SQLite workers
reopened a partially filled tail and reused code zero. A 513-entry
dictionary crossed a page boundary. Lowering the entry limit to 512 or
the byte limit to seven rejected the affected open. Restoring the limits
preserved rows and codes. The mixed tests compared 4,098 rows and 4,099
after a late insertion. Another scenario added a venue after 100 rows,
purged at physical offset 2,097,152 and reused a label from purged history.

### Storage and memory

The [fault fixture](../../../zdf_db/test/ZdfOpenFailureTest.cc) counted the
serialized Zdb record data in three fresh stores, each with 8,192 rows
and 32,768 bytes of input. The runs used `XNAS`, alternating `XNAS` and
`ARCX`, and distinct decimal strings from `1000` to `9191`. The log lines
from `build/clang-debug/bin/ZdfOpenFailureTest -q` give the following
byte counts. Metadata includes the series row, dictionary row overhead,
integer block headers, data row overhead and padding. These figures
exclude the outer replication envelope and backend storage overhead.

| Entries | Dictionary text | Compressed codes | Metadata | Total | Total / input |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 4 | 66 | 350 | 420 | 0.013 |
| 2 | 8 | 8,192 | 376 | 8,576 | 0.262 |
| 8,192 | 32,768 | 20,448 | 328,320 | 381,536 | 11.644 |

Repeating a single label saved 32,348 bytes. With unique labels, storing
a dictionary row per value cost 348,768 extra bytes including the code
stream. Prefer this representation for recurring labels.

| Entries | Node bytes | Hash slots | Occupied span bytes | Peak nodes | Peak tracked span allocations |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 64 | 256 | 16 | 1 | 1 |
| 2 | 128 | 256 | 32 | 2 | 2 |
| 8,192 | 524,288 | 8,192 | 131,072 | 8,192 | 2 |

Peak columns are process high-water allocation counts from `globalHeapMax`
for each heap ID in run order. Large arrays bypass tracked size classes.
Span bytes count the occupied views. Each run checked that the previous
dictionary's hash and tracked node and span allocations were gone.
Four successive purges of 512 blocks retained four one-byte entries.
At the limit the series rejected a new label, accepted earlier labels
and null, and decoded the retained tail after reopening and eviction.

### Dependent builds and shutdown

A failed asynchronous dictionary write exposed a shutdown bug in
[Zdb finalization](../../../zdb/src/Zdb.cc). Memcheck reported a read
through the non-owning update-number index after the typed table freed
the pending write buffers. Finalization now clears that index while the
table owns the buffers. This extra internal change leaves Zdb APIs,
storage drivers and the running replication path unchanged.

```sh
cmake --build "$b" -j 7 --target zdf-unit-tests zdf-integration-tests zdf-examples \
  zdf_pq-unit-tests zdf_pq-integration-tests zdb-unit-tests
ctest --test-dir "$b" -L '^(zdf(_pq)?-(unit|integration)|zdb-unit)$' \
  --no-tests=error --output-on-failure
```

Ran [all four examples](../../../zdf_db/example/README.md) with their
documented inputs, including both automatic and explicit epochs for
`zdfimport`. All matched the expected output.

```sh
stage=$(mktemp -d)
cmake --install "$b" --prefix "$stage/sdk"
export PKG_CONFIG_PATH="$stage/sdk/lib/pkgconfig:${PKG_CONFIG_PATH:-}"
for mode in OFF ON
do
  cmake -S packaging/tests/storage -B "$stage/$mode" -G Ninja \
    -DCMAKE_PREFIX_PATH="$stage/sdk" -DCMAKE_CXX_COMPILER=/usr/bin/clang++ \
    -DCMAKE_BUILD_TYPE=Debug -DZ_CONSUMER_PKG_CONFIG="$mode"
  cmake --build "$stage/$mode" --parallel 5
  ctest --test-dir "$stage/$mode" --no-tests=error --output-on-failure
done
```

All five suites passed. The Parquet fixture exercised rejection of
varying text on both import and export. Both installed consumer runs
passed all five tests, including a null and repeated label round trip
through the installed headers and shared library.

```sh
for test in ZdfOpenFailureTest ZdfSeriesTest ZdfTest ZdfStoreTest
do
  ZDF_TEST_STRINGS=1 valgrind --vgdb=no --track-origins=yes \
    --error-exitcode=99 --leak-check=full "$b/bin/$test" -q
done
scripts/zverify --jobs 4 --json --change HEAD zdb/src/Zdb.cc zdf zdf_pq \
  packaging/tests/storage/df.cc docs/framework.md arc/zdf/011_strings/index.md
git diff --check
```

Memcheck 3.26.0 passed all four binaries after the shutdown fix, with
zero errors, no suppressions and zero definitely, indirectly or possibly
lost bytes. Between 33,440 and 34,976 bytes remained reachable per
process. The environment setting selects the memory-backed string cases
in `ZdfSeriesTest`. The other binaries ran their normal test sets.
Cancellation, failure and stop cases checked callback completion and
release of readers and writers.

The change-scoped audit selected 28 files and reported no findings or
errors. It emitted parser recovery diagnostics and could not resolve some
test includes that Clang resolved during the build. The verifier excludes
the [CMake manifest](../../../zdf/src/CMakeLists.txt) and
[installed consumer](../../../packaging/tests/storage/df_db.cc). Reviewed
both manually and exercised them through the staged installations.
The diff whitespace check passed. No planned checks remain outstanding.
