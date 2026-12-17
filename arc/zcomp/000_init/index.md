# 000 · Loadable compression codecs

The [implementation plan](plan.md) defines a standalone byte compression
interface with caller-owned input and output spans. A single-threaded
codec instance owns its workspace from initialization to finalization.
The [implementation details](port_details.md) cover Snappy, LZ4 Frame
and Zstandard plugins. Each ports the needed C routines to Z C++ and
operates directly on caller buffers with 32-bit length limits.
The application dependency changes leave the MinGW BFD setup intact.

## Reference use cases

Arrow and Parquet determine which codec operations and interoperability
cases are needed. Integrations belong to the consuming projects. Keep
their dependencies, types, terminology and calls outside Zcomp.

## Implementation readiness review

- **Round 1** — The [original findings](implementation_readiness_report_round_1.md)
  and [author decisions](goldfish_review_report_round_1.md) record all 32 resolutions.
- **Round 2** — The [readiness review](implementation_readiness_report.md)
  and [author decisions](goldfish_review_report.md) account for all 24 findings.
  The revised plan retains Windows provisioning of `zstd` for MinGW BFD.

Both rounds used the [approved source list](review_sources/sources.md).

## Implementation

BASE `a59ccb6106583e321ac2aee6f97ff9c7e928cb25`.

- The [common library](../../../zcomp/src/Zcomp.hh) uses a bounded factory
  cache. A kind binds to the first successful configured path spelling,
  and subsequent calls with that spelling create independent instances.
- The private [Snappy](../../../zcomp/snappy/UPSTREAM.md),
  [LZ4](../../../zcomp/lz4/UPSTREAM.md) and
  [Zstandard](../../../zcomp/zstd/UPSTREAM.md) manifests record the sources,
  revisions and changes.
- The [module guide](../../../zcomp/README.md) covers selectors, installation
  and byte operations.

## Verification

Local Linux work used the active `build/clang-debug` tree. Archives and
reference libraries used for tests are separate from production targets.

- Snappy passed a temporary Clang AddressSanitizer/UndefinedBehaviorSanitizer
  harness with 115 bidirectional exchanges against the pinned csnappy
  revision across five data patterns and sizes through 1 MiB, plus five
  empty or malformed boundary cases. The harness and peer were staged
  under `build/clang-debug/zcomp-snappy-check`.
- LZ4 passed 700 exchanges against pinned upstream v1.10.0 in a focused
  harness under `build/clang-debug/zcomp-lz4-check`. Cases covered
  independent and linked blocks, optional content sizes and checksums,
  exact and short destinations, truncation and checksum or marker changes.
- Before and after the dependency change, ran
  `cmake -DCMAKE_SYSTEM_NAME=<system> -DZ_COMPONENTS=<selection> -P cmake/ResolveBuild.cmake`
  for Linux and Windows with `foundation` and `df_pq`. Linux foundation
  dropped the application `zstd` requirement. Linux `df_pq` and both
  Windows selections retained their previous requirements.
- Configured through `zconfig.sh` with Clang 21.1.8, Debug, the existing
  `all` selection and the Zcomp unit, integration and interoperability
  roles. Built `zcomp-unit-tests zcomp-integration-tests zcomp-interop-tests`
  and ran each matching CTest suite. All three passed, including exchange
  with the exact pinned C peers built as a separate executable.
- Extended the existing `build/clang-asan` suite selections with Zcomp via
  the CMake cache. All three Zcomp suites passed with
  `ASAN_OPTIONS=detect_leaks=1:halt_on_error=1`.
- `valgrind --leak-check=full --errors-for-leak-kinds=definite,indirect
  --error-exitcode=99` on the loader integration test reported zero
  errors and zero lost bytes. The test uses all three modules and
  finalizes instances independently.
- The common-only Release configuration selected
  `u;m;t;e;f;i;comp`. The plugin-disabled resolution check
  (`comp_snappy` with `comp` disabled) produced the expected
  dependency error. A staged Release install exposed `Z::comp` and
  `Zcomp.pc`, installed the two public headers and all three sets of
  notices, and passed an installed-SDK round trip for each plugin.
  `nm -D --defined-only` reported only `ZcompPlugin` for each ELF module.
  `readelf -d` confirmed `$ORIGIN` runpaths and no direct dependency
  on external codec libraries.
- Exercised `zconfig.ps1` on Linux PowerShell with a MinGW Clang
  cross-toolchain. C++23 and component selection succeeded, including
  the role expansion to all three plugin selectors. Configuration stopped
  at the unavailable Windows-target `hwloc >= 2` SDK. Native Windows
  build, install, load and test execution remain pending.

### Source review

Ran `scripts/zverify --json --change BASE arc/zcomp/000_init/plan.md zcomp`
and checked the common source and test roles. The stock verifier does
not traverse the three plugin-specific directories. Reviewed the ports
manually and used focused plugin checks, including an LZ4 run with the
plugin paths registered in a scratch verifier. Inspected the static Zstd
contexts and checked the private sources under Clang, GCC and MinGW GCC.
The Zstd port retains upstream internal names and bounded Huffman literal
scratch in the decoder workspace. Match history comes from the caller's
destination.

### Release benchmark

Built `zcomp-benchmark` in `build/zcomp-clang-release` with Ubuntu Clang
21.1.8, `-O3 -DNDEBUG` and the normal Z Release options. Ran
`taskset -c 0 build/zcomp-clang-release/bin/zcompbench` on an Intel Xeon
Platinum 8488C with the default named heap configuration. The CSV in the
build tree has all 36 rows, including setup, first-use and steady-state
times, capacity, workspace and byte counts for both implementations at
4 KiB, 64 KiB and 1 MiB.

Steady-state measurements for 1 MiB inputs from the recorded run.
Each pair shows the port followed by the pinned reference.

| Codec | Input | Encode (µs) | Decode (µs) | Encoded bytes | Port workspace (bytes) |
| --- | --- | ---: | ---: | ---: | ---: |
| Snappy | repeated | 64.9 / 80.9 | 117.2 / 477.5 | 49,219 / 49,219 | 32,768 |
| Snappy | pseudorandom | 86.2 / 89.6 | 34.1 / 34.6 | 1,048,675 / 1,048,675 | 32,768 |
| Lz4 | repeated | 54.9 / 49.8 | 19.5 / 198.8 | 4,347 / 4,347 | 16,384 |
| Lz4 | pseudorandom | 72.3 / 74.9 | 36.2 / 36.5 | 1,048,651 / 1,048,651 | 16,384 |
| Zstd | repeated | 161.0 / 147.1 | 41.7 / 41.2 | 50 / 50 | 2,097,152 |
| Zstd | pseudorandom | 210.0 / 217.6 | 39.0 / 38.5 | 1,048,609 / 1,048,609 | 2,097,152 |
