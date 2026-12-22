# TimescaleDB

For an existing PostgreSQL analytics client, start with a read-only foreign table and a prepared UTC bucket query if the deployment accepts a PostgreSQL frontend. A customer requiring a standalone endpoint or transactional SQL ingestion changes the first milestone. [Hypertables](https://docs.timescale.com/use-timescale/latest/hypertables/) · [PostgreSQL protocol flow](https://www.postgresql.org/docs/current/protocol-flow.html)

## Delivery milestones

1. Capture driver startup, parameter types and the first prepared query. For the hosted route, build a foreign scan over a pinned visible ZdfDB range, map NULLs and timestamp precision, and supply the selected time_bucket overload. Compare OIDs and results through the unchanged driver.
2. Load hypertable history from a consistent logical COPY snapshot, preserving source time. Reconcile counts and bucket aggregates, including a late row in an earlier bucket. Qualify concurrent reads and cancellation.
3. For SQL producers, coordinate COPY/INSERT publication with PostgreSQL commit and rollback. Verify two-session visibility and any required LISTEN/NOTIFY delivery. For a standalone deployment, schedule PGWire startup, extended queries and SQL execution before the first driver milestone. Scope hypertable DDL and continuous aggregates from the application transcript.

## Customer interfaces and migration

- **Feed.** Drivers use SQL inserts and PostgreSQL's COPY protocol. For `COPY FROM STDIN`, the SQL command opens a transfer and the client sends a sequence of data messages. The replacement must match the chosen text or binary format and transaction outcome. [PostgreSQL protocol flow](https://www.postgresql.org/docs/current/protocol-flow.html)
- **Query.** Clients pull SQL results over simple or extended PGWire. A customer can also subscribe with `LISTEN` and receive asynchronous `NOTIFY` channel payloads. This push contract delivers application-defined notifications to connected listeners after commit. Test delivery across commit and rollback. An application that publishes row changes via a trigger also depends on that trigger. [PostgreSQL LISTEN](https://www.postgresql.org/docs/current/sql-listen.html) · [PostgreSQL NOTIFY](https://www.postgresql.org/docs/current/sql-notify.html)
- **Migration.** Inventory schema, hypertables, functions and policies from a logical dump. Export logical rows with `COPY (SELECT … FROM hypertable) TO STDOUT`, import with typed column mappings, and rebuild supported constraints and continuous aggregates. Compare row counts and time-bucket results against a consistent source snapshot. A PostgreSQL dump restored into another TimescaleDB instance and a converter loading Zdf are different migration paths. [Timescale logical backup guidance](https://www.tigerdata.com/docs/deploy/self-hosted/backup-and-restore/logical-backup)

## Smallest useful workload

Use a fixed table with `ts timestamptz`, `device_id integer` and `value double precision`. Append rows with locally assigned primary write time, retain the supplied `ts`, and have an unchanged PostgreSQL driver run the following prepared query. Restrict the initial contract to fixed UTC buckets and a single device. A client that runs migrations or creates its own hypertables needs a larger contract from its first connection. [Time bucket arguments and alignment](https://docs.timescale.com/api/latest/hyperfunctions/time_bucket/)

```sql
SELECT time_bucket(INTERVAL '5 minutes', ts) AS bucket, avg(value)
FROM readings
WHERE device_id = $1 AND ts >= $2 AND ts < $3
GROUP BY bucket ORDER BY bucket;
```

| Route | Z reuse and work required | What a client could rely on |
| --- | --- | --- |
| Standalone Z server | Ztcp/Ztls can carry the bytes. Implement startup/authentication, session parameters, simple and extended query state, type OIDs and codecs, row descriptions, completion/error framing, and SQL execution. Add COPY if the writer uses it. | A particular driver's insert and prepared query after its actual startup and metadata requests pass. Even this narrow workflow is substantial. |
| PostgreSQL-hosted reader | Write a foreign data wrapper that exposes Zdf columns to PostgreSQL, with a service boundary or bridge to Zdf's asynchronous shard-owned scans. Map timestamp, NULL and numeric types, range limits, cancellation and cursor lifetime. PostgreSQL supplies the protocol, planner and ordinary aggregation. Supply the supported `time_bucket` overload or explicitly depend on the extension that supplies it. | An existing read-only application can query a predeclared foreign table loaded via Z. If that application must ingest through SQL, implement the write path and transaction semantics before making the claim. |

ZdbPQ connects out through libpq to store Zdb metadata, journal entries and compressed column blocks. The portable build for a fresh database uses built-in PostgreSQL types and offers optional scalar display functions. The default build uses PostgreSQL extensions. Neither storage layout exposes a hypertable scan. For the hosted route, implement an FDW that requests projected logical batches from ZdfDB with a stable visible end. For a standalone route, implement the inbound driver protocol. Run the recovery fixture against the intended backend, including failure with earlier statements still in flight. [ZdbPQ storage and pipeline behavior](../../../zdb_pq/README.md) · [PostgreSQL FDW interface](https://www.postgresql.org/docs/current/fdwhandler.html) · [Native range reads](../../../zdf_db/README.md#native-range-reads)

## Where compatibility becomes a database project

Hypertable creation and introspection, chunk routing, indexes and constraints, late inserts and updates, and continuous aggregate refreshes are observable through SQL. Time buckets also have origin, month and timezone semantics, including DST boundaries. The adapter can project `ts` and `value` by row offset and let PostgreSQL filter and group on the supplied `ts`. A late insert can therefore contribute to an earlier UTC bucket. Zdf projections and rolling accumulators help with scans and aggregates. They supply neither the PostgreSQL type system nor invalidation and refresh of previously materialized buckets. A foreign table also needs a consistent visible row range per scan. Adding writable transactions requires coordinating Zdf's sequential column writes with PostgreSQL commit, rollback and concurrent readers. [Continuous aggregates](https://docs.timescale.com/use-timescale/latest/continuous-aggregates/about-continuous-aggregates/) · [Time bucket](https://docs.timescale.com/api/latest/hyperfunctions/time_bucket/) · [Zdf write semantics](../../../zdf_db/README.md#writing-rows)

## Client acceptance checks

Replay the same parameterized driver query against a pinned PostgreSQL/TimescaleDB pair and the candidate. Compare column names, OIDs, text and binary timestamp decoding, NULL handling, empty buckets and rows exactly on a boundary. Reopen the Zdf data and repeat. For a standalone write/read claim, add `BEGIN`, `INSERT`, visibility from a second connection, `ROLLBACK`, then a committed write and reconnect. For an application that bootstraps itself, replay its actual extension, catalog and hypertable DDL before measuring query coverage. Choose the hosted adapter only if a PostgreSQL dependency and externally loaded, read-only tables meet the deployment goal. [PostgreSQL protocol flow](https://www.postgresql.org/docs/current/protocol-flow.html) · [Comparison](research.md)
