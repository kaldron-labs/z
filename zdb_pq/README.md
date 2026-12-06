# ZdbPQ: PostgreSQL backing store and native types

ZdbPQ implements a PostgreSQL backing store for [Zdb](../zdb/README.md), using
libpq asynchronously through `ZiEventLoop`. It translates reflected table/key
metadata to prepared SQL and uses binary values for runtime I/O. The separate
PostgreSQL `zof` extension supplies Z decimal, time and bitmap types.
Enable PostgreSQL support when configuring; see [dependencies](../docs/dependencies.md).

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

The `zof` extension exposes three Z types to SQL. All three support B-tree
and hash indexes.

| SQL type | Representation and operations |
| --- | --- |
| [`zdecimal`](ext/zof/zdecimal.sql) | Fixed-point decimal with 18 integer and 18 fractional digits. Supports arithmetic, numeric casts, and `min`, `max`, `sum`, and `avg`. |
| [`ztime`](ext/zof/ztime.sql) | Time with nanosecond precision. Subtract two times to get elapsed seconds as `zdecimal`, or add decimal seconds to a time. |
| [`zbitmap`](ext/zof/zbitmap.sql) | Variable-length bitmap. Accepts comma-separated bit numbers and ranges such as `1,3-5`. Supports membership tests, range updates, and bitwise operations. |

### Build and install

Build on native Linux with the target PostgreSQL server's development headers,
PGXS, GNU Make, and Python 3. From the repository root, initialize the pinned
`pguint128` submodule and enable the server extensions explicitly. Set
`Z_PG_CONFIG` to the target installation's `pg_config` if several versions
are installed.

```sh
git submodule update --init zdb_pq/ext/pguint128
cmake --preset gcc-release -DZ_COMPONENTS=db_pq -DZ_PGXS_EXTENSIONS=ON \
  -DZ_PG_CONFIG:FILEPATH="$(command -v pg_config)"
cmake --build --preset gcc-release --target zdb-pgxs
DESTDIR="$PWD/pgxs-stage" cmake --install build/gcc-release --component zdb-pgxs
```

Deploy the files under `pgxs-stage` to their corresponding paths on the
server. Both shared modules (`uint.so` and `zof.so`) go in the directory
reported by `pg_config --pkglibdir`. Their control files and versioned SQL
scripts go in the `extension` subdirectory of `pg_config --sharedir`. The
server's dynamic loader must also be able to find the matching `libZu`.

## Test database setup

Connect to a fresh database as a PostgreSQL superuser. Enable `uint` first
because the bitmap functions in `zof` use its `uint4` type. Repeat this step
for each database used by ZdbPQ.

```sql
CREATE EXTENSION uint;
CREATE EXTENSION zof;
```

In `psql`, use `\dx zof` to check the installed version. These queries
exercise one operation from each type.

```sql
SELECT '1.25'::zdecimal + '0.50'::zdecimal;  -- 1.75
SELECT '1970/01/01 00:00:00.000000001'::ztime
     - '1970/01/01 00:00:00'::ztime;         -- 0.000000001 seconds
SELECT zbitmap_get('1,3-5'::zbitmap, '4'::uint4);  -- true
```

Earlier releases registered these same SQL types under the extension name
`libz`. Existing databases retain that registration after a server file
update. The repository provides no in-place extension rename script. Keep the
old server files available to those databases until their data has been
migrated. Dropping `libz` with `CASCADE` can remove columns that use its types.

Version 1 of the `zof` extension stores `ztime` as two signed 64-bit integers.
Its PostgreSQL binary format is 16 bytes in network byte order. Before replacing
a version 0 installation, take a logical dump with the old extension and its
matching `libZu`. Restore that dump into a fresh database with version 1.
Text-format COPY carries the timestamp across the change. Version 0 binary
COPY files and physical rows use the old nanosecond representation.

### Verify the staged installation

To test the staged files on a private server, configure the build above with
`-DZ_INTEGRATION_MODULES=zdb_pq` as well. Then run the verifier as a regular
user from the repository root.

```sh
cmake --build --preset gcc-release --target zdb-pgxs zdb_pq-integration-tests
packaging/verify-pgxs build/gcc-release
```

The verifier stages both extensions and `libZu`, starts a temporary server,
and runs both PGXS regression suites and the ZdbPQ integration tests. To run
just the PGXS suites against a running test server where the extensions have
already been deployed, build the `zdb-pgxs-installcheck` target with the
usual libpq connection settings.

## Continuation benchmark

`zdbpqbench` prints the generated mixed-direction continuation
SQL and its size for two, four, and eight fields. With a libpq connection
string it also creates and analyzes a disposable temporary 100,000-row table,
then prints `EXPLAIN (ANALYZE, BUFFERS)` for the eight-field continuation:

```sh
./zconfig.sh --components db_pq --benchmark-modules zdb_pq
cmake --build --preset gcc-release --target zdb_pq-benchmark
"build/gcc-release/bin/zdbpqbench" 'host=/tmp dbname=test'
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
