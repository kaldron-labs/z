# Zcomp implementation details

This supplement to the [implementation plan](plan.md) lists the files,
private storage layouts and codec tests for the four slices.

## File inventory

Record the pre-edit commit with `git rev-parse HEAD` as BASE in
`arc/zcomp/000_init/index.md`. Update that file with commands, versions,
results, measurements and remaining checks at each handoff. Keep generated
test logs and binaries in the selected build tree.
Delete no tracked files. The following lists use braces for exact alternatives.

| Slice | Create | Modify |
| --- | --- | --- |
| 1 | `zcomp/README.md`, `zcomp/src/{CMakeLists.txt,ZcompLib.hh,Zcomp.hh,Zcomp.cc,plugin.map}`, `zcomp/test/{CMakeLists.txt,README.md,ZcompTest.cc}`, `zcomp/itest/{CMakeLists.txt,README.md,zcomploadtest.cc}`, `zcomp/interop/{CMakeLists.txt,README.md,zcompinteroptest.cc,zcomppeer.cc}`, `zcomp/bench/{CMakeLists.txt,README.md,zcompbench.cc}`, the Snappy directory below | `cmake/{ZComponents.cmake,ZTargets.cmake}`, phase index |
| 2 | LZ4 directory below | `cmake/ZComponents.cmake`, phase index, `zcomp/README.md`, the slice 1 test, itest, interop and bench CMake files, drivers and READMEs for the added codec |
| 3 | Zstandard directory below | Same existing files as slice 2 for the third codec |
| 4 | None | `README.md`, `docs/{zconfig,dependencies,testing}.md`, `zcomp/README.md`, phase index and [application dependency files](#application-dependencies) |

For each of `zcomp/{snappy,lz4,zstd}/` create `CMakeLists.txt`, `LICENSE`,
`NOTICE.txt` and `UPSTREAM.md`. Copy the original license, include
supplementary terms and credits in the notice, and list each file's origin
and local changes in the manifest. Adapters are respectively
`ZcompSnappy.cc`, `ZcompLz4.cc` and `ZcompZstd.cc` in those directories.
Use the upstream paths below to locate the algorithms. Determine the
minimal source and header subset while porting each implementation.
Give the private C++ files Z module names, record their origins in
`UPSTREAM.md` and list the retained `.cc` files in the plugin's CMake
target. Keep original source names in the manifest for traceability.

| Plugin | Upstream starting points |
| --- | --- |
| Snappy | `csnappy_compress.c`, `csnappy_decompress.c` and the csnappy headers used by those routines at the repository revision in [slice 1](plan.md#1-load-snappy-and-round-trip-a-byte-span) |
| LZ4 | Fast blocks in `lib/lz4.c`, the frame routines in `lib/lz4frame.c` and the required xxHash routines in `lib/xxhash.c`, together with their headers |
| Zstandard | One-shot compression and decompression in `lib/compress` and `lib/decompress`, shared entropy, checksum and error routines in `lib/common` and the relevant declarations in `lib/zstd.h` and `lib/zstd_errors.h` |

## Codec workspaces

Each implementation allocates its workspace during `init()`. Keep the
workspace separate from the codec object so `final()` can release it
while the owner still holds a reference. On a setup error release any
acquired storage. Clear the stored pointers after release. A second
`final()` is harmless.

| Codec | Heap identity | Storage |
| --- | --- | --- |
| Snappy | `Zcomp.Snappy.Work` | Fixed [ZmHeap](../../../zm/src/ZmHeap.hh) object containing `uint16_t table[1U << 14]` |
| LZ4 | `Zcomp.Lz4.Work` | Fixed `ZmHeap` object containing fast compression, frame and checksum state |
| Zstandard | `Zcomp.Zstd.Work` | One sized [ZmVHeap](../../../zm/src/ZmVHeap.hh) allocation holding both static contexts |

The algorithms operate directly on the caller's spans. Allocate no
staging buffers and make no intermediate payload copies. Keep only
algorithmic state such as match tables, coding tables and checksums.
Reset each operation independently. Success and failure must both leave
the workspace free of references into caller storage.

**Snappy.** Reset the naturally aligned 32 KiB table for each compression
fragment. Decode directly from the block body, expanding matches from
the bytes already written to the destination. Decoding needs no hash table.

**LZ4.** Define the complete private work type in the plugin. Initialize
the fast stream in place and reset it before each frame. Port the
whole-block paths from the frame decoder. Remove the allocating
constructors, partial-input states, temporary block buffers and history
copies. Exclude high compression mode and dictionary management.

Read headers, blocks and trailers from the original span. Check a block's
extent before reading it. For stored blocks write the source bytes directly
to their final position. For compressed blocks bound writes by the
remaining destination, block limit and any declared content size.
Keep any linked history in the contiguous destination. A short destination
must preserve the [common error distinction](plan.md#sizing-and-byte-counts)
between missing capacity and a corrupt size declaration.

**Zstandard.** Use a sized heap with 8-byte alignment and named size
classes covering the workspace estimates, for example
`ZmVHeap<"Zcomp.Zstd.Work", 1U << 10, 1U << 25, 8>`. Place the encoder
at the base address and the decoder at the next 8-byte boundary after
the encoder region. Include padding in the allocation and retain the
total size for `free(p, n)`. Bind both static contexts in place once.
Remove heap-backed construction, growth, release and allocator callbacks
from the port.

Reset the match window, prefix, literal and decoder continuity state on
every exit. Discard references to the previous frame while retaining the
static context bindings. Never invoke a context free function on static
storage. Release the single allocation in `final()`.

## Application dependencies

- In `cmake/ZDependencies.cmake` remove `zstd` from the `m` dependency
  list. Scope the temporary `ZZstd` discovery to existing direct users
  until they migrate separately. Delete that discovery when the last
  direct link and private pkg-config requirement are gone.
- At that point remove the application probe and Linux package mappings
  in `scripts/setup-deps`, `packaging/LinuxSDK.cmake` and
  `packaging/debian/Debian.cmake`. Drop the explicit development package
  from `packaging/images/Dockerfile` and `.github/workflows/ci.yml`.
  Update `docs/dependencies.md` and `docs/zconfig.md` to match.
- Remove the standalone application SDK check for the Zstandard header,
  pkg-config target and version call from
  `packaging/tests/windows-dependencies/{CMakeLists.txt,dependencies.c}`.
  Let the two `zconfig` frontends consume the shared component resolution.
- In `cmake/ResolveBuild.cmake`, immediately after `z_collect_dependencies`,
  append `zstd` to the setup requirements when `CMAKE_SYSTEM_NAME` is
  `Windows` and `binutils` is in `requirements`. The resolver already
  removes duplicates. Keep this rule after the last application migrates.
  Windows `zconfig.ps1` continues to install or reuse the package for BFD.
  Compare setup selections before and after the change for a foundation
  build and a direct consumer. Preserve both Windows requirement lists.
- Leave `mingw/mingw_bfd_dll.sh`, `mingw/mingw_bfd_dll.ps1`,
  `packaging/dependencies/windows-foundation.json` and the BFD tool setup
  in `scripts/setup-windows-tools.ps1` unchanged. Keep the existing
  toolchain tests for debug-section compression.

## Test targets

In `cmake/ZComponents.cmake` register `Z_ROLE_DEPENDENCIES_<role>_comp`
for unit, integration, interop and benchmark with the implemented plugin
selectors. Append `comp` to `Z_EXPLICIT_ROLE_interop` and
`Z_EXPLICIT_ROLE_benchmark`. Keep production selections independent of
the role expansions.

Use `z_add_test_executable` with explicit sources and `z_register_tap_test`
for `ZcompSnappyTest`, `ZcompLz4Test` and `ZcompZstdTest` from
`ZcompTest.cc`. Use the same ported C++ implementation and Z build
options for each unit test as for its plugin. Register `ZcompLoadTest`
and `ZcompInteropTest` from their lowercase sources. Pass actual module
paths through `z_set_tap_properties` with `$<TARGET_FILE:...>` and declare
the build dependencies explicitly. Check setup error branches, lifetime
and allocation behavior by source inspection.

## Independent peers and measurement

Follow [Z testing conventions](../../../docs/testing.md). Use unmodified
upstream csnappy, LZ4 and Zstandard at the [pinned revisions](plan.md#source-ports-and-attribution)
as independent references. Keep them local to the explicit interoperability
and benchmark roles. Production builds and setup require no reference
libraries, downloads or additional configuration options.

In `zcomp/interop`, use the separate `ZcompPeer` process for the upstream
implementations. Have each side decode the other's output and compare
the decoded bytes and count with the original. Cover the representations
in the plan with empty, repetitive, high-entropy and multi-block inputs.
Keep raw Snappy vectors `00` for empty and `01 00 41` for the byte `41`.

In `zcomp/bench`, use the normal Z benchmark target. Compare the ports
with the upstream implementations on identical inputs and settings in
Release builds. Use repeated bytes and a reproducible pseudorandom stream
at 4 KiB, 64 KiB and 1 MiB. Record compiler, flags, CPU affinity and heap
configuration. Measure setup and first use separately from steady-state
encode and decode time. Record output size, compression ratio and reserved
workspace where available.

## Installed contract

Use `z_add_library` to publish `Z::comp` and generate `Zcomp.pc` for the
common library. Build each plugin as a CMake `MODULE`. Keep it out of the
installed link targets, link interfaces and pkg-config dependencies.
Install `libZcomp_<codec>.so` in the Linux library directory with sibling
lookup. Set Windows `PREFIX` to empty and install `Zcomp_<codec>.dll`
under `bin` without an import library. Install each plugin's license,
notices and provenance with its CMake component.

## Running the codec tests

Keep the current build settings. Select `Z_TEST_MODULES=zcomp` and
`Z_INTEGRATION_MODULES=zcomp`. For peer exchange add
`Z_INTEROP_MODULES=zcomp` with the reference libraries available. Select
`Z_BENCHMARK_MODULES=zcomp` for Release benchmarks.
Run the three test suites separately when all three are selected.

```sh
cmake --build "$Z_BUILD_DIR" --target zcomp-unit-tests zcomp-integration-tests zcomp-interop-tests
for role in unit integration interop; do
  ctest --test-dir "$Z_BUILD_DIR" -R "^zcomp-${role}$" --no-tests=error --output-on-failure || exit 1
done
```

Record any skipped suite as pending.
