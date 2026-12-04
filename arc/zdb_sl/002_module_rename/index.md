# SQLite module rename

The [SQLite backing-store module](../../../zdb_sl/README.md) uses
`zdb_sl` as its directory, test-module, and archive name. The
[`sqlite` bundle](../../../cmake/ZComponents.cmake) selects `db_sl` and
`db_sl_inspect`, which also name the installed CMake components. The
SQLite dependency and the `ZdbSL` and `ZdbSLInspect` libraries retain their
existing names.

The rename updates the Make wrappers, CMake dependency and suite
selection, installed SDK consumers, and documentation. The verifier's
module prefix now matches the existing `ZdbSL` filenames.

All eight SQLite test entries passed in Debug and under AddressSanitizer
and LeakSanitizer. The Make wrapper passed with a fresh test workspace,
and the codec test passed under Valgrind. The sanitizer run preloaded the
Clang ASan runtime into the external SQLite CLI for extension loading.
Both installed SDK consumer suites passed, and the benchmark target
built successfully.

All 25 local Markdown links to the renamed path resolve. A repository-wide
scan of 1,597 source files reported zero module-prefix findings, and all
40 verifier unit tests passed.
