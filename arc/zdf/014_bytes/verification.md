# Phase 014 verification

The [starting revision](baseline-revision.txt) is the base for the
change-scoped checks. The [baseline verifier report](baseline-zverify.json)
records six field-order findings in `DataFrame::Mapping` and four header
guard and identifier findings in the vendored Parquet Snappy header.

| Check | Result |
| --- | --- |
| Symbol opener rename | Clang Debug Zdf unit and integration suites passed before the direct-series changes. |
| Direct Text and Bytes | Clang Debug Zdf unit and integration suites passed, including fresh SQLite workers for mixed policies, missing and wrong-kind plugins, reads beyond 512 retained headers, and an injected compression failure before an offline insertion. |
| Dataframes and Parquet | Zdf and ZdfPq unit and integration suites passed. Dataframe SQLite tests verified starts and aligned values after offline insertion and reopening. |
| Examples | `zdfread`, `zdffollow`, `zdfprojection`, and both documented `zdfimport` invocations matched the expected output. |
| Installed SDK | `installed-df` passed using CMake package discovery and pkg-config. Both runs exercised raw operation and were repeated with the three installed plugins. The loader resolved Zdf, Zcomp and Zdb from the staged prefix. |
| Memcheck | `ZdfSeriesTest`, `ZdfTest`, `ZdfFloatTest`, and `ZdfOpenFailureTest` each reported zero errors and zero definitely, indirectly, or possibly lost bytes. |
| Dependencies | Zcomp unit, integration and interoperability suites passed. Focused Clang compilation passed for the audited Zdb and SQLite source changes. |
| Const array shadows | An isolated Clang Debug `ZtArrayTest` passed all 168 assertions, including the new shadow move and `own()` tests. |

Full and change-scoped `zverify` reports contain zero findings and zero
verifier errors. The report still contains parser recovery and unresolved
include diagnostics in dependent headers. The Clang builds cover the
affected Zdf and ZdfPq translation units. The [dependency audit](dependency-audit.md)
records the checker repairs and the additional scope validated in Zcomp,
Zdb and ZdbSL. No active source or guide uses the old symbol opener.
`git diff --check` passed.

The [storage results](storage.md) report used payload separately from serialized
records and SQLite file growth. Both direct representations preserved
mixed-policy history without consulting skipped codecs. Text and binary frames
use raw blocks, and only keyed text uses dictionary entries.

## Reproduction

From an existing Clang Debug checkout with the relevant suites selected:

```sh
cmake --build build/clang-debug --target zdf-unit-tests zdf-integration-tests \
  zdf-examples zdf_pq-unit-tests zdf_pq-integration-tests
ctest --test-dir build/clang-debug --output-on-failure \
  -L '^z(df|df_pq)-(unit|integration)$'
ctest --test-dir build/clang-debug --output-on-failure \
  -L '^zcomp-(unit|integration|interop)$'
scripts/zverify --json zdf zdf_pq zcomp zdb zdb_sl \
  zt/src/ZtArray.hh zt/test/ZtArrayTest.cc packaging/tests/storage/df.cc \
  cmake/ZComponents.cmake docs/framework.md docs/z_stl_boost_folly_bde_rust.md
git diff --check
```

The [example guide](../../../zdf_db/example/README.md) gives the output
fixtures. The [Zdf test guide](../../../zdf/test/README.md) describes the
plugin directory, storage measurements and installed consumer commands.
