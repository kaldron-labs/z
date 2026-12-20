# 025 · Separate native tables from time-series storage

The [implementation plan](plan.md) separates native tables in `Zdf`
from stored tables in `ZdfDB`. Arrow uses the core alone. Parquet
works with open tables supplied by its caller.

* [Technical plan](plan.md#technical-plan)
* [Rename inventory](plan.md#1-apply-the-rename-inventory)
* [File moves and caller updates](plan.md#2-move-the-native-table-and-its-test)
* [Verification](plan.md#7-verify-the-split)

## Implementation

The [native table header](../../../zdf/src/ZdfTable.hh) contains the
shared column types. The [database table header](../../../zdf_db/src/ZdfDBTable.hh)
exposes open tables and their readers and writers. The
[Parquet interface](../../../zdf_pq/src/ZdfPq.hh) takes a caller-supplied
table resolver for imports and an open table for exports. The Parquet
test clients share the store setup for those calls.

## Verification

The native table test passed at the first boundary. A separate Arrow
installation passed the native and Arrow unit suites. An external Arrow
file round trip passed with both CMake and pkg-config discovery, and
Valgrind reported no definite leaks or memory errors in that consumer.
The installed headers, exported targets and loaded libraries used by
that consumer contain neither database component.

The combined SDK passed five installed storage tests in each discovery
mode. The three license and notice files matched their installed copies.
All four database examples ran successfully. The instrumented Arrow
round trip with storage also passed Valgrind.

The cached pre-split build passed all three Parquet suites. Its database
suites failed before the refactor. The new exporter reopened the
pre-split SQLite fixture and produced 16 byte-identical outputs. The
new importer loaded the original Parquet files into a fresh database,
and the persisted-value checks passed in a second process.

The instrumented Arrow table, native column write, Parquet persistence
and Parquet load checks passed. All 24 import benchmark cases matched
the baseline counters for bindings, getters, row copies, page and block
bytes, and append calls. Timings varied with concurrent builds.

The combined Clang Debug build passed the five unit suites, three
integration suites and two interoperability suites. The Make runner
passed four unit suites. CTest covered the full test selection after the
Make runner was stopped during repeated Ninja rebuilds.

The archive link and header guard checks passed. The expanded source
audit reported naming and formatting findings, including the planned
database test basenames. Windows builds were outside this verification.

## Heap ID follow-up

Native table telemetry uses `Zdf.Batch`, `Zdf.VColumn` and
`Zdf.Columns`. Database heap IDs use the `ZdfDB.` prefix and the new
table and column names. Use the new IDs in heap tuning and telemetry
filters.
