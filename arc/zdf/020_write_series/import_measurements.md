# Parquet import measurements

Set `ZDF_PQ_BENCH=1` for [ZdfPqLoadTest](../../../zdf_pq/test/ZdfPqLoadTest.cc)
in the instrumented Clang Debug build. This run used the same host and heap
defaults as the [writer measurements](writer_measurements.md). No CPU pinning
was added. Other build and test tasks shared the machine.

The driver generates a single Raw row group containing 3,200 observations
of one symbol. Each case opens a fresh frame with one indexed timestamp
and either one or fifteen signed 64-bit series. Every 32-row batch in
the late cases reverses the last two observations. After writer drain,
the test checks the row counts and reads all fields back in rank order.
With a follower it also checks 3,200 live deliveries for ordered input
and 3,100 for late input. All 24 cases passed.

The [importer](../../../zdf_pq/src/ZdfPq.cc) uses the same decoder,
schema setup and stop path for each case. The test-only tuple control
copies each observation into a reusable runtime tuple. The direct control
uses scalar getters on the decoded columns. Both controls locate and
insert late rows explicitly. The columns path uses `DFWriter::submit`.

## Timing

Elapsed nanoseconds per row include file opening, initial frame creation,
decoding, writing and drain, through completion on the calling thread.
The batch p99 is the 99th smallest of 100 batch durations from decode start to
acceptance, including any lookup or insert waits. The first interval also
includes frame opening. These intervals can span multiple shard turns.

The turn p99 is the largest of 99 samples by the nearest-rank rule.
Each sample times the call to `advance()` on the frame shard for one
subsequent batch. It includes nested synchronous work and ends when the
call returns, excluding queue time and asynchronous waits. The first
batch starts on the caller and the final EOF and drain are also excluded.
These elapsed times do not isolate CPU time or establish Release speed.

| Series | Late | Follower | Path | ns/row | p99 ns/batch | p99 ns/turn |
| ---: | :---: | :---: | --- | ---: | ---: | ---: |
| 2 | no | no | tuple | 2654 | 174821 | 176460 |
| 2 | no | no | direct | 2127 | 120989 | 121819 |
| 2 | no | no | columns | 1468 | 80345 | 81103 |
| 2 | no | yes | tuple | 2364 | 127328 | 128059 |
| 2 | no | yes | direct | 2265 | 105840 | 106445 |
| 2 | no | yes | columns | 2079 | 106089 | 106866 |
| 2 | yes | no | tuple | 11508 | 525076 | 153031 |
| 2 | yes | no | direct | 11640 | 499036 | 142455 |
| 2 | yes | no | columns | 12497 | 553537 | 146439 |
| 2 | yes | yes | tuple | 13776 | 565959 | 167199 |
| 2 | yes | yes | direct | 12033 | 504209 | 162524 |
| 2 | yes | yes | columns | 16898 | 693311 | 244221 |
| 16 | no | no | tuple | 6890 | 494877 | 495706 |
| 16 | no | no | direct | 6751 | 695389 | 700034 |
| 16 | no | no | columns | 11869 | 864480 | 866623 |
| 16 | no | yes | tuple | 14073 | 945620 | 947472 |
| 16 | no | yes | direct | 15379 | 902678 | 904798 |
| 16 | no | yes | columns | 14327 | 1312307 | 1315230 |
| 16 | yes | no | tuple | 78465 | 3624015 | 511499 |
| 16 | yes | no | direct | 74737 | 3497079 | 638750 |
| 16 | yes | no | columns | 70486 | 3449749 | 762647 |
| 16 | yes | yes | tuple | 74440 | 3653726 | 712843 |
| 16 | yes | yes | direct | 85238 | 3720598 | 842314 |
| 16 | yes | yes | columns | 81500 | 3744916 | 782251 |

## Source buffers and access

The fixed fixture holds one 25,600-byte page per field, including the
length-prefixed symbol, and one array of typed columns with outcomes.
Bytes and allocations below are calculated for these simultaneously
live source buffers. They exclude schema storage, decoder metadata, the
runtime tuple, storage-engine allocations and heap rounding. A separate Heaptrack
run of the complete test process, including the matrix and functional
tests, recorded 545,652 allocation calls and 15.54 MB peak heap use.
These totals include all 24 cases.

| Series | Path | Source bytes | Source allocations | Bindings | Getter calls | Setter copies |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 2 | tuple | 78480 | 4 | 2 | 6400 | 6400 |
| 2 | direct | 78480 | 4 | 2 | 6400 | 0 |
| 2 | columns | 78480 | 4 | 2 | 200 | 0 |
| 16 | tuple | 444720 | 18 | 16 | 51200 | 51200 |
| 16 | direct | 444720 | 18 | 16 | 51200 | 0 |
| 16 | columns | 444720 | 18 | 16 | 1600 | 0 |
