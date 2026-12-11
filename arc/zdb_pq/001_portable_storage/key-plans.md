# Portable and native key plans

Both runs used the same local PostgreSQL 16.11 server and 100,000-row data set.
The databases were separate. The native database had `uint` and `zof` enabled.
The portable database had neither extension. The server used 8,192-byte
blocks, 128 MB shared buffers, 8 MB temporary buffers, and a random page cost
of 4. The fixture used temporary tables and ran `VACUUM ANALYZE` before
collecting sizes and `EXPLAIN (ANALYZE, BUFFERS)`. [SQL fixture](key-plans.sql)

Run from this phase directory with connection strings for the two databases.

```sh
psql "$ZDB_PORTABLE_CONNECT" -X --set=ON_ERROR_STOP=1 --set=portable=on --file=key-plans.sql
psql "$ZDB_NATIVE_CONNECT" -X --set=ON_ERROR_STOP=1 --set=portable=off --file=key-plans.sql
```

| Mode | Heap bytes | Recovery index bytes | Continuation index bytes | Continuation execution | Recovery execution |
| --- | ---: | ---: | ---: | ---: | ---: |
| Portable | 11,223,040 | 3,194,880 | 7,438,336 | 0.224 ms | 0.032 ms |
| Native | 11,223,040 | 3,194,880 | 7,143,424 | 0.202 ms | 0.034 ms |

Execution times are single-run observations for this fixture. Both modes used
an index-only scan on `(grp, vec DESC, id)` for the mixed-direction continuation.
The index condition matched `grp`. A filter on the raw vector and ID columns
removed 467 rows. The executor returned 25 rows with zero heap fetches in
each mode. The ordered IDs were identical.

Both recovery plans used a backward scan on the `(_shard, _un)` primary key.
The index condition matched shard 2. Each scan returned one row at the
limit with ID 99994, the last live row in that shard.
