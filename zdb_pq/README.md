# ZdbPQ: PostgreSQL backing store and native types

ZdbPQ implements a PostgreSQL backing store for [Zdb](../zdb/README.md), using
libpq asynchronously through `ZiEventLoop`. It translates reflected table/key
metadata to prepared SQL and uses binary values for runtime I/O. The separate
PostgreSQL `libz` extension supplies Z decimal, time and bitmap types.
Enable PostgreSQL support when configuring; see [dependencies](../docs/DEPENDENCIES.md).

## Store integration

Load `libZdbPQ` through Zdb's store-module configuration and provide a libpq
connection string for the intended database. Define the application's tables
and keys through Zdb metadata before startup; use Zdb's CRUD, select and saga
APIs rather than operating directly on backend connection state. Keep the
multiplexer/event loop and store alive through asynchronous writes and shutdown.

[ZdbPQ.hh](src/ZdbPQ.hh) documents the C++/wire/PostgreSQL type mapping and
store implementation. The SQL builder supports composite keys and mixed-order
continuations; the benchmark below shows generated queries and database plans.
[Zdb's lifecycle guide](../zdb/README.md#lifecycle-init-start-stop-final) describes
application activation, quiescence and finalization.

## PostgreSQL type extension

Initialize the pinned integer extension before building the server extensions
from a Git checkout:

```sh
git submodule update --init zdb_pq/ext/pguint128
```

For CMake, select the client component and enable the server extension build.
Use `-DZ_PG_CONFIG=/path/to/pg_config` to select a particular target server
installation. The server install paths come from that installation. Stage
them with `DESTDIR` and the dedicated install component.

```sh
cmake --preset gcc-release -DZ_COMPONENTS=db_pq -DZ_PGXS_EXTENSIONS=ON
cmake --build --preset gcc-release --target zdb-pgxs -j8
DESTDIR="$PWD/pgxs-stage" cmake --install "../${PWD##*/}-build/gcc-release" --component zdb-pgxs
```

After deploying the staged extensions to the test server, use the
`zdb-pgxs-installcheck` target to run both PGXS regression suites. The
server needs access to the matching `libZu`. Enable both extensions in each
database as described below.

For release verification, build `zdb-pgxs` and `zdb_pq-integration-tests` in a
tree configured with `-DZ_INTEGRATION_MODULES=zdb_pq`. Run
`packaging/verify-pgxs BUILD_DIRECTORY` as a regular user. It stages both
extensions and `libZu`, copies the configured PostgreSQL installation into a
scratch directory, and starts a server with a private Unix socket. It then
runs both PGXS regression suites and the ZdbPQ integration tests with the
staged extensions installed. The verifier removes its scratch directory on
success and retains it on failure.

## Test database setup

For Postgres testing:
1. Postgres uses path to control which installation is used
2. Ensure that the correct `pg_config` is found first in the path
  - e.g. `~/postgres/bin` if debugging locally
3. Ensure `pg_config --bindir` is correct
4. Ensure postgres is running: `pg_ctl -D [datadir] start`
5. Check databases: `psql 'host=/tmp dbname=postgres'`: `\l`
  - `CREATE DATABASE test;` to create a new test database
6. Ensure `pguint128`, `libz` extensions and their dependencies are installed:
  - `uint.so` and `libz.so` should exist in `pg_config --pkglibdir`; the server must be able to load `libZu.so`
  - Otherwise stage and deploy them using the `zdb-pgxs` commands above.
7. Ensure extensions are enabled in the test database:
  - `psql 'host=/tmp dbname=test'`:
    ```
    CREATE EXTENSION uint;
    CREATE EXTENSION libz;
    ```
    - Check enabled extensions with `\dx`
8. Run the integration suite below with `ZDB_CONNECT='host=/tmp dbname=test'`.

## Continuation benchmark

`zdbpqbench` prints the generated mixed-direction continuation
SQL and its size for two, four, and eight fields. With a libpq connection
string it also creates and analyzes a disposable temporary 100,000-row table,
then prints `EXPLAIN (ANALYZE, BUFFERS)` for the eight-field continuation:

```sh
./zconfig.sh --components db_pq --benchmark-modules zdb_pq
cmake --build --preset gcc-release --target zdb_pq-benchmark
"../${PWD##*/}-build/gcc-release/bin/zdbpqbench" 'host=/tmp dbname=test'
```

The PostgreSQL fixture is session-local and disappears when the benchmark
exits. Run it against a disposable development server; it is intentionally
not part of `make test` and has no timing threshold.

## Integration tests

Use a disposable database: these tests create tables and modify fixture rows.
From the repository root, after deploying the extensions to the test server:

```sh
./zconfig.sh --components db_pq --integration-modules zdb_pq
ZDB_CONNECT='host=/tmp dbname=test' make -C zdb_pq/itest test
```

`itest/zdbsagatest` uses four DB shards on distinct scheduler threads. The
main saga row uses shard 2; mutations target shards 0 and 1 across two tables.
Shard 3 is unused; the DB topology requires a power-of-two shard count.
`itest/zdbpqtest` uses the same four-shard count so both programs can share
`ZDB_CONNECT` without conflicting with the persisted DB metadata.
Use a fresh test database when changing the persisted shard topology. The
`pqSaga1` definition inserts and updates `pq_saga_order`, then deletes from
`pq_saga_item`. It tests live completion and recovery of an intentionally
interrupted saga after closing and reopening the PostgreSQL connection. Replay
must skip the already-journaled insert/update, preserve the incremented quantity
without applying it twice, finish the delete, and clean the saga rows.
The reconnect case flushes queued writes before reconnecting. A separate
child-process case confirms the update through a backend SELECT, then calls
`_Exit` without DB stop/final or object destruction. The parent waits for that
specific exit and verifies recovery using fresh DB state. This covers abrupt
process loss at a known durable cut, not termination between backend writes.
Two further children throw or return without committing inside an update
callback after its step intent. The parent requires process termination via
`abort`, then starts a healthy saga instance to recover any surviving journal
rows and verify normal execution. The aborting POSIX children disable core
dumps before starting worker threads.

The batch fixture also submits sagas with a persisted zero `ZuTime` deadline
and interrupts them before and after each step intent. Initial execution is
unaffected; after each drained reconnect, recovery compensates the applied
prefix instead of replaying forward, then removes the saga journal rows.

The same binary opens `saga_ns` in both `public` and `zdb`, checking independent
CRUD and sequence histories, then closes and reopens both handles on the same
connection. After deleting the rows it recreates the store and checks that
independent MRD entries restore both sequence histories without cached state.
These are disposable fixture tables as well.
It repeats these checks with `saga_ns` padded with `n` to the maximum logical
table-ID length, exercising the namespace marker and SQL suffix budget.

The integration target runs these programs serially because they share the
configured database and its schema bootstrap.

Build `zdb_pq-integration-tests` and run the `zdb_pq-integration` CTest label.
CTest supplies the built PostgreSQL plugin. Set `ZDB_CONNECT` to exercise the
database fixtures. For a direct memory check, use the same database connection
and supply the plugin path yourself.

```sh
ZDB_MODULE=/path/to/libZdbPQ.so ZDB_CONNECT='host=/tmp dbname=test' \
  valgrind --error-exitcode=99 --leak-check=full "$ZBUILD/bin/zdbpqsagatest"
```
