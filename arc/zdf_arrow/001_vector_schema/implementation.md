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

[ZfArray.hh](../../../zf/src/ZfArray.hh) separates capacity from
published length. The owner backs the physical span. For descriptors
the caller can copy the referenced bytes into tagged storage using
`retain`. The Boolean vector code follows the existing codes and
retains the nullable byte representation.

The [Arrow frame fixture](../../../zdf_arrow/test/ZdfArrowFrameTest.cc)
is registered in the generated `zdf_arrow-unit-tests` manifest.
The [writer fixture](../../../zdf/test/ZdfWriteSeriesTest.cc) supplies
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
