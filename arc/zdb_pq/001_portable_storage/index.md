# Extension-free PostgreSQL storage evaluation

[Implementation plan](plan.md)

A build-time storage mode is feasible. Add the CMake option `Z_DB_PQ_USE_PGXS`,
defaulting to `ON` for the existing extension-backed storage. Set
`-DZ_DB_PQ_USE_PGXS=OFF` for portable storage. Expose the choice to C++ as
`0` or `1` so the extension-backed path uses `#if ZdbPQ_USE_PGXS`.
The [library header](../../../zdb_pq/src/ZdbPQLib.hh) defaults the macro to
`1` when the build leaves it undefined. The portable build
uses ordinary PostgreSQL columns, B-tree indexes, and binary libpq I/O, with
schema-qualified SQL functions for inspection. `Z_PGXS_EXTENSIONS` currently
controls local server-extension build and packaging. Keep it independent of the
client's storage choice. Both client builds still require libpq 16 or later.
[Client build](../../../zdb_pq/src/CMakeLists.txt) ·
[PGXS build](../../../zdb_pq/ext/CMakeLists.txt)

The native build requires server-side C modules for the SQL extensions `uint`
and `zof`. AWS publishes the Aurora PostgreSQL extension set, which omits both
modules. The portable design requires ordinary database DDL privileges and can
ship inspection functions as a SQL script executed by the schema owner.
[Native deployment](../../../zdb_pq/README.md#postgresql-type-extension) ·
[Aurora extension list](https://docs.aws.amazon.com/AmazonRDS/latest/AuroraPostgreSQLReleaseNotes/AuroraPostgreSQL.Extensions.html)

## Representation and ordering

Preserve equality and ordering as seen by the current PostgreSQL backend.
PostgreSQL's default `bytea` B-tree comparison compares the common prefix
bytewise, then the lengths. For a fixed-width signed word, flipping the top
bit of its two's-complement representation gives an unsigned monotonic mapping.
[PostgreSQL comparator](https://doxygen.postgresql.org/bytea_8c.html) ·
[SQLite scalar codecs](../../../zdb_sl/src/ZdbSLCodec.cc)

| Logical type | Proposed PostgreSQL storage |
| --- | --- |
| Signed 8- and 128-bit integers | 1- or 16-byte `bytea` with the sign bit flipped, most significant byte first |
| Unsigned 8-, 16-, 32-, 64-, and 128-bit integers | 1-, 2-, 4-, 8-, or 16-byte big-endian `bytea` |
| Fixed and Decimal | 16-byte `bytea` with the signed coefficient biased as above and a common scale of 10¹⁸. Preserve the existing Fixed-to-Decimal conversion and Decimal sentinel representation. SQLite's Fixed null encoding differs and would require an explicit change in semantics. |
| Time and DateTime | 16-byte `bytea` holding two independently biased signed 64-bit words, seconds followed by nanoseconds. Preserve PQ's DateTime conversion through `as_time()`; SQLite uses a separate Julian-day layout. |
| Bitmap | `bytea` holding the existing sequence of unsigned big-endian 64-bit words in word order. Derive the word count from the byte length and preserve trailing zero words. The extension compares words first and length after an equal prefix. |
| Vectors of replaced types | PostgreSQL `bytea[]` with the corresponding element encoding. Keep the current array framing, one-dimensional, lower bound 1, and no SQL null elements. Accept PostgreSQL's zero-dimensional empty result. |
| Existing built-in types and their vectors | Retain the current types, including `float8`, `inet`, and arrays of text and raw bytes. |

PostgreSQL arrays compare by the first differing element, followed by
dimensional information. SQLite vectors put the count before the data, so
copying their format would compare length before the first element. Bitmap
also needs a count-free representation to preserve the native comparator.
Reuse the endian and sign-bit operations without linking the PostgreSQL
client against SQLite.
[Current PQ mappings](../../../zdb_pq/src/ZdbPQ.hh#L56) ·
[Bitmap comparison](../../../zu/src/ZuBitmap.hh#L358) ·
[PostgreSQL arrays](https://www.postgresql.org/docs/17/functions-array.html)

## Client and schema changes

1. Resolve built-in OIDs in `pg_catalog` for the portable build. Consolidate
   the logical-to-physical mapping for column DDL, prepared parameters and
   casts, and array element OIDs. Several logical types will share the same
   `bytea` or `bytea[]` OID. Continue to select codecs from reflected logical
   types and distinguish catalog names such as `_bytea` from SQL type syntax.
   [Type lookup](../../../zdb_pq/src/ZdbPQ.cc#L29) ·
   [Startup OID resolution](../../../zdb_pq/src/ZdbPQ.cc#L633)
2. Apply the storage mapping to `zdb.meta`, `zdb.mrd`, the reserved row
   columns, and the corresponding inserts, updates, and recovery predicates.
   Keep the version column and its insert parameter signed `int8`. The
   current insert spells its fourth cast `uint8` while declaring an `Int64`
   parameter. Use native `bigint` for `LIMIT` and `COUNT(*)`, and keep
   catalog OIDs and size results on their native wire formats. Recover the
   highest live UN with `WHERE "_shard" = $1 ORDER BY "_un" DESC LIMIT 1` and
   merge it with MRD as today. This uses the existing composite primary key
   and works on PostgreSQL 16 and 17, whose catalogs lack `max(bytea)`. It
   also keeps rows from other shards with the same UN out of the recovery
   result.
   [Startup metadata](../../../zdb_pq/src/ZdbPQ.cc#L736) ·
   [Select preparation](../../../zdb_pq/src/ZdbPQ.cc#L1773) ·
   [Insert preparation](../../../zdb_pq/src/ZdbPQ.cc#L1938) ·
   [Recovery](../../../zdb_pq/src/ZdbPQ.cc#L2133) ·
   [PostgreSQL 17 aggregate catalog](https://raw.githubusercontent.com/postgres/postgres/REL_17_STABLE/src/include/catalog/pg_aggregate.dat)
3. Apply the codec on both sides of binary libpq I/O for scalars, array
   elements, and bitmaps. Reuse current sizing and scratch buffers. Validate
   fixed widths, bitmap word alignment, and array shape and bounds before
   decoding a result, including the 12-byte empty array header. Keep SQL
   predicates, key directions, and continuation generation on the physical
   columns so the existing indexes can satisfy them.
   [Binary value loading](../../../zdb_pq/src/ZdbPQ.hh#L500) ·
   [Tuple conversion](../../../zdb_pq/src/ZdbPQ.hh#L1393)
4. Target fresh databases for the portable build. Record an encoding version
   in its metadata and reject an incompatible database at startup. Verify
   the metadata and MRD layouts because `CREATE TABLE IF NOT EXISTS` does not
   check an existing definition. The native build can keep its current
   metadata format.
   [Metadata and MRD initialization](../../../zdb_pq/src/ZdbPQ.cc#L736) ·
   [Existing table validation](../../../zdb_pq/src/ZdbPQ.cc#L1382)

## SQL inspection

Provide a versioned SQL script for explicit calls such as
`zdb.uint128_text(value)`, `zdb.decimal_text(value)`, and
`zdb.time_text(value)`. Decode bytes with built-in `get_byte` and exact
`numeric` arithmetic, including all 39 digits of UInt128. For decimals,
multiply by an exact `10⁻¹⁸` numeric factor or format the integer digits
directly. Recognize the Decimal sentinel before scaling and print `NaN`.
Decode time components separately to retain nanoseconds. An ISO renderer
can format whole seconds in a supported calendar range and append the
nine-digit fraction, with an exact seconds/nanoseconds representation for
values outside the formatter's range or with noncanonical components.
Bitmap display can enumerate set bits in word order, with range
coalescing if matching the native display is required. Arrays can reuse
the element printers via `unnest ... WITH ORDINALITY`.
[Binary string functions](https://www.postgresql.org/docs/17/functions-binarystring.html) ·
[SQLite inspection](../../../zdb_sl/src/ZdbSLInspect.cc)

These functions belong in inspection projections or views. The client
does not need them for writes, reads, startup, or indexing. SQL arithmetic
operators, casts, aggregates, and automatic textual I/O supplied by the
extensions remain features of the native build. Portable columns have
PostgreSQL varlena overhead compared with small fixed-width native types,
so measure table and index size, continuation plans, and latency in both builds.

## Verification

A scratch PostgreSQL 18.6 cluster with neither custom extension passed 13 SQL
assertions under a schema-owning role. The checks covered unsigned values across
the sign boundary, signed bias, time and bitmap comparisons, first-difference
and prefix array comparisons, empty and populated array wire framing, exact
UInt128 and fixed decimal display, zero limit, count type, and shard-specific
recovery with duplicate UNs across shards. With sequential scans disabled for
the small fixture, `EXPLAIN` showed an index-only continuation scan and a
backward primary-key recovery scan. These were SQL probes of the proposed
representation.

Implementation acceptance should exercise both builds against separate databases,
including one without the extensions. Compare full-range round trips, equality,
and ascending and descending index order across all changed types, including
sentinels, arrays, bitmaps, and mixed key continuations. Exercise saga and MRD
recovery across restart and format mismatch rejection. Run the native
regression suite and qualify the portable driver and SQL package on local
PostgreSQL. Aurora interoperability is an optional run of the portable
fixtures in `zdb_pq/itest` when an Aurora test database is available.
[PostgreSQL integration tests](../../../zdb_pq/README.md#integration-tests)

## Implementation verification

The local acceptance runs used separate disposable databases on PostgreSQL
16.11. The portable database had only the default `plpgsql` extension. The
native database had `uint` and `zof`. The fixtures exercised signed and
unsigned keys, scalar and vector round trips, zero limit, signed versions,
mixed-direction continuation boundaries, and recovery of live and deleted
rows across shards. The portable fixture checked that incompatible metadata
and MRD definitions were rejected with application and recovery rows intact.
A separate bootstrap check reopened valid version 1 metadata and created the
missing MRD table.

Both Debug trees passed the `zdb_pq-unit` and `zdb_pq-integration`
CTest suites with live connections. The storage and codec changes shared
this build and verification gate. The staged PGXS verifier passed all
six `uint` and five `zof` regressions and ran the native integration suite.
The verifier uses the build root to discover the CTest suite. The dependent
`zdb-examples` build passed. Both portable suites also passed with Clang
AddressSanitizer and leak detection. Valgrind reported zero errors and zero
definite or indirect leaks for the portable unit suite and the live
`zdbpqtest` fixture. The change-scoped verifier passed and reported two
review findings in the unchanged `ZmAtomic.hh` dependency.

The 100,000-row comparison recorded relation and index sizes and timings
under the same server settings. Both modes returned identical continuation
and recovery IDs. The continuation used an index-only scan and the recovery
used a backward primary-key scan. [Plans and measurements](key-plans.md)

The Debug portable build staged `runtime-db_pq`. A separate Clang Release
tree produced the Debian package through `make pkg`. Its cache selected
`Z_DB_PQ_USE_PGXS=OFF`. The extracted `libzof-db-pq_0.1.0-1_amd64.deb`
contained the driver and the same `display-v1.sql` as the staged component.
A GNU C++23 include probe built against the extracted SDK headers and
verified the portable macro. All three integration fixtures passed with the
extracted driver and runtime dependencies, using the Release build for the
test executables and the test-only in-memory store.

The database and schema owner applied the extracted SQL twice using
`psql -X --set=ON_ERROR_STOP=1 --single-transaction --file`. A separate login
with explicit table SELECT, schema USAGE, and function EXECUTE passed the SQL
fixture after public EXECUTE was revoked. The fixture checked version metadata,
integer and decimal extrema, nanoseconds, bitmap ranges, malformed widths,
SQL nulls, and vector ordinality. Aurora interoperability was skipped because
no disposable writer database was available.
[Display fixture](../../../zdb_pq/itest/display.sql)
