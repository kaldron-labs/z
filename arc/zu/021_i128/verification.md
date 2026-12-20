# Decimal and Zdf verification

## Coverage

| Contract | Verification |
| --- | --- |
| Decimal arithmetic and conversions | `zu-unit` covers both ends of the 38-digit range, overflow, exact scale conversion, reset and null handling, 128-bit C conversion and output sizing, and signed decimal-to-time normalization. |
| Reflection and wire formats | `zf-unit`, `zv-unit`, `zfix-unit`, and `zfix-integration` cover migrated adapters and checked conversions. The Zfb and Zpb unit, integration and interoperability suites generate bindings and exercise the two-word representation, including decimal vectors, repeated values and map values. |
| Storage | `zdb-unit`, `zdb-integration`, `zdb_sl-unit`, and `zdb_sl-integration` cover memory and SQLite. PostgreSQL verification uses separate extension-backed and portable builds with new private databases. |
| Zdf | `zdf-unit` covers exact decimal buffers and callbacks, wrapped predictor state, block rollover, seek, lookup and resumed append. `zdf-integration` starts a separate process to verify persisted data in a fresh SQLite store. |
| Installed SDK | The Zu and storage consumers are built against a relocated SDK in CMake and pkg-config modes. The Zu fixture calls the 128-bit C ABI from C. The Zdf fixture writes and reads a typed series with both decimal endpoints. Effective C++ compile commands are checked for `-fwrapv`. |

## Focused checks

- The configured Zu TAP runner passed 42 programs and 965 checks with a
  freshly compiled decimal test. A separate check compared 100,000 arithmetic
  cases with arbitrary-precision integer results.
- The 12 standalone codec checks passed with optimized Clang, Clang
  ASan/LSan/UBSan, and Valgrind Memcheck. The codec model also passed 400
  sequences of 512 words for each predictor mode under ASan/UBSan.
- The Zu C ABI endpoint fixture and the decimal-to-time C and C++ tests
  passed Memcheck. The C time test now distinguishes an out-of-range
  conversion from the valid Unix epoch. The test exposed a predicate that
  treated zero as null. `zu_time_null` now checks the existing time sentinel.

## Production build

`cmake --build build/clang-debug --target all` finished successfully after the
dependent test build and binding regeneration. The staged SDK was refreshed
from the resulting production build, and all 12 installed consumer runs
passed again.

The primary CTest run passed all 20 selected labels with zero skips.
It included Zu, Zf, Zv, Zfb, Zpb, Zfix, Zdb, ZdbSL, ZdbPQ, Zdf, and Zmcp
unit suites, Zfb and Zpb generated-client integration and interoperability,
Zdb and ZdbSL integration, Zdf fresh-process persistence, and FIX
integration and interoperability.

```sh
ctest --test-dir build/clang-debug --no-tests=error --output-on-failure \
  -L '^((zu|zf|zv|zfb|zpb|zfix|zdb|zdb_sl|zdb_pq|zdf|zmcp)-unit|(zfb|zpb|zfix|zdb|zdb_sl|zdf)-integration|(zfb|zpb|zfix)-interop)$'
```

## PostgreSQL

- `packaging/verify-pgxs build/db-pq-native` passed on PostgreSQL 18.6.
  The staged extensions passed 6 unsigned-integer and 5 Zof regressions.
  The verifier also passed native ZdbPQ integration in a fresh private
  database without skips.
- `ctest --test-dir build/db-pq-native -L '^zdb_pq-unit$' --output-on-failure`
  passed after rebuilding the time predicate. The ZdbPQ unit program passed
  Valgrind with zero errors and zero definite, indirect, or possible leaks.
- The build configured with `Z_DB_PQ_USE_PGXS=OFF` passed both ZdbPQ labels
  without skips in a fresh private database. Running
  `zdb_pq/sql/display-v1.sql` and `zdb_pq/itest/display.sql` through `psql`
  verified display of both decimal endpoints in portable mode.

## Relocated SDK

Staged the primary install with `DESTDIR` and `--prefix /usr`, added the
native `zdb-pgxs` install component, then moved the stage to a path containing
a space. Each copied consumer passed in both `Z_CONSUMER_PKG_CONFIG` modes.
The Zu consumer passed two runs and the storage consumers passed ten runs.
The library paths reported by `ldd` for the Z libraries resolved inside the
relocated SDK. Both `df.cc` compile commands contained `-fwrapv`.
The deleted header and legacy names were absent from the installed headers.

## Memcheck

All 32 focused runs succeeded with Valgrind `--leak-check=full`,
`--errors-for-leak-kinds=definite,indirect`, and `--error-exitcode=99`.
They covered the Zu time conversion, Zf adapters, Zfb and Zpb,
FIX and SBE, Zdb and its backends, and Zdf. The Zdf persistence run
traced child processes and passed all 12 scenarios. The canonical
Protobuf interoperability executable also passed a separate Memcheck run.
The 85 process logs showed zero errors and zero definite or indirect
losses. The intentional abort children of `ZfTupleTest` reported possible
losses from dynamic-loader allocations.
The Zu x87 precision assertions ran natively as specified in the
[testing guide](../../../docs/testing.md#build-and-run).

## Clang ASan and LSan

The `build/zdf-overhaul-asan` build used `Z_ASAN=ON` and portable
PostgreSQL. With `ASAN_OPTIONS=detect_leaks=1:halt_on_error=1`, all 16
configured CTest labels passed with zero skips and no sanitizer errors.
The private PostgreSQL run qualified the portable integration suite.
The default-memory Zdf unit suite and the SQLite integration suite ran
with both inherited store variables cleared.

```sh
env -u ZDB_CONNECT -u ZDB_MODULE \
  ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 \
  ctest --test-dir build/zdf-overhaul-asan --no-tests=error --output-on-failure \
  -L '^(zdf-unit|zdb_sl-integration)$'
```

For SQLite inspection, the local `Z_SQLITE3_EXECUTABLE` points to a
wrapper that preloads Clang's ASan runtime when launching the system
`sqlite3`. This lets the CLI load the instrumented inspection extension.
The SQLite integration rerun used fresh fixture databases.

## Source audit

The change-scoped `scripts/zverify --json --change HEAD` run for the affected
modules reported no findings on changed source lines. The verifier reported
existing findings in surrounding code and parser recovery in reflected code.
Compiler and runtime checks cover the affected instantiations.

Tracked source and published guidance were searched for the deleted type,
its reflection and wire mappings, and the previous Zdf block and series names.
Historical archive references to the deleted header link to the source at
the recorded pre-migration revision.

## Local test environment

- Linux x86-64, Clang 21.1.8, PostgreSQL 18.6 and Valgrind 3.26.0.
- The pinned Aeron SBE 1.42.1 JAR and FIX2 revision
  `7edb44b50133299038a6a53eb8c8ecf8bb447f7c` supply the independent FIX peers.
- The installed canonical Protobuf peer's Abseil library was built by GCC 15.
  The test translation unit uses `-fclang-abi-compat=17` locally to match
  that library's template symbol ABI. The isolated replay passed all 26
  TAP subtests and Memcheck with zero errors and lost bytes.
- Old SQLite files from the primary integration build were moved out of the
  generated test directories before running the fresh-store verification.

## Integer payload-width follow-up

The codec now uses 0, 1, 2, 4, 7, 11 and 16 payload bytes after the prefix.
The encoder and decoder share those lengths through their existing prefix
codes. Open fresh stores when upgrading from the earlier encoding.

Both `zdf-unit` and `zdf-integration` passed in the primary Clang build and
the Clang ASan/LSan build. `ZdfCompressTest` also passed Memcheck with zero
errors and zero bytes in use at exit.

Commit `62988a76f` kept the original leading-zero count for short values.
Commit `dbf706663` replaced it with six magnitude tests when the payload
widths changed. The [encoder](../../../zdf_db/src/ZdfDBCompress.hh) now uses
`ZuIntrin::clz` to index a compile-time table for the new widths.
Clang and GCC emitted a jump table at `-O3 -march=native` on x86-64.
Both produced identical bytes to `dbf706663` for both signs at the lower
and upper bounds of every magnitude width from 0 through 127 bits.
