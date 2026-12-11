# Portable PostgreSQL storage for ZdbPQ

**Author** hrogers-kaldron

**Status** Finalized for implementation

**Date** 2026-12-11

## Overview

Let a Zdb application use a fresh PostgreSQL database on a service such as AWS Aurora. The operator selects the storage format when building ZdbPQ. The default build uses the existing `uint` and `zof` extensions. The portable build stores Z values in built-in PostgreSQL types. Both builds must give the application the same ordering, including when a query resumes from a key. [Storage evaluation](index.md)

## The problem

ZdbPQ currently looks up extension types before it opens any application table. Even an application that only stores text needs those types for shard and recovery metadata. Aurora offers a provider-managed list of extensions. An operator needs a way to start ZdbPQ there, recover after restart, and inspect stored values from a SQL client. [Startup type lookup](../../../zdb_pq/src/ZdbPQ.cc#L633) · [Aurora extension list](https://docs.aws.amazon.com/AmazonRDS/latest/AuroraPostgreSQLReleaseNotes/AuroraPostgreSQL.Extensions.html)

## Goals

- Select storage with `Z_DB_PQ_USE_PGXS`. Its default is `ON`. C++ selects the extension-backed path with `#if ZdbPQ_USE_PGXS`, and the header supplies `1` when the build leaves it undefined. Keep the local PGXS build and packaging option independent.
- Start, create tables, write, read, and recover on a fresh database with neither custom extension installed. Preserve the native backend's value round trips, key equality, index order, and inclusive and exclusive continuation results.
- Let SQL users inspect the portable encodings, including full-width unsigned integers, fixed-point values, times at nanosecond precision, bitmaps, and vector elements. Keep inspection functions optional for normal store operation.
- Deliver a versioned, plain SQL file with the ZdbPQ runtime through the normal CMake install and package paths. A schema owner can apply the installed file with `psql` against an Aurora writer endpoint or another PostgreSQL server. Document one command that applies all definitions in one transaction and exits on error. Verify the file from a staged package, including a second application and a query from a reader role. [Z runtime data packaging example](../../../zrl/src/CMakeLists.txt) · [psql file execution](https://www.postgresql.org/docs/current/app-psql.html) · [Connecting to an Aurora writer](https://docs.aws.amazon.com/AmazonRDS/latest/AuroraUserGuide/CHAP_GettingStartedAurora.AuroraPostgreSQL.FullConfig.html)

## Non-goals

- Migrating existing databases or switching the storage format of an open database.
- Reproducing the extensions' SQL arithmetic operators, casts, and aggregates in the portable build.

## Technical plan

```text
Zdb record or search key
    ↕  reflected field type selects the binary encoder and decoder
libpq binary parameter or result
    ↕
PostgreSQL column ── B-tree lookup, ordering, and continuation
    └── optional SQL display function ── human-readable query result
```

### Build and package selection

Register `Z_DB_PQ_USE_PGXS` in the top-level CMake configuration. Carry the numeric build choice into the staged and installed headers so the library, its tests, and clients compiling the inline conversions see the same value. Use the shared generated build configuration for a configured portable installation and retain the guarded default in `ZdbPQLib.hh`. Forward the selection when `make pkg` configures its separate Release tree. Otherwise a portable build could produce a package containing the native driver. [Shared build configuration](../../../zu/src/ZBuildConfig.hh.in) · [Package configuration](../../../scripts/make-pkg#L96)

### Field representation and query execution

Use the existing reflected field type as the logical identity throughout binding and decoding. Define the physical SQL name and catalog name for each logical type in the selected build. Startup resolves the portable mappings in `pg_catalog`. Table DDL, prepared statement casts, parameter OIDs, and array element OIDs must all use that mapping. A physical `bytea` column alone cannot distinguish an integer from a decimal or bitmap. [Type mappings](../../../zdb_pq/src/ZdbPQ.cc#L29) · [Tuple conversion](../../../zdb_pq/src/ZdbPQ.hh#L1393)

| Portable field | Encoding used for equality and ordering |
| --- | --- |
| Unsigned integers | Fixed-width bytes, most significant byte first. |
| Signed 8- and 128-bit integers | Fixed-width big-endian bytes with the top bit flipped. |
| Fixed and Decimal | The signed 128-bit decimal coefficient at scale 10¹⁸, with the same sign-bit transform. Use the current PQ conversion for Fixed, including its sentinel behavior. |
| Time and DateTime | Two signed 64-bit words, seconds then nanoseconds, each with its top bit flipped. Convert DateTime through the existing PQ time representation. |
| Bitmap | Unsigned 64-bit big-endian words in their original order. Derive the count from the payload length and preserve trailing zero words. |
| Vectors of replaced types | One-dimensional PostgreSQL `bytea[]` with the scalar encoding for each element. Preserve empty arrays and first-difference ordering. |
| Existing built-in types | Keep their PostgreSQL representation, including signed 16-, 32-, and 64-bit integers, text, raw bytes, floating point, and IP addresses. |

Use the same conversions for writes, returned rows, and continuation keys. Decode within the existing result lifetime. Check scalar width and bitmap alignment before reading. For arrays, check the available header before reading dimension fields, then bound every element length by the remaining buffer. PostgreSQL sends a 12-byte header for an empty array. Keep comparisons on the stored columns so a B-tree can serve composite and mixed-direction keys. [Binary framing](../../../zdb_pq/src/ZdbPQ.hh#L239) · [Continuation predicates](../../../zdb_pq/src/ZdbPQ.cc#L1813)

### Startup, control values, and recovery

On first portable startup, create and version the portable metadata. On reopen, verify the format, shard count, and physical metadata and MRD column types before accepting writes. Use the unsigned field encodings for shard IDs, update numbers (UN), and sequence numbers (SN), including their recovery sentinels. Bind the signed version number as PostgreSQL `bigint` throughout insert and update. Use native `bigint` for row counts and limit parameters. Keep catalog OID results in their native four-byte format.

Recover the last live row in each shard by filtering on shard, ordering by UN descending, and taking one row. Read UN and SN from that row, then merge with the stored MRD values for the same table and shard. An empty shard still participates in the MRD lookup because its most recent operation may have deleted its last row. [Metadata initialization](../../../zdb_pq/src/ZdbPQ.cc#L736) · [Live-row and MRD recovery](../../../zdb_pq/src/ZdbPQ.cc#L2133)

### Installing and using the SQL functions

Ship one versioned, self-contained SQL file as data in CMake's `runtime-db_pq` component. Install it under `${CMAKE_INSTALL_DATADIR}/zof/zdb_pq/`, alongside the matching runtime release in the distribution package. Document the installed filename and a client-side invocation using `psql -X --set=ON_ERROR_STOP=1 --single-transaction --file` with the target connection. On Aurora, direct installation to the writer endpoint. The deployment role needs permission to create the functions in the target schema. Readers need schema usage and permission to execute the functions. [Runtime component naming](../../../cmake/ZTargets.cmake#L117) · [PostgreSQL client options](https://www.postgresql.org/docs/current/app-psql.html)

Define schema-qualified `LANGUAGE SQL` functions with repeatable definitions. Decode integers using exact `numeric` arithmetic. Render Decimal's sentinel explicitly, scale its coefficient exactly, and preserve nanoseconds when formatting time. Preserve bitmap bit positions when constructing ranges. Allow callers to display vector elements in ordinal order using the scalar functions. Keep the script independent of native server files and of the driver's startup sequence. Test the installed copy under a schema-owning role, apply it again, then query as a reader. [SQL inspection requirements](index.md#sql-inspection)

## Alternatives considered

| Approach | Trade-off and disposition |
| --- | --- |
| Existing `uint` and `zof` extensions | Keep this as the default for deployments that use the SQL types, operators, and aggregates. It requires server modules that an Aurora operator cannot deploy. |
| Copy SQLite's complete storage format | Reuse the scalar encoding rules. SQLite's count prefix changes vector order, and its Julian-day DateTime layout changes PQ's existing round trip. Keep PostgreSQL arrays and PQ time semantics. |
| Use native `numeric` and timestamps for portable storage | Native decimal arithmetic would be convenient for SQL users. A PostgreSQL timestamp loses Z's nanosecond precision, and this approach would introduce another wire codec for integers and decimals. Use exact SQL arithmetic in display functions and keep one sortable binary representation for stored custom scalars. |
| Package the printers as a PostgreSQL extension | A regular extension requires control and installation files on the server. A client-installed SQL file can be applied with the same command to Aurora and self-managed PostgreSQL. |

## Detailed implementation and acceptance

Complete the slices in order. Keep the existing Zdb store interface, asynchronous libpq pipeline, and result lifetimes. Batch rebuilds at the slice boundaries. Review each slice against the affected repository guidelines and fix findings before proceeding.

### 1. Build selection, metadata, and unsigned keys

- **Configure the build.** Modify [CMakeLists.txt](../../../CMakeLists.txt) and [ZBuildConfig.hh.in](../../../zu/src/ZBuildConfig.hh.in) to export a guarded numeric setting. The fallback already exists in [ZdbPQLib.hh](../../../zdb_pq/src/ZdbPQLib.hh). In [ZConfigureCLI.cmake](../../../cmake/ZConfigureCLI.cmake), expose `--db-pq-use-pgxs` and `--no-db-pq-use-pgxs`, defaulting to the former. Write the choice to the CLI's `configure` output alongside other compiler settings. Both platform wrappers consume it there, and dependency provisioning continues to use the existing independent `--pgext` selection. Update [CLI help](../../../scripts/zconfig-help.txt) and the [configuration guide](../../../docs/zconfig.md). Forward the new cache entry in [make-pkg](../../../scripts/make-pkg).
- **Make the driver's type map consistent.** Modify [ZdbPQ.hh](../../../zdb_pq/src/ZdbPQ.hh) and [ZdbPQ.cc](../../../zdb_pq/src/ZdbPQ.cc). Derive DDL types, casts, OIDs and array element OIDs from the selected mode. Preserve the logical field index even when multiple fields share an OID. Use the same mapping for prepared and immediate statements, including key fields, internal columns and the MRD update. Cover both the prepared parameter type and the value constructed at send time for signed VN and the signed 64-bit limit.
- **Bootstrap and reopen.** Use portable `zdb.meta(id text, value bytea)` with its existing primary key and four-byte big-endian unsigned values. Record `storageVersion = 1` and `nShards`. Create and populate a fresh metadata table atomically. On reopen, validate the layout and both values before any operation that could write to an existing store. Reject a missing or unknown version in an existing portable table. Create or verify MRD with `tbl text`, `shard bytea`, `un bytea`, `sn bytea` and its existing composite key. Preserve schema qualification for internal and public tables with identical logical names. Handle interrupted initialization by retrying only the missing creation steps for an already verified format. The native path must continue to open a native store without a version row.
- **Exercise the first working slice.** Adapt the hard-coded reserved-column definitions and native-only wire probe in [zdbpqtest.cc](../../../zdb_pq/itest/zdbpqtest.cc). Run a fresh portable store with a keyed unsigned field through insert, find, ordered select, update, delete and reopen. Verify zero limit, count, an empty shard, and recovery when two shards share a UN but have different SNs. Run the native fixtures with their extensions installed. An incompatible metadata layout must fail before application rows or recovery state change.

### 2. Complete scalar, bitmap, and vector parity

- **Complete the conversions in the same driver files.** Cover planning of buffer sizes, both tuple directions, trace printing, and array element encoding. The ordinary binary `bytea` payload contains only the field bytes. The surrounding libpq parameter and PostgreSQL array framing already supply lengths. Use unsigned arithmetic for the sign-bit transform so the lowest signed value is reversible. Distinguish the zero-byte empty bitmap from a SQL null parameter, which libpq represents with a null pointer. Preserve zero words and their positions. A fixed-width array element must match its expected length before dereference.
- **Use independent expectations.** Extend [ZdbPQTest.cc](../../../zdb_pq/test/ZdbPQTest.cc) with exact bytes and round trips for both modes. Cover integer extrema, zero, equal fixed values with different decimal places, sentinels, dates around the epoch, negative or noncanonical time components, empty bitmaps and vectors, trailing zero bitmap words, and malformed array headers and element lengths. A symmetric encoder/decoder error can pass a round trip, so also assert order and representative literal bytes.
- **Test through libpq and the store API.** Extend [zdbpqtest.cc](../../../zdb_pq/itest/zdbpqtest.cc) for scalar and vector reads and writes. Extend [zdbpqcontinuationtest.cc](../../../zdb_pq/itest/zdbpqcontinuationtest.cc) with affected physical key types, equal prefixes, opposite sort directions, and inclusive and exclusive boundaries. Include a longer vector whose first element sorts before a shorter vector's first element. Compare ordered row identifiers in both databases against the same independent expected sequence. Run the existing [saga restart tests](../../../zdb_pq/itest/zdbsagatest.cc) in each mode, including recovery when all live rows for a shard have been deleted.
- **Acceptance.** Both modes return the same application-visible values and ordering on this corpus. EXPLAIN on populated, analyzed tables demonstrates that key continuations and last-UN recovery can use the raw-column B-tree. Record relation and index sizes and representative query timings with the same data and server settings. The existing integer-only continuation benchmark is a baseline, not evidence of portable key performance.

### 3. Ship and qualify the SQL inspection file

- **Create `zdb_pq/sql/display-v1.sql`.** Target the existing `zdb` schema after portable store initialization. Define repeatable, schema-qualified, invoker-rights `LANGUAGE SQL` functions taking `bytea` and returning `text`. Supply `uint8_text` through `uint128_text` for widths 8, 16, 32, 64 and 128 bits, plus `int8_text`, `int128_text`, `fixed_text`, `decimal_text`, `time_text`, `datetime_text`, and `bitmap_text`. The numbers in these function names count **bits**. Share the unsigned byte-to-`numeric` calculation, reverse signed bias in exact arithmetic, and let vector inspection apply the same functions with ordinality. Document one example per family.
- **Define the display contract.** Print integers in base ten and decimals without exponent notation or insignificant fractional zeros. Emit `NaN` for the Decimal sentinel. Render canonical times in UTC with nine fractional digits for calendar years 0001–9999, using whole seconds for the calendar calculation. For other years or noncanonical nanoseconds, emit the exact signed pair as `(seconds,nanoseconds)`. Use the same lossless pair for a Z null time sentinel. Print bitmaps as comma-separated bit numbers and inclusive runs in ascending bit order, with empty text for the empty set. A set bit at position 64 must print as 64. Use SQL null for a SQL null input or a malformed byte width. Test signed extrema, the 39-digit UInt128 maximum, one decimal unit at scale 10¹⁸, a pre-epoch instant one nanosecond before midnight, and bitmap ranges spanning a word boundary.
- **Install and document it.** Modify [zdb_pq/src/CMakeLists.txt](../../../zdb_pq/src/CMakeLists.txt) to install the file in `runtime-db_pq` when the driver is selected, independently of the PGXS build flag. Document configuration, the function signatures, read permissions, the encoding version, and the install command in the [module README](../../../zdb_pq/README.md). Update the [dependency guide](../../../docs/dependencies.md) and [packaging guide](../../../packaging/README.md) to distinguish the client-side SQL file from native PGXS deployment. Use the distribution's installed path, e.g. `psql "$ZDB_CONNECT" -X --set=ON_ERROR_STOP=1 --single-transaction --file=/usr/share/zof/zdb_pq/display-v1.sql`. A custom prefix changes the local file path. The database owner can delegate function installation to a role with CREATE and USAGE on `zdb`.
- **Verify what ships.** Create `zdb_pq/itest/display.sql` as a SQL fixture with expected results that fail the invocation on mismatch. Stage `runtime-db_pq`, then inspect the actual package made from the portable tree. Run the packaged driver against a local PostgreSQL database without either extension, apply the **extracted** SQL file twice as the schema owner, and run the fixture as a reader with table SELECT, schema USAGE and function EXECUTE. Verify nulls, malformed widths, arrays in ordinal order, and timezone-independent output.

### Optional Aurora interoperability in `zdb_pq/itest`

An Aurora PostgreSQL writer endpoint, a disposable database, and suitable database roles are optional test dependencies. Document an opt-in run in the module README. Reuse the portable driver's existing `zdb_pq/itest` fixtures and the packaged SQL inspection fixture. When an Aurora test database is available, repeat the portable integration run with `ZDB_CONNECT` pointing to that database, install the packaged SQL twice as the schema owner, and check the output as a reader. Report the engine version and the result of the requested run. When Aurora is unavailable, skip this interoperability run. The local build, package, and acceptance checks run independently.

### Verification commands and handoff

Use separate build directories and separate disposable databases for the two modes. Configure with the existing compiler and build type, `--components db_pq --test-modules zdb_pq --integration-modules zdb_pq`, and the applicable storage switch. For each configured tree, run:

```sh
cmake --build "$build" --target zdb_pq-unit-tests zdb_pq-integration-tests
ZDB_CONNECT="$test_database" ctest --test-dir "$build" \
  -L '^zdb_pq-(unit|integration)$' --output-on-failure
```

Check that the live tests ran with `ZDB_CONNECT` set. Run the portable suite on local PostgreSQL 16, and use the [existing PGXS verifier](../../../packaging/verify-pgxs) for the native extension regression suites on a native Linux PGXS build. For the portable package, run `cmake --install "$build" --prefix "$stage" --component runtime-db_pq` and `Z_BUILD_DIR="$build" make pkg`. Check the selected value in the package build's cache and compile a small include probe against the installed SDK headers. Finish with repository verification of changed files and the applicable dependent build. Record the local database and package results for implementation acceptance.

The feasibility probes in the [evaluation](index.md#verification) establish PostgreSQL ordering and SQL arithmetic. The required driver and package checks run against local PostgreSQL.

*Drafted with EGM.*
