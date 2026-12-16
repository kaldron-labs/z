# Snappy support and compression choices for Zdf Parquet

* **Author** — hrogers-kaldron
* **Status** — Proposed
* **Date** — 2026-12-16

## Overview

[Phase 010](concepts_brief.md) lets Zdf read Raw (uncompressed), Snappy
and Zstandard (Zstd) pages. Load follows the codec stored in each column
chunk, even when codecs differ within a file. Save writes Snappy by
default. The application can select any of the three for each export.

Rebuild callers for the new [`ZdfPq::save`](../../../zdf_pq/src/ZdfPq.hh)
signature. Four-argument calls write Snappy. Pass `Compression::Raw`
to write uncompressed pages or `Compression::Zstd` to use Zstandard.

## The Problem

Zdf rejects Snappy input even when the schema and page encodings fit its
[supported Parquet profile](../../../zdf_pq/README.md#supported-parquet-profile).
Producers must change their settings or convert the file before import.
In the other direction, Zdf can only write uncompressed pages. Exporters
need a separate conversion step to deliver compressed files to consumers.

## Goals

* Read Snappy V1 data pages and supported dictionary pages with external
  libsnappy. Preserve Raw and Zstd reads, the 64 MiB limits on stored and
  expanded page sizes, and the 256 MiB budget for retained reader data.
* Expose all three save choices through `ZtEnumNS`. Verify that omitting
  the argument and explicitly selecting Snappy both produce Snappy chunks.
  Honor the selected codec even when compression makes a page larger.
* Verify both directions with Apache Parquet. Compare values and nulls
  across multiple row groups and check the codec, sizes and offsets of
  every exported chunk.
* Report a failed decode with its field and row group in `LoadReport`
  when known. On an invalid save choice or compression failure, deliver
  one error through `SaveResult` and leave any previous file intact.
  Apply the same failure rule if a stored or expanded body exceeds 64 MiB.
* Record save time and output bytes for the same multi-group fixture
  under each codec as a lightweight performance check.

## Non-Goals

* Keep the existing flat PLAIN V1 output profile. Defer dictionary
  writing, per-column choices and compression level controls.
* Keep Apache Parquet confined to the independent interoperability tests.
  Leave the load API and Zdf's persisted frame format unchanged.
* Data migration and backward compatibility are out of scope. Do not
  convert existing files, retain the old save symbol or support older
  readers as a deployment requirement.

## Open Questions

**1. Which page size limit applies to saves?** Resolved by the author.
Apply the reader's 64 MiB limit to both the expanded and actual stored
body for every codec. A page exactly at the limit is allowed. This can
reject large Raw exports that the previous writer would have accepted.

## Critical User Journeys

### Import a file from an external producer

* **Given** an Apache file with Snappy data pages and a dictionary that
  changes between row groups, the caller supplies the usual field bindings.
* **When** the caller loads the file and reopens the store, Zdf must use
  the dictionary for each group.
* **Then** the reopened frames contain the expected IDs, timestamps,
  values and nulls, including duplicate rows.

### Select compression for an export

* **Given** a frame with multiple row groups, the exporter saves it to
  two paths.
* **When** it omits the codec on one call and selects Raw on the other,
  the first file uses Snappy and the second uses uncompressed pages.
* **Then** Apache Parquet reads the same values and nulls from both files.

## Technical Plan (Architecture)

### Application choice and file metadata

Add `Compression` in [ZdfPq.hh](../../../zdf_pq/src/ZdfPq.hh) using
[`ZtEnumNS`](../../../zt/src/ZtEnum.hh) with `ZdfPqAPI`, signed `int8_t`
and the names Raw, Zstd and Snappy in that order. Append
`Compression::T compression = Compression::Snappy` after `SaveFn done`
in the declaration. Define the name map once with `ZtEnumImplNS` in
[ZdfPqWrite.cc](../../../zdf_pq/src/ZdfPqWrite.cc). The default belongs
on the declaration because zero initialization selects Raw.

Move the reader's codec IDs and page limit into the private
[ZdfPqWire.hh](../../../zdf_pq/src/ZdfPqWire.hh). Translate once at the
save boundary and keep the resulting wire ID on `Export`. Use that same
ID for compression and for every chunk's metadata. Reject all other
selections, including negative values and the enum's `N` sentinel, before
opening a temporary file.

| Application selection | Enum value | Parquet codec | Wire ID |
| --- | ---: | --- | ---: |
| `Compression::Raw` | 0 | UNCOMPRESSED | 0 |
| `Compression::Zstd` | 1 | ZSTD | 6 |
| `Compression::Snappy` or omitted | 2 | SNAPPY | 1 |

Require the `snappy` pkg-config module when the resolved components
include `df_pq`, including selection through tests. Discover it in
[ZDependencies.cmake](../../../cmake/ZDependencies.cmake) and link it
privately beside libzstd in [ZdfPq](../../../zdf_pq/src/CMakeLists.txt).
Use the [Snappy C interface](https://github.com/google/snappy/blob/main/snappy-c.h)
for bounded buffers and explicit status returns. Keep codec headers out
of the installed API. Linux and Windows setup must supply the same
dependency without requiring the optional Apache peer.

### Read each chunk independently

```text
footer → chunk codec, offsets and stored extent
       → page header → size and memory checks → body bytes
           Raw    → direct read or copy ──────┐
           Snappy → snappy_uncompress ────────┼→ column.page
           Zstd   → ZSTD_decompressDCtx ──────┘     ├→ dictionary and entry spans
                                                   └→ levels and values → rows
```

In [ZdfPqRead.cc](../../../zdf_pq/src/ZdfPqRead.cc), accept the three
wire IDs in the footer. Keep the shared `unpack` path for both V1 data
and supported string dictionary pages. Before allocating, check that
both signed sizes are in range and the stored body fits the chunk.
Raw also requires equal sizes. Charge expanded capacity through
`reserve` before exposing any destination to a decoder.

Use the bytes already read with the header when the whole stored body
fits. Otherwise read compressed input into the existing reusable
`m_compressed` buffer. Pass the header's expanded length as Snappy's
available capacity even if a previous page left a larger allocation.
Require `SNAPPY_OK` and an exact returned length. Use a valid zero-length
destination for an empty dictionary. A separate validation pass would
read the same input twice. Create the Zstd context only on the Zstd
branch and retain its existing error and length checks.

The 256 MiB budget covers the capacities of expanded pages, dictionary
bytes and entry spans across columns in the current group. Compressed
scratch and header storage remain separately bounded. Keep the
[dictionary repair](index.md#dictionary-memory-accounting-repair) that
clears the moved-from page view. Reset column state at group boundaries.
On failure, `Reader::next` leaves the current field, group and row for
[Import](../../../zdf_pq/src/ZdfPq.cc) to copy into `LoadReport`. Stop
submitting rows and drain the active writer before completion. Rows
already accepted stay in the store.

### Encode once and compress the V1 body

```text
frame scan → existing PLAIN encoder → column values and definition levels
                                      │
              required body = values  │
              optional body = length + levels + values
                                      ↓
             Raw spans  or  Snappy block  or  Zstd frame
                                      ↓
         plain page header + stored body → temporary file
         chunk metadata → group totals → footer → sync → close → rename
```

A [Zdf series block](../../../zdf/src/ZdfTypes.hh) holds up to 4 KiB.
The scan decodes rows before export. For example, 1,024 timestamps take
8 KiB as PLAIN INT64 values. Keep the current maximum of 1,024 rows per
group and the 4 MiB estimate across columns that reduces the group size
to as few as one row. A [catalog constant](../../../zdf/README.md#opening-a-dataframe)
can still be large. Check its encoded size before copying a string into
export storage. Check the finished body again after flushing the last
definition run.

Follow the [V1 layout](https://parquet.apache.org/docs/file-format/data-pages/)
and [compression rules](https://parquet.apache.org/docs/file-format/data-pages/compression/).
A required page contains only values. For optional columns the four-byte
little-endian length counts the encoded definition levels alone. Include
that length, the levels and all present values in the body, even when
every value is null. Keep the compact page header outside compression.

* **Raw** — Write the header and original spans with `ZiFile::writev`.
  The level length may share the header's physical buffer if the writer
  captures the exact header length before appending it. Count it once
  as body data. Allocate no compression scratch.
* **Snappy and Zstd** — Borrow required values directly. Gather optional
  bodies once into a reusable `WriteBytes` array. Size a second array
  with `snappy_max_compressed_length` or `ZSTD_compressBound`. Check the
  Zstd bound for errors. Call `snappy_compress` or `ZSTD_compressCCtx`
  with the library's default Zstd level and a context reused by this
  export. Check status or `ZSTD_isError` before using the result.
  Write just the header and the returned bytes. Use one compression
  operation per page without extra framing or a fallback to Raw.

Both arrays use the existing tagged [ZtArray](../../../zt/src/ZtArray.hh)
storage. Clear owned lengths before growth and reuse capacity across
columns and groups. Each export retains at most one gathered body and
one codec output buffer sized for the largest input it has seen, plus
the Zstd context when selected. Release them with the export, including
on failure. A codec bound can exceed 64 MiB. Apply the limit to the
expanded input before compression and the actual result afterward.
Compare wide lengths before converting to signed page fields.

### Count bytes and publish once

The writer emits one data page per column per group. Let H be the final
serialized header length, U the expanded body length and S the stored
body length. Compute H after writing both sizes because compact integer
widths vary. Follow the [Parquet metadata definitions](https://github.com/apache/parquet-format/blob/master/src/main/thrift/parquet.thrift#L861-L887).

| Location | Value |
| --- | --- |
| Page header fields 2 and 3 | U and S, excluding H |
| Column metadata fields 4 and 5 | Wire codec and row count including nulls |
| Column metadata fields 6 and 7 | H + U and H + S |
| Column metadata field 9 | File offset of the page header before writing |
| Row group field 2 | Sum of H + U across all columns |
| Next file offset | Previous offset + H + S after successful write |

Have `page` supply the expanded chunk total to `flushGroup`. Keep using
the file offset difference for the stored total. Accumulate both in
64-bit arithmetic and preserve the signed file offset checks. An empty
scan writes the footer without a group or a codec allocation.

Keep all work on the existing scan and completion paths. A full group
can fail in `append`, and a partial group can fail in `complete`. Propagate
one structured error through the existing [error path](../../../docs/framework.md#errors-and-events)
in either case. Include the column and codec for compression errors.
Only rename after the last group, footer, sync and close succeed.
`finish` closes and removes any temporary output before invoking the
moved callback once. No worker, queue, lock or timer is added.

## Alternatives Considered

### Keep Raw as the default

Raw avoids compression work but leaves four-argument calls writing
uncompressed data. **Rejected by author** because Snappy is the required
default. Raw remains an explicit choice.

### Use Apache Parquet in production

Apache could handle page compression and metadata together. Adopting it
would require shipping a full Parquet implementation with the adapter
and integrating its reader and writer with Zdf's existing conversion
and memory limits.

**Rejected by author** because the existing V1 encoder and page reader
can use the two codec libraries directly. Keeping Apache in the
[independent peer](../../../zdf_pq/interop/README.md) also gives the
tests a separate implementation to check Zdf's output.

### Allow exports above the reader's page limit

Keeping the previous writer range would allow large single values for
other Parquet consumers. Even a highly compressed result could have
an expanded body too large for Zdf to read.

**Rejected by author** in [decision 1](#open-questions). An export that
exceeds either body limit must fail before replacing the destination.

## Detailed Implementation Plan

Work through this list in order. Links are relative to this phase. Reuse
the configured Clang Debug Parquet build. Batch changes and verify at
each handoff. The production changes stay within the adapter and its
dependency setup. No schema, storage, network or timer changes are needed.

| Stage | Action | Paths from repository root |
| --- | --- | --- |
| 1 | Create | `packaging/dependencies/windows-snappy.json` |
| 1 | Modify | `cmake/ZDependencies.cmake`, `scripts/setup-deps`, `scripts/setup-windows-tools.ps1`, `packaging/debian/Debian.cmake`, `packaging/LinuxSDK.cmake` |
| 1 | Modify | `zdf_pq/src/CMakeLists.txt`, `zdf_pq/src/ZdfPqWire.hh`, `zdf_pq/src/ZdfPqRead.cc`, `docs/dependencies.md`, `docs/zconfig.md` |
| 1 | Modify | `zdf_pq/test/CMakeLists.txt`, `zdf_pq/test/ZdfPqTestData.hh`, `zdf_pq/test/ZdfPqWireTest.cc`, `zdf_pq/test/ZdfPqLoadTest.cc` |
| Both | Modify | `zdf_pq/interop/zdfpqpeer.cc`, `zdf_pq/README.md`, `zdf_pq/interop/README.md` |
| 2 | Modify | `zdf_pq/src/ZdfPq.hh`, `zdf_pq/src/ZdfPqWrite.cc`, `zdf_pq/itest/zdfpqpersistencetest.cc`, `zdf_pq/itest/README.md`, `arc/zdf/010_snappy/index.md` |

### Stage 1 · Read Snappy before changing the save default

1. **Resolve the production dependency.** Modify
   [cmake/ZDependencies.cmake](../../../cmake/ZDependencies.cmake) to add
   `pkg-config` and `snappy` for resolved `df_pq` components. Require
   imported global target `PkgConfig::ZSnappy` for module `snappy`.
   Modify [src/CMakeLists.txt](../../../zdf_pq/src/CMakeLists.txt) to add
   the private link and list `snappy` alongside `libzstd` in
   `PC_REQUIRES_PRIVATE`. Leave the existing interop-only `parquet`
   selection in [ResolveBuild.cmake](../../../cmake/ResolveBuild.cmake)
   intact. There is no optional codec mode.
2. **Provision Linux builds.** Modify [setup-deps](../../../scripts/setup-deps)
   in all three paths. Probe `snappy` via pkg-config. Use
   [libsnappy-dev](https://packages.debian.org/trixie/amd64/libsnappy-dev/filelist)
   on Debian/Ubuntu, [snappy-devel](https://packages.fedoraproject.org/pkgs/snappy/snappy-devel/)
   on Fedora/RHEL, [snappy](https://archlinux.org/packages/extra/x86_64/snappy/files/)
   on Arch and `snappy-devel` on openSUSE. Request `snappy` in the prefix installer.
   Add `dev_snappy` for `libsnappy-dev` to
   [Debian.cmake](../../../packaging/debian/Debian.cmake) and `dep_snappy`
   for Arch `snappy` and RPM `pkgconfig(snappy)` to
   [LinuxSDK.cmake](../../../packaging/LinuxSDK.cmake). Let the resolved
   requirements drive SDK dependencies and retain runtime library discovery.
3. **Provision Windows builds.** Modify
   [setup-windows-tools.ps1](../../../scripts/setup-windows-tools.ps1)
   to probe `snappy` in `Use-ZInstalledSdk` and call `Install-ZSdk` for
   Snappy only on that requirement. Create
   `../../../packaging/dependencies/windows-snappy.json` using the
   [SQLite lock layout](../../../packaging/dependencies/windows-sqlite.json).
   Pin the [MSYS2 UCRT64 package](https://packages.msys2.org/packages/mingw-w64-ucrt-x86_64-snappy)
   `mingw-w64-ucrt-x86_64-snappy-1.3.1-1-any.pkg.tar.zst` with published
   SHA-256 `a4037212ff1e8a4c12af0b7b5443d3abb46ca7e30849a45160db90add74b54c8`.
   Verify the payload against the digest and check for `snappy-c.h`,
   `snappy.pc`, the import library and DLL. Keep this out of the
   foundation lock so unrelated components do not fetch Snappy.
4. **Extend the reader.** Modify [ZdfPqWire.hh](../../../zdf_pq/src/ZdfPqWire.hh)
   to share the three wire IDs, `MaxPage` and a simple `size <= MaxPage`
   check for nonnegative byte counts. Keep PLAIN independent of Raw. Modify
   [ZdfPqRead.cc](../../../zdf_pq/src/ZdfPqRead.cc) to include
   `snappy-c.h`, remove the local duplicates and implement the footer
   and unpack changes above. Preserve the header look-ahead, Raw direct
   read, lazy Zstd decoder, dictionary accounting and row error path.
   Leave conversions and writer draining in `ZdfPq.cc` unchanged.
5. **Test Snappy reads and error handling.** Modify
   [test/CMakeLists.txt](../../../zdf_pq/test/CMakeLists.txt) to link both
   existing tests directly to Snappy. The wire test compiles the reader
   privately and both tests generate compressed data.
   * In [ZdfPqTestData.hh](../../../zdf_pq/test/ZdfPqTestData.hh), keep the
     independent numeric metadata and existing fixtures. Add a mixed file
     with a Snappy symbol dictionary and indices, Zstd signal and Raw
     timestamps in group 0. Swap the symbol and signal codecs in group 1
     and keep timestamps Raw. Store one codec per chunk and reuse it for
     the dictionary, data and footer.
   * In [ZdfPqWireTest.cc](../../../zdf_pq/test/ZdfPqWireTest.cc), compare
     all cells through end of input. Keep the existing dictionary budget
     regression. Check the shared page limit once using counts alone.
     Accept 64 MiB and reject 64 MiB plus one byte.
   * In [ZdfPqLoadTest.cc](../../../zdf_pq/test/ZdfPqLoadTest.cc), use one
     corrupt Snappy block. Set the group 0 signal to Snappy and corrupt
     only its second page. Require one fatal completion identifying
     `signal`, group 0, row 2, with two rows submitted and completed.
6. **Read externally produced files.** In
   [zdfpqpeer.cc](../../../zdf_pq/interop/zdfpqpeer.cc), write the existing
   `late` file with Snappy and keep Zstd for the others. Retain V1 and
   symbol-only dictionaries. Confirm the codec and dictionary in the
   generated footer. Reuse the mixed import and reopened-row checks in
   [zdfpqpersistencetest.cc](../../../zdf_pq/itest/zdfpqpersistencetest.cc).
   The exporter still writes Raw at this handoff.
7. **Document the dependency and read support.** Update
   [dependencies.md](../../../docs/dependencies.md) to distinguish
   required Snappy for `df_pq`, existing Zstd and the optional peer.
   Update [zconfig.md](../../../docs/zconfig.md) with Linux setup and the
   Windows steps below. Update the [adapter README](../../../zdf_pq/README.md) and
   [peer README](../../../zdf_pq/interop/README.md) with read coverage,
   page limits and fixture selection.

**Stage 1 acceptance.** Run the verification procedure below. Confirm
that `df` stays free of Snappy, `df_pq` needs both codecs, and only the
interop selector adds Apache. Check the generated `ZdfPq.pc` and dynamic
dependencies. All read cases and existing Raw saves must pass. Resolve
guideline findings before changing the API.

### Stage 2 · Select a codec and publish a complete file

8. **Expose and carry the application choice.** Modify
   [ZdfPq.hh](../../../zdf_pq/src/ZdfPq.hh) to include `ZtEnum.hh`
   directly, declare the enum and document the default, scope and
   callback contract. Modify [ZdfPqWrite.cc](../../../zdf_pq/src/ZdfPqWrite.cc)
   to define the enum map, update the sole save definition and translate
   the selection. Pass the validated ID into the existing `Export`
   lifetime. Preserve the existing frame reference and scan callbacks.
   For an invalid choice, move `done` into a work item posted with
   `store.run(store.shard(key), …)` and return before opening the frame
   or creating a file. Document in the header that an invalid choice
   delivers one `SaveResult` error on the frame shard.
9. **Write and measure each page.** In the same writer, retain the column
   encoders and row grouping. Check variable-width lengths including the
   string prefix before copying. Use the shared page limit in the final
   body checks. Split body preparation from header serialization inside
   `Export::page`. Use the [codec paths](#encode-once-and-compress-the-v1-body)
   above. Initialize the Zstd context on first use, handle creation failure
   and free it in the destructor. Keep the gathered and compressed arrays
   on `Export`, outside `ExportColumn`. Return the expanded chunk size
   in bytes (`H + U`) with the page result. Change `flushGroup` to emit the
   [separate totals](#count-bytes-and-publish-once), retaining the original
   file position for each chunk. Remove the hard-coded uncompressed ID.
   Never publish partial groups after an error.
10. **Exercise the public save API.** Extend the existing
    [persistence driver](../../../zdf_pq/itest/zdfpqpersistencetest.cc)
    with one 2,049-row native frame. Use required IDs and timestamps,
    a repeated constant, alternating nulls, an all-null optional column,
    signed zero and deterministic high-entropy integers.
    * Save the same frame with a four-argument call and explicit Raw,
      Zstd and Snappy calls. Use distinct paths and reload namespaces.
      Check row counts, types, values and nulls after SQLite reopen.
    * Pass `Compression::N` over a known good output. Verify one error
      callback on the frame shard using `store.invoked(shard)`. Confirm
      the file is unchanged and reopens in the next process. Retain the
      existing integer overflow and AAPL checks.
    * In the [Apache peer](../../../zdf_pq/interop/zdfpqpeer.cc), read
      each file normally. Compare typed values and nulls against the
      expected rows. Require group sizes of 1,024, 1,024 and 1.
      Check each chunk's footer metadata against the expected codec
      and group row count, including nulls. Require contiguous data
      offsets starting at byte 4, advancing by each stored chunk size.
      Check that expanded chunk sizes sum to the group's byte total.
      Raw sizes must match. For Snappy and Zstd, check that the selected
      codec remains in use even when a small chunk grows.
11. **Document codec selection and testing.** Update the
    [adapter README](../../../zdf_pq/README.md) with the four call forms,
    required rebuild, Snappy default and file limits. Describe the save
    cases in the [persistence README](../../../zdf_pq/itest/README.md)
    and the metadata and value checks in the
    [peer README](../../../zdf_pq/interop/README.md). Record results
    and pending platform checks in the [phase index](index.md).

### Verification at each handoff

Use [Z's build guidance](../../../docs/build.md) and
[test procedures](../../../docs/testing.md). In `build/zdf-parquet-config`,
confirm that `zdf_pq` is selected in `Z_TEST_MODULES`,
`Z_INTEGRATION_MODULES` and `Z_INTEROP_MODULES`. Preserve the existing
compiler, flags and build directories. From the repository root, check
the resolved requirements and require all three suites in the CTest
listing before the stage 1 build.

```sh
cmake -DZ_COMPONENTS=df -P cmake/ResolveBuild.cmake
cmake -DZ_COMPONENTS=df_pq -P cmake/ResolveBuild.cmake
cmake -DZ_COMPONENTS=df_pq -DZ_INTEROP_MODULES=zdf_pq -P cmake/ResolveBuild.cmake
pkg-config --modversion snappy libzstd parquet
ctest --test-dir build/zdf-parquet-config -N -L '^zdf_pq-(unit|integration|interop)$'
```

Set `ZDF_PQ_AAPL` to the absolute local file after checking the
[pinned SHA-256](../006_parquet/mapping.md). Require the 846-row cases
in the logs. From the repository root at both handoffs run the following.

```sh
b=build/zdf-parquet-config
cmake --build "$b" --target zdf_pq-unit-tests zdf_pq-integration-tests zdf_pq-interop-tests
ctest --test-dir "$b" -L '^zdf_pq-(unit|integration|interop)$' --output-on-failure
scripts/zverify --module zdf_pq
scripts/zverify arc/zdf/010_snappy/plan.md
```

Check the changed build scripts and documentation with `scripts/zverify`
as well. Inspect each finding against the [audit rules](../../../skills/audit/SKILL.md),
[declarations](../../../docs/cpp.md#enums), [naming](../../../docs/style.md#naming),
[storage](../../../docs/framework.md#storage-and-lifetime) and
[callback lifetime](../../../docs/io.md#lifetime). Repair confirmed
violations and repeat affected checks before handoff. Record the actual
platform and fixture coverage. Native Windows execution remains separate
from this Linux configuration.

Treat Debug timings as diagnostic. Record compiler, CPU, affinity and
heap settings. List matching Release comparisons and Clang ASan and
LSan runs as pending unless separately verified. Preserve the configured
build for both handoffs.

**Stage 2 acceptance.** Rebuild the configured consumers after the API
change. Check that both persistence executables link the new save
symbol and no legacy overload remains. Include the existing Zdf
regression targets at the final milestone.

```sh
cmake --build "$b" --target zdf-unit-tests zdf-integration-tests zdf-examples
ctest --test-dir "$b" -L '^zdf-(unit|integration)$' --output-on-failure
valgrind --error-exitcode=99 --leak-check=full --errors-for-leak-kinds=definite,indirect \
  "$b/bin/ZdfPqWireTest"
```

Require all suites to run and pass, with no invalid accesses or definite
or indirect leaks. Use Valgrind earlier only to investigate corruption.

For a lightweight comparison, time the three explicit saves in step 10
with `Zm::monotonicNS()` from submission through completion. Record
elapsed time and file size alongside the Raw baseline in the test log.
These single-run observations have no pass threshold.

### Windows zconfig and Snappy

In stage 1, document the native Windows path alongside `zconfig.sh`.
[zconfig.ps1](../../../zconfig.ps1#L116-L142) already forwards the
selection to [setup-windows-tools.ps1](../../../scripts/setup-windows-tools.ps1#L646-L659).
Use the shared resolver for direct and test-driven `df_pq` selection.
Keep the existing command line. A plain `df` build must not request
Snappy. Only `--interop-modules zdf_pq` adds the Apache peer.

For `snappy`, reuse a compatible installed UCRT64 SDK through pkg-config
or install the pinned package from step 3. Use the existing
[SDK path setup](../../../scripts/setup-windows-tools.ps1#L93-L101)
to expose `snappy.pc`, `libsnappy.dll.a` and the runtime `libsnappy.dll`
to configuration, linking and test execution.

On native Windows, check the production dependency and unit suite
without installing the Apache peer. Run from the repository root.

```powershell
.\zconfig.ps1 --non-interactive --components df_pq --test-modules zdf_pq --build-dir build/snappy-win
cmake --build build/snappy-win --target zdf_pq-unit-tests
ctest --test-dir build/snappy-win -L '^zdf_pq-unit$' --output-on-failure
```

Record whether setup reused or provisioned Snappy and whether the
tests loaded the DLL. Keep native execution pending until run on Windows.

---

*Drafted with EGM*
