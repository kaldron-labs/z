# Writer measurements

On 2026-12-18 the [writer test](../../../zdf_db/test/ZdfWriteColumnTest.cc)
ran the 24 cases below in the selected Clang Debug build. The host reported an Intel Xeon
Platinum 8488C, CPUs 0–7 available and Ubuntu Clang 21.1.8. The run used
the in-memory store, the test's default heap configuration and no
additional CPU pinning. To repeat the matrix with the integrated driver,
build with `Z_DF_TEST=ON` and set `ZDF_WRITE_BENCH=1` for
`ZdfWriteSeriesTest`.

Each case created an empty frame with one indexed `DateTime` and either
one or fifteen `Int64` series. It wrote 100 batches of 32 rows each.
The late cases interchanged the last two observations of every batch.
A follower, when present, projected the first integer field and received
3,200 ordered appends or 3,100 appends with 100 historical inserts
skipped. All cases checked these delivery counts and values where
applicable, every stored field by rank, and binding and getter counts.
The matrix and subsequent functional retry tests passed.

The tuple path filled one reusable runtime tuple with setters on every
row. The direct path exposed the same columns through scalar getters at
the current row. Both performed the late lookup and insertion explicitly.
The columns path passed vector views through a single `submit` per batch.
All three used one writer per case.

Timing started on the shard after input generation and ended at batch
completion, excluding acquisition, final drain and verification. The
mean divides the summed intervals by 3,200. The p99 is the 99th smallest
of 100 batch intervals. It includes asynchronous lookup and insertion
waits. The last column measures the initial shard turn through return
from submission, including inline work and excluding later continuations.
These single Debug runs do not establish relative speed in Release.

## Timing

| Fields | Late | Follower | Path | Mean ns/row | p99 ns/batch | p99 ns/turn |
| ---: | :---: | :---: | --- | ---: | ---: | ---: |
| 2 | no | no | tuple | 2096 | 98368 | 100938 |
| 2 | no | no | direct | 1973 | 146231 | 147539 |
| 2 | no | no | columns | 1039 | 57792 | 59473 |
| 2 | no | yes | tuple | 1844 | 86025 | 86887 |
| 2 | no | yes | direct | 1784 | 78432 | 79269 |
| 2 | no | yes | columns | 1681 | 101149 | 102416 |
| 2 | yes | no | tuple | 11096 | 473673 | 139029 |
| 2 | yes | no | direct | 10271 | 467345 | 127768 |
| 2 | yes | no | columns | 11366 | 719315 | 197908 |
| 2 | yes | yes | tuple | 11653 | 530609 | 154404 |
| 2 | yes | yes | direct | 13229 | 731274 | 232726 |
| 2 | yes | yes | columns | 12485 | 599031 | 190132 |
| 16 | no | no | tuple | 6351 | 298812 | 300912 |
| 16 | no | no | direct | 4955 | 180528 | 181538 |
| 16 | no | no | columns | 4833 | 180029 | 181641 |
| 16 | no | yes | tuple | 6360 | 313691 | 314855 |
| 16 | no | yes | direct | 5814 | 208047 | 208964 |
| 16 | no | yes | columns | 6328 | 292553 | 294442 |
| 16 | yes | no | tuple | 83207 | 3666304 | 423416 |
| 16 | yes | no | direct | 64351 | 2839420 | 332932 |
| 16 | yes | no | columns | 65130 | 2805762 | 287326 |
| 16 | yes | yes | tuple | 71492 | 3207590 | 433192 |
| 16 | yes | yes | direct | 56325 | 2603166 | 301578 |
| 16 | yes | yes | columns | 58495 | 2581061 | 397483 |

## Input storage and writer probes

These counts were identical across ordering and follower choices.
Input bytes are the live timestamp array, the integer buffer capacity
and the reusable tuple size where allocated. Source allocation counts
include the integer buffer and optional tuple. Setter copies count
fields assigned to that tuple. The writer probes count schema bindings
and getter calls, including one getter per vector per submission.
The storage figures exclude allocator overhead, metadata, callbacks
and internal writer or store allocations. A separate Heaptrack run of the whole test process, including all
24 cases and the functional tests, recorded 548,924 allocation calls
and 11.09 MB peak heap use. It did not attribute totals to individual cases.

| Fields | Path | Input bytes | Source allocations | Setter copies | Bindings | Getters |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 2 | tuple | 672 | 2 | 6400 | 2 | 6400 |
| 2 | direct | 640 | 1 | 0 | 2 | 6400 |
| 2 | columns | 640 | 1 | 0 | 2 | 200 |
| 16 | tuple | 4368 | 2 | 51200 | 16 | 51200 |
| 16 | direct | 4224 | 1 | 0 | 16 | 51200 |
| 16 | columns | 4224 | 1 | 0 | 16 | 1600 |
