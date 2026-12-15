# Zdf tests

Run the registered unit tests with the in-memory backend.

```sh
make -C zdf test
```

| Program | Coverage |
| --- | --- |
| `ZdfStoreTest` | Catalog opens across two shards, native and runtime row bindings, timestamp providers, epoch defaults, version rules, and getter-only fields |
| `ZdfOpenFailureTest` | Startup scan, catalog lookup, and block-index failures across backing, database and shard workers |
| `ZdfSeriesTest` | Direct series reads and searches, writer contention, cold block failures, and reader cancellation |
| `ZdfTest` | Frame writer contention, projection bounds and retention, direct writer notifications, reentrant appends, and repair |
| `ZdfFloatTest` | Mixed fixed-point and floating-point projections, indexed continuations, and native and runtime subscribers |

`ZdfOpenFailureTest` injects scan errors after one startup ID or block
index row. It also fails a catalog lookup and covers an ordinary missing
key. Each failure reaches the application's down callback before the
open completes. The tests verify that failed opens preserve storage and
that shutdown drains the remaining work.

Run the registered integration tests with the SQLite backend enabled.

```sh
cmake --build build/clang-debug --target ZdfPersistenceTest ZdbSL
ctest --test-dir build/clang-debug -L '^zdf-integration$' --output-on-failure
```

The integration driver creates a disposable database per scenario. It runs
each phase in a fresh process and reuses the database within that scenario.
The TAP harness supplies the SQLite backend through `ZDB_MODULE`.
The driver passes the database path to each worker. Key-only opens recover the saved
catalog, row layout, and column starts. Upgrade scenarios confirm the new
schema is durable even when the upgrading process appends no rows.

See [ZdbSL](../../zdb_sl/README.md) for backend configuration.

The catalog size boundary can be checked separately. This phase encodes
more than 100 MiB of JSON and requires a fresh database.

```sh
build_dir="$PWD/build/clang-debug"
fixture=$(mktemp -d)
ZDB_MODULE="$build_dir/zdb_sl/src/libZdbSL-0.1.0.so" \
  "$build_dir/bin/ZdfPersistenceTest" --phase oversized "$fixture/size.sqlite"
```
