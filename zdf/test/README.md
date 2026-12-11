# Zdf tests

Run the registered programs with the default in-memory backend.

```sh
make -C zdf test
```

| Program | Overhaul checks |
| --- | --- |
| `ZdfSeriesTest` | `seriesBusy`, `writerLoadFailure`, `boundedRead`, `followHandoff`, `followControl`, `coldLoadCancel`, `coldLoadFailure` |
| `ZdfTest` | `frameBusyPrefix`, `projectionBounds`, `projectionRetention`, `rowNotify`, `rowNotifyReentrant`, `rowNotifyStopped`, `standaloneNotify`, failed row append |
| `ZdfFloatTest` | `matchedProjection` and continuation |
| `ZdfStoreTest` | `historicalEpoch`, `epochOnReopen`, `concurrentEpoch`, `timeFloor`, `sourceTimestamps` |

To exercise persistent storage, build with both `df` and `db_sl` enabled.
Use a disposable database per test program and invoke each program a second
time on its original database to exercise reopen.

```sh
(
  set -e
  build_dir="$PWD/build/clang-debug"
  cmake --build "$build_dir" --target zdf-unit-tests ZdbSL
  fixture=$(mktemp -d)
  export ZDB_MODULE="$build_dir/zdb_sl/src/libZdbSL-0.1.0.so"
  for program in ZdfSeriesTest ZdfTest ZdfFloatTest; do
    export ZDB_CONNECT="$fixture/$program.sqlite"
    "$build_dir/bin/$program"
    "$build_dir/bin/$program"
  done
  export ZDB_CONNECT="$fixture/ZdfStoreTest.sqlite"
  ZDF_TEST_PERSISTENCE=seed "$build_dir/bin/ZdfStoreTest" -q
  ZDF_TEST_PERSISTENCE=reopen "$build_dir/bin/ZdfStoreTest" -q
)
```

The series test injects cold lookup failures and exercises cancellation with a
controllable memory-store fixture. The persistent run uses the storage
backend's ordinary lookup path.

See [ZdbSL](../../zdb_sl/README.md) for the SQLite backend.
