# Goldfish Annotated Review Report

Status: resolved

**Historical scope** The step numbers and lines below refer to the
591-line plan at the end of round 1. The author subsequently narrowed
verification. Follow the [current implementation plan](plan.md#detailed-implementation-plan)
for the active file list and tests.

The revised plan keeps the mixed and corrupt cases from M3 without
the large dictionary fixture. Apache footer checks and normal decoding
replace M4's physical inspection. Timing the existing exports replaces
M5's benchmark modes. M2 uses the persistence driver, and the two
new test files in M7 are no longer planned.

The [Stage 9 report](implementation_readiness_report.md) records the
original findings. M1 was resolved during review with a single count-only
boundary test. All ten proposals below were accepted and applied.
N1 was declined. No findings were contested, escalated or left open.
The author also requested [Windows zconfig coverage](plan.md#windows-zconfig-and-snappy),
which is now in the plan. Its setup script is already in M7. The
PowerShell front end forwards the component selection unchanged.
The [non-goals](plan.md#non-goals) now explicitly exclude data migration
and backward compatibility. The rebuild remains required.

## Prioritized Findings & AI Suggestions

### M2 · Invalid save callbacks · Major

* **Reviewer findings** readiness-1-3
* **Affected scope** [Steps 8 and 10](plan.md#detailed-implementation-plan), lines 371–381 and 412–418
* **Discrepancy** The plan specifies one completion without saying where an invalid choice completes.
* **Rationale** An inline callback can re-enter the caller during submission.
* **AI suggestion** PROPOSE FIX
* **Justification** The current [open path](../../../zdf_db/src/ZdfDBStore.cc#L1067-L1084) already routes work to a frame shard. [Store](../../../zdf_db/src/ZdfDBStore.hh#L53-L78) exposes the matching dispatch and verification APIs. Preserving that execution context avoids a second callback convention.
* **Proposed edit** Append to step 8 and state the same guarantee in the header.

On an invalid choice, use `store.run(store.shard(key), …)` to deliver one `SaveResult` error on the frame shard. Move `done` into that work item and return before opening the frame or creating a file. In step 10, submit from the test thread and record `store.invoked(shard)` inside the existing error callback. Check it after shutdown.

### M3 · Mixed and corrupt fixtures · Major

* **Reviewer findings** codebase-1-1
* **Affected scope** [Step 5](plan.md#detailed-implementation-plan), lines 323–345
* **Discrepancy** The mixed file uses a Zstd signal while the group 0 failure needs a Snappy signal.
* **Rationale** The current fault corrupts both pages, so it cannot establish that two valid rows drain first.
* **AI suggestion** PROPOSE FIX
* **Justification** The [fixture](../../../zdf_pq/test/ZdfPqTestData.hh#L262-L296) already splits the signal into two pages. A separate fault selection can reuse that split. The small budget fixture can stay unchanged.
* **Proposed edit** Replace the instructions for switching codecs and breaking the second page.

Store one codec on each fixture chunk and reuse it for the dictionary, data and footer. In group 1 swap the symbol and signal codecs, keeping timestamps Raw. In the separate load failure case use Snappy for the group 0 signal and corrupt only its page starting at row 2. For the large read, add an unused 2,048-byte printable string generated with `ZmRandom{1}` to the mixed file’s Snappy dictionary. Assert its stored body exceeds 1,024 bytes. Keep the small dictionary for the budget check.

### M4 · First physical page · Major

* **Reviewer findings** codebase-1-3
* **Affected scope** [Step 12](plan.md#detailed-implementation-plan), lines 443–460
* **Discrepancy** The stream advance can include bytes skipped before the returned data page.
* **Rationale** Arrow [skips non-data records](https://github.com/apache/arrow/blob/apache-arrow-23.0.1/cpp/src/parquet/column_reader.cc#L445-L449). Their length would inflate the inferred header size.
* **AI suggestion** PROPOSE FIX
* **Justification** The [Zdf encoder](../../../zdf_pq/src/ZdfPqWrite.cc#L454-L469) writes the page type first. [CompactOut](../../../zdf_pq/src/ZdfPqWrite.cc#L51-L73) encodes field 1 as I32 and value zero as a single zero byte. This permits a small assertion specific to Zdf output without adding a Thrift parser.
* **Proposed edit** Insert before the existing PageReader measurement.

For this writer’s output, check that the next two bytes at each expected header offset are `0x15 0x00` (compact field 1, I32, DATA_PAGE). Peek without advancing. Require the returned V1 page and chunk to each report the group’s row count, including nulls. Keep this assertion local to the peer’s Zdf output checks.

### M5 · Reproducible save measurements · Major

* **Reviewer findings** readiness-1-1, codebase-1-4, style-1-2
* **Affected scope** [Verification at each handoff](plan.md#verification-at-each-handoff), lines 532–560
* **Discrepancy** The current save phase batches several operations. Peak RSS cannot demonstrate scratch reuse.
* **Rationale** The [driver](../../../zdf_pq/itest/zdfpqpersistencetest.cc#L306-L347) saves two small frames and deliberately fails another export. Each [save](../../../zdf_pq/src/ZdfPqWrite.cc#L582-L585) creates its own export.
* **AI suggestion** PROPOSE FIX
* **Justification** Use the driver and SQLite session already in scope. Keep the benchmark manual. Separate process peak memory from retained memory across saves. Drop the inference about private buffer capacities. This keeps instrumentation out of production.
* **Proposed edit** Add the modes to step 11, document them in step 13 and replace the last verification paragraph with the procedure below.

Add opt-in `--phase seed-bench DIR` and `--bench DIR PATTERN CODEC REPEATS` to the persistence driver. Seed two 65,536-row Native frames once. Use the same ascending nanosecond timestamps, currency and close. For `repeat`, use trade count 7 and price 1. For `random`, use a local `ZmRandom{1}` with two successive `randInt()` draws combined into a nonnegative 63-bit count and `rand53()` for price. Keep these runs outside CTest.

Use the SQLite module path from the integration test’s generated environment. From the repository root on Linux, with `b=build/zdf-parquet-config`, run the following.

```sh
driver="$b/bin/ZdfPqPersistenceTest"
export ZDB_MODULE="$PWD/$b/zdb_sl/src/libZdbSL-$(cat VERSION).so"
dir=$(mktemp -d)
"$driver" --phase seed-bench "$dir"
for pattern in repeat random
do
  for codec in Raw Zstd Snappy
  do
    /usr/bin/time -v "$driver" --bench "$dir" "$pattern" "$codec" 1
    "$driver" --bench "$dir" "$pattern" "$codec" 5
  done
done
```

Time each save from submission through completion and record output bytes. Use Raw as the baseline. Measure an idle baseline for 100 ms before submission. From a separate thread, keep one callback outstanding on the frame shard and measure enqueue-to-entry delay with `Zm::monotonicNS`. Separate idle samples from samples submitted during each save. Stop posting at completion and drain before closing the store. Report sample count, median, p99 and maximum. Mark an empty window unmeasured. Use the single-save process for peak RSS. In the five-save run record current RSS after each drained save and investigate sustained growth or shard stalls. Report differences without a latency threshold.

### M6 · Build evidence · Major

* **Reviewer findings** style-1-1, codebase-1-6
* **Affected scope** [Verification at each handoff](plan.md#verification-at-each-handoff), lines 471–487 and 510–560
* **Discrepancy** The prescribed Debug build cannot support a Release comparison or sanitizer claims.
* **Rationale** Memcheck and timings in one build provide limited evidence.
* **AI suggestion** PROPOSE FIX
* **Justification** [Build constraints](../../../skills/build-and-test/SKILL.md) keep this work in the current tree. [Testing guidance](../../../docs/testing.md#build-and-run) and [build acceptance](../../../docs/build.md#acceptance) distinguish the other checks.
* **Proposed edit** Insert after the platform coverage sentence.

Treat Debug timings as diagnostic. Record compiler, CPU, affinity and heap settings. List matching Release comparisons and Clang ASan and LSan runs as pending unless separately verified. Preserve the configured build for both handoffs.

### M7 · File scope · Major

* **Reviewer findings** codebase-1-5, readiness-1-5
* **Affected scope** [Detailed Implementation Plan](plan.md#detailed-implementation-plan), lines 263–469
* **Discrepancy** The write scope mixes links to existing files with proposed paths and read-only references.
* **Rationale** An implementer has to reconstruct which paths change in each stage.
* **AI suggestion** PROPOSE FIX
* **Justification** One compact list identifies each edit and can be compared with the final diff. Paths below are repository-relative. Files used only for reference and generated output are excluded.
* **Proposed edit** Insert before stage 1. Retain the working links in the numbered tasks.

| Stage | Action | Paths from repository root |
| --- | --- | --- |
| 1 | Create | `packaging/dependencies/windows-snappy.json` |
| 1 | Modify | `cmake/ZDependencies.cmake`, `scripts/setup-deps`, `scripts/setup-windows-tools.ps1`, `packaging/debian/Debian.cmake`, `packaging/LinuxSDK.cmake` |
| 1 | Modify | `zdf_pq/src/CMakeLists.txt`, `zdf_pq/src/ZdfPqWire.hh`, `zdf_pq/src/ZdfPqRead.cc`, `zdf_pq/test/ZdfPqTestData.hh`, `zdf_pq/test/ZdfPqWireTest.cc`, `docs/dependencies.md`, `docs/zconfig.md` |
| Both | Modify | `zdf_pq/test/CMakeLists.txt`, `zdf_pq/test/ZdfPqLoadTest.cc`, `zdf_pq/interop/zdfpqpeer.cc`, `zdf_pq/itest/zdfpqpersistencetest.cc`, `zdf_pq/README.md`, `zdf_pq/interop/README.md` |
| 2 | Create | `zdf_pq/test/ZdfPqFixture.hh`, `zdf_pq/test/ZdfPqSaveTest.cc` |
| 2 | Modify | `zdf_pq/src/ZdfPq.hh`, `zdf_pq/src/ZdfPqWrite.cc`, `zdf_pq/itest/README.md`, `arc/zdf/010_snappy/index.md` |

### N1 · Empty dictionary fixture · Nit

* **Reviewer findings** readiness-1-4
* **Affected scope** [Step 5](plan.md#detailed-implementation-plan), lines 323–338
* **Discrepancy** A dedicated zero-entry Snappy dictionary case was suggested.
* **Rationale** The architecture mentions a zero-length decoder destination.
* **AI suggestion** DECLINE
* **Justification** The production instruction already covers the destination. This optional fixture would expand the requested test scope. Retain the current dictionary cases.
* **Proposed edit** Step 5 stays unchanged for this item.

No edit. Leave this edge case outside the test matrix.

### N2 · Chunk size terminology · Nit

* **Reviewer findings** style-1-3
* **Affected scope** [Step 9](plan.md#detailed-implementation-plan), lines 389–391
* **Discrepancy** “Expanded chunk count” is ambiguous.
* **Rationale** The result represents bytes including the header.
* **AI suggestion** PROPOSE FIX
* **Justification** The [metadata table](plan.md#count-bytes-and-publish-once) defines H and U.
* **Proposed edit** Replace “expanded chunk count”.

expanded chunk size in bytes (`H + U`)

### N3 · Page growth · Nit

* **Reviewer findings** style-1-4
* **Affected scope** [Steps 11–12](plan.md#detailed-implementation-plan), lines 426–460
* **Discrepancy** “For each codec” could include Raw.
* **Rationale** Raw always has equal stored and expanded lengths.
* **AI suggestion** PROPOSE FIX
* **Justification** Use existing groups and the tail for both comparisons. No additional fixture is needed.
* **Proposed edit** Replace the two growth assertions with a single sentence in step 12.

Across the existing fixture pages require `S = U` for Raw and observe both `S > U` and `S < U` for each of Snappy and Zstd.

### N4 · Suite selection · Nit

* **Reviewer findings** style-1-5
* **Affected scope** [Verification at each handoff](plan.md#verification-at-each-handoff), lines 473–486
* **Discrepancy** The instructions rely on local build tree names.
* **Rationale** A different checkout may silently omit a suite.
* **AI suggestion** PROPOSE FIX
* **Justification** The current tree does register all three suites. A read-only listing makes that prerequisite checkable elsewhere.
* **Proposed edit** Replace the reference to the default Debug tree.

Confirm `zdf_pq` is selected in `Z_TEST_MODULES`, `Z_INTEGRATION_MODULES` and `Z_INTEROP_MODULES`. Run `ctest --test-dir build/zdf-parquet-config -N -L '^zdf_pq-(unit|integration|interop)$'` and require all three suites.

### N5 · Distribution names · Nit

* **Reviewer findings** style-1-6
* **Affected scope** [Step 2](plan.md#detailed-implementation-plan), lines 288–293
* **Discrepancy** The package list leaves its distribution order implicit.
* **Rationale** Two families use the same package name.
* **AI suggestion** PROPOSE FIX
* **Justification** The [installer](../../../scripts/setup-deps#L254-L266) defines the order.
* **Proposed edit** Replace the package mapping sentence, preserving its existing links.

Probe `snappy` via pkg-config. Use `libsnappy-dev` on Debian/Ubuntu, `snappy-devel` on Fedora/RHEL, `snappy` on Arch and `snappy-devel` on openSUSE. Request `snappy` in the prefix installer.
