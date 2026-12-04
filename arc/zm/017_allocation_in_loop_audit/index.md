# Allocation in loops

Eight Zm test programs disable `allocation_in_loop` below their includes.
The directive covers the test fixtures while retaining the other checks.
The follow-up scan covered the eight tests and four benchmarks. It reported
zero test findings for `allocation_in_loop` and the same eight benchmark
findings, with full coverage.

| Benchmark | Effect on the measurement |
| --- | --- |
| [zmbench](../../../zm/bench/zmbench.cc#L54) | The function-local static allocates once. The timed pass includes cold initialization and worker startup. The shared increment also races across the benchmark workers. |
| [zmhashbench](../../../zm/bench/zmhashbench.cc#L95) | The Meyers helper is unused. The two table allocations are outside their individual hash timers and included in overall time. The `J` insertions run after overall time is printed. |
| [zmhashthreadbench](../../../zm/bench/zmhashthreadbench.cc#L25) | Every timed insert attempt constructs a connection, including attempts that find a live entry. The timer reflects connection churn and hash contention together. |
| [zmheapbench](../../../zm/bench/zmheapbench.cc#L54) | The allocation and deletion are part of the workload, which also includes vector and list allocation. The reported time covers the combined workload. |

## Benchmark changes

- `zmbench` warms each worker's lookup before timing, observes the returned
  pointers without mutating the shared objects, and counts constructions
  atomically. The divisor uses the actual worker and iteration counts.
- `zmhashthreadbench` preallocates two reusable connections and starts the timer
  after all three workers are ready. Each worker publishes its counters once.
- `zmhashbench` removes the unused singleton code and suppresses allocation
  findings for fresh table setup and the untimed insertion fixture.
- `zmheapbench` suppresses the check for its allocation workload.

All four benchmarks built and ran normally and under AddressSanitizer.
The four singleton measurements each reported zero constructions during
timing. The final scoped verifier run reported zero `allocation_in_loop`
findings across the tests and benchmarks, with full coverage.
