# Implementation and verification

The [plan](plan.md) uses the original baseline `190bb7f65`. Execution
started on `91360692de` with local changes including the rename from
Zarrow to ZdfArrow. Those changes form part of the working baseline.
The verification scope covers the native column migration and its
dependents.

## Configuration

Use the existing `build/clang-debug` Ninja tree with Clang 21.1.8,
Debug, contributor profile, all components and `Z_DF_TEST=ON`.
The configured selectors were preserved.

| Role | Selector |
| --- | --- |
| Unit | `zf;zcomp;zdf;zdf_pq;zdf_arrow` |
| Integration | `zcomp;zdf;zdf_pq;zdf_arrow` |
| Interop | `zcomp;zdf_pq;zdf_arrow` |
| Examples | `zdf` |
| Benchmarks | Empty selector, contributor defaults |

## Native columns

[ZfArray.hh](../../../zdf/src/ZdfTable.hh) separates capacity from
published length. The owner backs the physical span. For descriptors
the caller can copy the referenced bytes into tagged storage using
`retain`. The Boolean vector code follows the existing codes and
retains the nullable byte representation.

The [Arrow frame fixture](../../../zdf_db/test/ZdfArrowTableTest.cc)
is registered in the generated `zdf_arrow-unit-tests` manifest.
The [writer fixture](../../../zdf_db/test/ZdfWriteColumnTest.cc) supplies
owned spans at fresh addresses, exercises replay, and uses the same
physical bytes for Boolean and unsigned values.

## Metadata and allocation review

The store configuration path uses `ZfCf::handler<StoreCf>().update`
to fill the concrete thread array. The frame catalog and Arrow IPC
metadata use the FlatBuffers facet. Its table handler obtains actual
fields with `F::get(o)` and the vector representation uses the
container element type. These paths do not call runtime tuple vector
getters. Scalar tuple reflection remains separate.

Column owners, descriptor arrays, callbacks and test storage need
their own heap identities. In particular, the new Zdf test columns
use `Zdf.Test.Values` and `Zdf.Test.Slots` for the owner and slots.
The IPC matrix uses named heap telemetry as well as the Arrow buffer
counter.

## Checkpoints

- `cmake --build build/clang-debug -j8 --target zf-unit-tests` and
  `ctest --test-dir build/clang-debug -L '^zf-unit$' --no-tests=error --output-on-failure`
  passed after adding the new code to the exhaustive field table.
- Slice 1 built `zf-unit-tests zdf-unit-tests zdf_arrow-unit-tests zdf_pq-unit-tests`
  with the same command prefix. CTest with
  `-L '^(zf|zdf|zdf_arrow|zdf_pq)-unit$' --no-tests=error --output-on-failure`
  passed all four labels. Repairs included a typed null instant in a
  fixture, checking reservation release after subscriber stop and excluding
  adjustments on incomplete Parquet rows.
- `ZDF_WRITE_BENCH=1 build/clang-debug/bin/ZdfWriteSeriesTest -q`
  passed for two and 16 columns with 100 submissions of 32 values.
  Ordered native input required one bound append per column per turn,
  zero reflected getters and zero tuple setter copies. The benchmark
  also ran with observers and late events.
- Initial Arrow integration and interoperability labels passed after
  aligning the raw input in the zero-copy fixtures. The separately built
  peer reported Arrow 23.0.1 with LZ4 and Zstandard.
- `scripts/zverify --json -j 2 --change 190bb7f65 arc/zdf_arrow/001_vector_schema/plan.md zf zdf zdf_arrow zdf_pq cmake/ZComponents.cmake docs/framework.md docs/z_stl_boost_folly_bde_rust.md`
  returned zero findings after the writer fixture layout repairs.
  The checker reports syntax recovery in C++ templates and macros.
  Clang builds and the serializer inspection above supplement it.
- Slice 2 built `zdf-unit-tests zdf-integration-tests zdf_arrow-unit-tests`.
  `ctest --test-dir build/clang-debug -L '^(zdf-(unit|integration)|zdf_arrow-unit)$' --no-tests=error --output-on-failure`
  passed all three labels. The Arrow round trip reopens by key and
  exports six rows from offset 102 with a size series starting at 105,
  followed by a one-row tail and zero-row outputs. It requests 102
  directly. Purge and retained-head behavior are exercised separately.
  The change check above returned zero findings with ZdbSaga.hh, Zdb
  documentation and the installed consumer added to its scope.
- Slice 3 built `zdf-unit-tests zdf-integration-tests zdf_arrow-unit-tests
  zdf-examples zdf_pq-unit-tests zdf_pq-integration-tests zdf_pq-interop-tests`.
  The final rerun also built the Arrow integration and interop programs.
  `ctest --test-dir build/clang-debug -L '^(zdf-(unit|integration)|zdf_arrow-unit|zdf_pq-(unit|integration|interop))$' --no-tests=error --output-on-failure`
  passed all six suites. The two and 16 column persistence cases exercise
  4,097 rows across block rollover. The Arrow fixture now uses a
  shard-local retained-head probe for the request at 100 with head 102.
  Purging an index page requires 512 blocks, so the physical purge test
  remains separate.
- The shared build had two intermittent failures. Forced eviction had
  already retired a pin when settlement attempted to release it. The
  callback now checks whether the row is pinned. A rollover could also
  report failure after the tail had completed stop. The [removal audit](removals.md)
  describes the shared stop owner and the reversed completion test.
  The cold-read test now settles the first rollover before forced eviction.
  The direct save test waits for the actual backing-table lookup. Three
  consecutive runs of `ZdfSeriesTest -q` passed before the suite rerun.
- The [recovery experiments](recovery_checks.md) confirmed compensation
  at ordered cuts before both payload operations. Selective SQLite
  rejection while other writes continue can leave an inconsistent
  header and payload even after restart. This backend failure needs
  operational repair. The experiments did not simulate process kills.
- Installed the debug build with `cmake --install build/clang-debug --prefix "$PWD/build/vector-sdk"`.
  Configured `packaging/tests/storage` against that prefix with
  `Z_CONSUMER_PKG_CONFIG` both OFF and ON. Built `df` and ran
  `ctest -R '^installed-df$' --no-tests=error --output-on-failure`
  in each consumer build with and without `ZDF_LIBDIR`. All four passed
  after guarding the private instrumentation include in ZdfScale.hh.
- Slice 4 built the three Parquet test targets and passed the three
  labels with `-L '^zdf_pq-(unit|integration|interop)$'`. A stale callback
  total was corrected after removing the publish fault. With the
  [pinned AAPL fixture](../../zdf/006_parquet/mapping.md) verified by
  SHA-256 and its absolute path supplied in `ZDF_PQ_AAPL`, the integration
  and interop labels passed again. The independent peer reported success
  for `verify-aapl` as well as native and mixed cases. The 64 MiB boundary
  predicate and compressed expansion were tested separately. Delayed
  Parquet failure uses a stop fault. Zdf exercises live saga disposal.
- The [removal audit](removals.md) records the baseline comparison and
  remaining intentional uses. The integrated change check returned zero
  errors and findings. The 3,039 parser and include diagnostics limit
  its coverage. A damaged export-macro declaration had placed a nested
  Zf Index in the enclosing scope. The [checker](../../../tools/zverify/base-order)
  now recovers that scope. `pnpm --dir tools/zverify lint` passed and
  `pnpm --dir tools/zverify test` reported 143 passed and one skipped.

## Final checks

- Both instrumented workloads passed with `ZDF_PQ_BENCH=1` for
  `ZdfPqLoadTest` and `ZDF_WRITE_BENCH=1` for `ZdfWriteSeriesTest`.
  The Arrow heap log has 36 matrix rows across two widths, two lengths,
  three types and three codec settings. For 16 plain Int32 columns of
  65,536 rows, 4,194,304 native bytes were copied once. The one-value
  slices held 64 bytes. Compatible compressed Int32 needed no copy
  after decompression. Retained bytes vary with the physical owner.
- Built the independent peer with
  `cmake --build build/zdf_arrow-peer -j 4`. Ran the interop programs
  through the generated ZTestPrograms wrappers. The Arrow wrapper
  reported Arrow 23.0.1, both codecs and 18 passed matrix checks in
  six combinations. The Parquet wrapper reported native, mixed and AAPL
  round trips with the independent reader.
- Ran Valgrind with `--vgdb=no --track-origins=yes --error-exitcode=99
  --leak-check=full --errors-for-leak-kinds=definite,indirect`.
  The eight Arrow tests were Batch, Convert, Dictionary, Stream, File,
  Codec, Live and Heap. The five Zdf runs were the two separate
  `ZdfPersistenceTest` phases `replay-seed` and `replay-resume` on the
  same temporary SQLite database, `ZdfWriteSeriesTest`, `ZdfFloatTest`
  and `ZDF_TEST_DIRECT=1 ZdfOpenFailureTest` (22 cases). Float was
  rerun without the unsupported `-q` option. Each successful run
  reported zero errors and zero bytes definitely, indirectly or
  possibly lost. Some runtime allocations remained reachable.
- The full build exposed a [Zpb FileDesc](../../../zpb/src/ZpbReflect.hh)
  copy instantiation failure. It reproduced with the pre-migration Zf
  headers. FileDesc now declares its move operations explicitly to reflect
  its nested move-only owners. An isolated Clang Debug library build and
  `zprove` run passed all 24 ZpbReflectTest checks. The compiler, compiler
  test and interop callers passed syntax checks. Extending the change
  check to the checker sources and Zpb produced 11 alignment findings
  in unchanged declarations, eight in Zpb.hh and three in ZpbReflect.hh.
  None were in FileDesc. Left the unrelated layout unchanged.
- The build below passed after CMake refreshed the Zpb header. A
  subsequent dry run of `all` found no outstanding work. With the two
  environment variables set, all nine tests passed without skips in
  43.32 seconds. The Arrow heap log contained all 36 matrix cases.
  `git diff --check` and a separate whitespace comparison of the untracked
  ZdfArrow tree against its starting snapshot produced no diagnostics.

```sh
cmake --build build/clang-debug -j8 --target all zf-unit-tests \
  zdf-unit-tests zdf-integration-tests zdf-examples \
  zdf_arrow-unit-tests zdf_arrow-integration-tests zdf_arrow-interop-tests \
  zdf_pq-unit-tests zdf_pq-integration-tests zdf_pq-interop-tests
export ZDF_ARROW_PEER="$PWD/build/zdf_arrow-peer/zdfarrowpeer"
# Set ZDF_PQ_AAPL to the absolute path of the verified optional fixture.
ctest --test-dir build/clang-debug --no-tests=error --output-on-failure \
  -L '^(zf-unit|zdf-(unit|integration)|zdf_(arrow|pq)-(unit|integration|interop))$'
```

The final installation passed all four installed-df checks again.

## Repair verification

The [repair plan](repair.md) applies to `616dc43ed` plus the working tree
through [Zdf phase 024](../../zdf/024_logical_extent/index.md). The results above
predate the repair. Of the 18 items in the [dated drift report](2026-12-20_DRIFT_REPORT.md),
13 were verified and five were explicitly excluded or retired. The
[repair runs](#repair-runs) below cover the changes and the behavior
behind the design corrections.

| Item | Disposition and evidence |
| --- | --- |
| 1 | Import fixture covers missing file, duplicate positions, invalid mapping and invalid modes with zero submitted rows and unknown coordinates. Separate page failures distinguish group 0, row 0 and group 1, row 2. |
| 2 | [Shared offset and validity handling](../../../zdf_arrow/src/ZdfArrowIPC.hh) validates only the incoming suffix before mutation. The dictionary copies new present bytes directly into stable blocks and constructs their final spans in place. |
| 3 | The [growth fixture](../../../zdf_arrow/test/ZdfArrowDictionaryTest.cc) retained 256 versions through a reset. Label values and addresses survived byte-block and descriptor growth. It counted 256 final descriptors and 255 copies at capacity changes. |
| 4 | Out of scope. [Mapping refresh](../../../zdf_db/src/ZdfDBTable.cc#L460) takes the current column and [range conversion](../../../zdf_db/src/ZdfDBTable.cc#L488) reads its labels. The report established no interchange defect. |
| 5 | Source trace verified. See the writer result trace below. |
| 6 | The [active design](plan.md#block-save-recovery) documents the shared SaveDrain owners. The Zdf reversed completion fixture exercises the documented ordering. |
| 7 | The [import probe](../../../zdf_pq/test/ZdfPqLoadTest.cc) observed source slot, destination and mode at acquisition. Reversing the two decimal fields, swapping their modes and using defaults all passed with reopened data. Invalid mode counts and values were rejected. |
| 8 | Scope decision. Use framework named heaps and [heap telemetry](../../../zm/src/ZtcHeap.hh#L36). Final leak checks cover changed ownership paths. |
| 9 | The [export fixture](../../../zdf_pq/itest/zdfpqpersistencetest.cc) counted four stored series bound once across 32 + 32 + 1 rows. Only the exporter bound the two constants. Reopened implicit nulls, captured end, shift rejection, both budget failures and release at completion passed. |
| 10 | The [Arrow fixture](../../../zdf_arrow/test/ZdfArrowBatchTest.cc) identified the empty name, two distinct `price` columns and a unique field by ordinal in both formats. There is no IPC name resolver. Consumers see zero, two and one matches for absent, duplicate and unique names. |
| 11 | The persistence and affected unit fixtures use heap-owned batch headers and retain their backing for delivery. Memcheck covered the seed, resume and readback phases. |
| 12 | The active design links the Zdf storage contract and limits positional replay to known appends under ordered persistence. Restart and positional replay passed. Historical inserts are excluded from the replay guarantee. |
| 13 | Scope decision. Use framework allocator and [registry telemetry](../../../zm/src/ZmHash.hh#L1192). The separate measurement slice is retired. |
| 14 | The active design describes acquisition-time native selection and runtime fallback. Zdf checks passed for both paths, including one call to each getter on successful staging, conversion failure before dispatch, write order and live delivery. |
| 15 | The active design gives 32-byte general, 24-byte timestamp and float, and 16-byte direct entries. Static assertions, compression, endpoint, cold-cache and restart checks passed with unchanged layouts. |
| 16 | Out of scope. Dictionary growth and bound range reads leave Zdf temporal arithmetic and Arrow duration mapping unchanged. |
| 17 | Both writers are checked with a released layout and overwritten names and keys before delayed open acknowledgement. The fixture checks schema-only output, records from new storage and file metadata. |
| 18 | Out of scope. The repair leaves Zdf timestamp optionality and epoch handling, and Arrow timestamp mapping, unchanged. |

### Parquet writer result trace

[DFWriter](../../../zdf_db/src/ZdfDBTable.cc) latches the first failure. A block
failure uses the affected physical writer's block and clears source
attribution. Writer completion releases native mapping storage before
calling the consumer. [Import](../../../zdf_pq/src/ZdfPq.cc) passes the
submission start to `writerIssue` for attributable writer failures.
`writerIssue` preserves the event, path, frame key and block and maps a
known failed series back to its source field. It leaves row and group at
their unknown sentinels when attribution is absent. The drain path
refreshes writer progress, preserves the first issue and mirrors its
event into the completion context. Completion consumes the callback once.

The legacy null-timestamp fixture now expects one submitted row and zero
completed rows. The writer intercepts the required timestamp failure
before dispatching that source row. Only the preceding range contributes
to the submitted count. See [the fixture](../../../zdf_pq/test/ZdfPqLoadTest.cc#L226)
and [writer accounting](../../../zdf_db/src/ZdfDBTable.cc#L1509).
In the [persistence fixture](../../../zdf_pq/itest/zdfpqpersistencetest.cc),
the same failure is the first row and therefore contributes zero
submissions and zero completions.

### Repair runs

Memcheck found that the wide replay fixture held raw factory type
pointers across schema array growth. The fixture now registers each
field immediately after obtaining its type, while the pointer is valid.
The change is confined to [wide replay setup](../../../zdf_db/itest/zdfpersistencetest.cc).

The independent Arrow peer built in `build/zdf_arrow-peer` reports
Apache Arrow 23.0.1 with LZ4 Frame and Zstandard support. The pinned
AAPL fixture passed its [recorded SHA-256 check](../../zdf/006_parquet/mapping.md#the-aapl-input).
The repair builds reuse `build/clang-debug` and use separate
`build/vector-repair-asan` for Clang ASan. Both enable `Z_DF_TEST`.

- The focused Clang Debug form of `ZdfPqLoadTest` passed all 22
  top-level checks. The isolated export fixture passed 17 native, 14
  mixed, and four pinned AAPL checks against the independent peer.
- The dictionary delta check placed an invalid UTF-8 byte in a null
  slot between two present labels. The decoder omitted that byte,
  preserved the prefix and published the two other labels. Reversed
  and out-of-range offsets, invalid UTF-8 in a present label and a
  mismatched null count each failed before publication. Only the base
  contributed label bytes and descriptors on failure.
- The [final checks](#final-checks) commands above passed on the repaired
  tree using `-j 4`. Debug built `all`, the Zdf examples and the affected
  test targets. With the peer, verified AAPL fixture, `ZDF_PQ_BENCH=1`
  and `ZDF_WRITE_BENCH=1`, all nine CTest labels passed. The Arrow heap
  log recorded all 36 combinations. Running the peer wrappers directly
  also confirmed all 18 Arrow matrix checks and the native, mixed and
  AAPL Parquet round trips. The same nine labels passed in the Clang
  ASan build with leak detection and both interoperability suites.
- Installed Debug into `$PWD/build/vector-repair/sdk`. Configured
  `packaging/tests/storage` with that `CMAKE_PREFIX_PATH` and
  `Z_CONSUMER_PKG_CONFIG` set to OFF and ON in separate builds. Built
  `df` in each and ran `ctest -R '^installed-df$' --no-tests=error
  --output-on-failure` with `ZDF_LIBDIR` unset and set to the installed
  `lib` directory. All four runs passed.
- Memcheck used `--vgdb=no --track-origins=yes --error-exitcode=99
  --leak-check=full --errors-for-leak-kinds=definite,indirect,possible`.
  Dictionary growth and validity, IPC batch, conversion, cancellation,
  file metadata, both codecs, heap checks, Parquet load and persistence,
  Zdf native writes, float handling, replay and all 22 direct failure
  cases in `ZDF_TEST_DIRECT=1 ZdfOpenFailureTest` reported zero errors
  and zero definitely, indirectly or possibly lost bytes. Child tracing
  covered all seven Parquet persistence processes including AAPL.
  The Zdf persistence runs
  used `ZdfPersistenceTest --phase PHASE DATABASE` with one SQLite file
  for `replay-seed`, `replay-resume` and `replay-verify`, and another
  for `wide-seed` and `wide-replay`.
- With `--trace-children=yes`, the Arrow live subscriber initially
  reached its first poll after the five-second handshake expired during
  compilation. After the load dropped, the original executable passed
  all 13 checks with `--trace-children=yes --enable-debuginfod=no
  --read-inline-info=no`. Both processes reported zero memory errors
  and zero lost bytes. The timeout was unchanged.

The sanitizer build used the following commands with the same
`ZDF_ARROW_PEER` and `ZDF_PQ_AAPL` as Debug.

```sh
./zconfig.sh --non-interactive -D --build-dir build/vector-repair-asan \
  --components df_arrow,df_pq,db_sl --test-modules zf,zdf,zdf_arrow,zdf_pq \
  --integration-modules zdf,zdf_arrow,zdf_pq --interop-modules zdf_arrow,zdf_pq
cmake -S . -B build/vector-repair-asan -DZ_DF_TEST=ON
cmake --build build/vector-repair-asan -j 4 --target zf-unit-tests \
  zdf-unit-tests zdf-integration-tests zdf_arrow-unit-tests \
  zdf_arrow-integration-tests zdf_arrow-interop-tests \
  zdf_pq-unit-tests zdf_pq-integration-tests zdf_pq-interop-tests
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 \
  ctest --test-dir build/vector-repair-asan --no-tests=error --output-on-failure \
  -L '^(zf-unit|zdf-(unit|integration)|zdf_(arrow|pq)-(unit|integration|interop))$'
```

### Source review

Reviewed allocation, descriptor growth, lifetime through callbacks,
error exits, per-fill pins and the separation between binding and
refresh. The [checker regression](../../zverify/011_export_annotations/index.md)
showed that unexpanded component export annotations could hide entire
class bodies. Restoring the parsed body exposed six alignment issues in
`BoundRead`, now corrected. The final scan reports zero scanner errors
and no findings in the 18 selected files. It exits with status 1 for 57
findings in five dependency headers. All 57 also occur on `616dc43ed`.
The remaining 2,168 parser notices and six unresolved includes limit
coverage. Six notices on changed lines were reviewed individually.

Clang also accepted all 13 implementation and test translation units
checked with `-UZdf_TEST -fsyntax-only` using the configured Debug
compile flags. This covers the build without instrumentation. The
documentation scan passed on 13 files. Local targets and code line
bounds were checked for 75 links. `git diff --check` passed.

```sh
scripts/zverify --json --change 616dc43ed \
  zdf/src/{Zdf,ZdfRead,ZdfTest}.hh zdf/src/ZdfRead.cc \
  zdf/itest/zdfpersistencetest.cc zdf/test/Zdf{Store,WriteSeries}Test.cc \
  zdf_arrow/src/ZdfArrow{IPC.hh,Convert.cc,Dictionary.cc} \
  zdf_arrow/test/ZdfArrow{Batch,Dictionary}Test.cc \
  zdf_pq/src/ZdfPq{.cc,.hh,Write.cc} zdf_pq/test/ZdfPq{LoadTest.cc,TestData.hh} \
  zdf_pq/itest/zdfpqpersistencetest.cc
git diff --check
```
