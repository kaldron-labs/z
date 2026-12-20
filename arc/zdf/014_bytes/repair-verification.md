# Phase 014 repair verification

The reviewed source diff, untracked files and workload inputs were saved
before implementation. The paused-reader test failed on the reviewed
implementation. With the purge guard, it read all 513 values at their
original offsets, reopened at head zero, and advanced the retained head
to 512 only after purge during delivery. A pending metadata update
rejected purge and preserved the old head.

| Repair | Verification |
| --- | --- |
| R1 | Paused initial seek, unresolved forward seek, rejected update, callback purge and reopen in `ZdfOpenFailureTest`. The wide-index regression passed. |
| R2 | Interleaved text and bytes, repeated destinations, shorter live buffers, replay, pause, nested delivery and failure through the Zdf tests. Each live selection binds its direct series once. Finite reads share the component read and transfer one pin run per direct series. |
| R3 | Raw append frames into the selected block. Dataframe appends reuse their staging buffers and bind direct fields before subscriber callbacks. Existing rollover, codec failure, null, embedded-zero and rejected append tests passed. |
| R4 | Checked cursor positions and later bad entries in a 1,365-entry block, exact failing offset in a dataframe read requesting an earlier value, and restart coverage for historical codecs and resumed tails. |
| R5 | A test mock holds local header and payload acceptance. Tests read queues of 1, 16 and 64 pending blocks in reverse, retire in mixed order, and verify ordered shutdown and balanced pins. Separate header and payload failures reach the paused reader and writer. |
| R6 | The installed consumer built and used the symbol, text and byte openers through CMake and pkg-config. Tests passed both with and without a plugin directory. |
| R7 | The multiplexer fixture failed before the checker repair and passed afterwards. The two saga initializers were restored, and the reduced compile probe accepted both forms with deleted copy and move constructors. [Phase 018](../018_parquet_zcomp/index.md) supersedes the private Snappy import work. |

The Clang Debug Zdf and ZdfPq unit and integration suites and the Zcomp
unit, integration and interoperability suites passed. Apache Parquet C++
verified the ZdfPq output and produced independently encoded input,
including LZ4_RAW and the checksum-verified AAPL round trip. The four
Memcheck programs reported zero errors and zero definitely, indirectly
or possibly lost bytes. The four examples matched their documented output.
The installed Parquet interoperability run loaded all plugins from the
staged SDK's configured library directory.

Zdb unit and integration tests and ZdbSL unit tests passed after
rebuilding. The configured ZdbSL Saga test encountered stale SQLite
schema in its existing fixture. All seven rebuilt ZdbSL integration
programs passed with fresh working directories and the same test settings.

The storage fixtures reproduced the [record totals and SQLite sizes](storage.md).
Each four-byte pattern used 57,344 framed bytes and 58,752 serialized
record bytes for all four policies. The long workload produced SQLite
files of 1,368,064 bytes raw, 155,648 bytes LZ4, 192,512 bytes Snappy
and 143,360 bytes Zstandard.

Focused verification reached 213 selected files with zero findings and
zero verifier errors. Its 3,163 diagnostics include parser recovery and
include-resolution coverage gaps. The checkout-wide change selection still
reports findings in the concurrently edited Arrow sources and unfinished
archive material. The verifier lint and test suites passed before the
instrumentation work. The checkout-wide findings were excluded from the
final handoff at the user's direction.

## Append timing

The reviewed implementation was rebuilt from the preserved diff and
untracked files with the same Clang Debug commands. Both benchmark
executables used the same backing libraries, plugins, inputs and session
configuration. A sample measures append through local acceptance on the
owning shard. It excludes store initialization and the final writer stop.

The bulk workload appends two 4,093-byte direct fields per tuple into a
live subscriber with a repeated text selection. Each field uses one
block per row. The standalone LZ4 fallback case writes four-byte values.

| Workload | Rows | Reviewed milliseconds | Repaired milliseconds |
| --- | ---: | --- | --- |
| Null | 262,144 | 73.51, 55.70, 55.91, 55.36, 66.31 | 54.29, 67.14, 76.53, 42.26, 68.91 |
| Four-byte raw | 262,144 | 63.42, 65.43, 64.73, 65.02, 65.02 | 52.96, 55.99, 58.53, 55.07, 53.44 |
| Maximum raw | 4,096 | 166.69, 107.36, 108.37, 105.48, 150.39 | 104.53, 116.58, 157.40, 119.95, 169.21 |
| LZ4 fallback | 65,536 | 26.95, 27.43, 27.40, 27.33, 27.54 | 41.86, 23.51, 24.81, 23.12, 22.95 |
| Wide live batch | 4,096 | 433.89, 382.51, 332.84, 554.29, 372.76 | 218.47, 304.67, 350.29, 228.70, 235.46 |
| Wide live batch | 8,192 | 977.79, 920.76, 924.17, 1,014.44, 818.89 | 425.39, 630.04, 432.51, 402.14, 404.71 |

Builds shared the host during these samples. The wide-batch median
fell from 924.17 to 425.39 milliseconds at 8,192 rows. Null and maximum
raw values showed variable wall-clock times. These timings measure
latency. The instrumented build was run separately for operation counts.

A second set of five samples alternated execution order on CPUs 5–7.
The median times below include single-block raw, numeric and symbol
controls. The null and maximum cases did not reproduce the slower medians
from the first run.

| Workload | Rows | Reviewed median (ms) | Repaired median (ms) |
| --- | ---: | ---: | ---: |
| Single-block raw | 512 | 0.19 | 0.15 |
| Null | 262,144 | 76.30 | 63.14 |
| Four-byte raw | 262,144 | 61.98 | 54.37 |
| Maximum raw | 4,096 | 100.30 | 99.37 |
| LZ4 fallback | 65,536 | 25.68 | 22.64 |
| Integer | 262,144 | 17.78 | 17.72 |
| Repeated symbol | 262,144 | 64.30 | 64.66 |
| Wide live batch | 4,096 | 341.11 | 319.30 |
| Wide live batch | 8,192 | 815.50 | 493.99 |

For this bulk selection, the reviewed loop checks the existing pin array
for each of the two new rows and again for the repeated text column.
That yields `2N² + N` collection comparisons across one uninterrupted
batch of `N` distinct rows per series. The repaired loop compares once
against the previous row for each contributing series, yielding
`2(N - 1)` comparisons. These are calculated collection costs. They
exclude validation at delivery.

Raw, nonempty append has one payload copy into the block. Dataframe
append adds one staging copy once its capacity has stabilized. These are
code-path counts.

## Instrumented workloads

Enable `Z_DF_TEST` to build the shard-local mock and counters under
`Zdf_TEST`. The delayed-save tests hold local acceptance, read every
outstanding value in reverse order, and complete header and payload
stages in mixed order. Both fault cases verify reader and writer errors
and reject a subsequent read. The writer's stop completes after the
final retirement, and the allocated index is released once.

| Pending depth | Lookup comparisons | Retirement comparisons | Index allocations |
| ---: | ---: | ---: | ---: |
| 1 | 1 | 0 | 0 |
| 16 | 22 | 17 | 1 |
| 64 | 66 | 64 | 1 |

At depth 16 the header fault used 22 lookup and 20 retirement
comparisons. The payload fault used 22 and 16. Successful saves retained
their bytes through both stages, and their payload rows were unpinned
after stop.

| Rows and path | Pin comparisons | Delivery pins | Released delivery pins |
| --- | ---: | ---: | ---: |
| 128 live | 382 | 512 | 512 |
| 256 live | 766 | 1,024 | 1,024 |
| 128 replay | 254 | 256 | 256 |
| 256 replay | 510 | 512 | 512 |

The live comparison count includes writer notification pins and the
subscriber's two runs. Replay uses one pin per backing row across the
two distinct series, including a repeated selection into a separate
buffer. Each direct field in the wide dataframe workload had one staging
copy and one block copy per row. Both staging buffers grew on the first
tuple and recorded zero growth over both timed-size batches. The
standalone short-value fixtures recorded 8,192 payload copies and
14 placement retries for each policy, with 8,192 compression attempts
per compressed policy and one block copy even after raw fallback.
Standalone maximum-size writes recorded one payload copy per row after
rollover, and null writes recorded zero payload copies.

Cold reads of offsets 0 and 1,364 in a 1,365-null block each visited
1,365 frames in validation and one frame in delivery. A read from the
active tail at offset zero visited one frame for delivery and zero
during validation.

## Callback pins

This follow-up supersedes the R2 last-row comparison and its comparison
counts above. Every delivery owner takes its own [Zdb row pin](../../../zdb/src/Zdb.hh).
Releasing one owner leaves the row pinned for any others. An aborted update
[clears the count](../../../zdb/src/Zdb.cc), so holders drop their references
without calling `unpin()` on that row.

- A [direct reader](../../../zdf_db/src/ZdfDBColumn.hh) fills the destination
  while the cursor holds the block. If any value borrows bytes, the batch
  takes one pin before the cursor can move. Nulls and owned decodes need none.
- A [writer notification](../../../zdf_db/src/ZdfDBTable.cc) holds each direct field's
  pin in its scratch slot through dispatch, including nested writes.
  Installing an encoder resets the first-payload flag for that block.
- A [live subscriber](../../../zdf_db/src/ZdfDBRead.cc) takes a pin on its first
  nonempty value per series and again on the first payload published from
  each subsequent block. A partial batch keeps its pins until delivery or
  discard. Duplicate selections share the same pins. Abort checks still
  visit the retained rows before delivery.

[ZdfOpenFailureTest](../../../zdf_db/test/ZdfOpenFailureTest.cc) counts
notification and subscriber pins together on the live path. Replay counts
only batch pins. All acquired delivery pins in these workloads were released.

| Rows | Blocks across two series | Notification pins | Live batch pins | Replay pins |
| ---: | ---: | ---: | ---: | ---: |
| 128 | 256 | 256 | 256 | 256 |
| 256 | 512 | 512 | 512 | 512 |
| 128 | 4 | 252 | 7 | 4 |
| 256 | 4 | 508 | 7 | 4 |

In the four-block cases, a null forces rollover and another null starts the
second half of the batch. The full subscriber holds four blocks. A second
subscriber selects one series and takes two pins in its first callback
and one in its second. This exercises a new batch in the middle of a block.

The Clang 21 Debug run passed all eight configured Zdf, ZdfPq and Zcomp
suites. Memcheck reported zero errors and zero lost bytes for
`ZdfOpenFailureTest`. That test checks both release orders on a committed
row and verifies that aborting an update invalidates a held batch.
The affected source and test translation units also passed Clang syntax
checks with `Zdf_TEST` disabled.
