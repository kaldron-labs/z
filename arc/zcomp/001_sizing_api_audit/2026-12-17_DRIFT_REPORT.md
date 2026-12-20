# Zcomp drift report

Reviewed commit `4f7cadd95`. Scope covers the Zcomp implementation plan and
port details, both phase records, the module and role READMEs, and the port
manifests. Review reports and source snapshots provide historical evidence.

## arc/zcomp/000_init/plan.md

*   **[High] Missing implementation**: Debian packaging omits the selected codec plugins and their notices.
    *   Design: [plan.md:354](../000_init/plan.md#L354) requires delivery of selected runtime plugins. [docs/build.md:103](../../../docs/build.md#L103) describes packaging selected production components.
    *   Code: [Debian.cmake:51](../../../packaging/debian/Debian.cmake#L51) registers linkable libraries and packet plugins. A Release configuration with `Z_DEBIAN_PACKAGES=ON` and all three Zcomp plugin selectors generated `CPACK_COMPONENTS_ALL` with `runtime-comp` and the foundation components but no `comp_snappy`, `comp_lz4`, or `comp_zstd`.
    *   Priority: A Debian package deployment can install the common API and still fail to load every codec.
    *   Proposed action: Code change

*   **[Medium] Intentional deviation**: Zstandard stages decoded literals and can copy them between scratch and the destination.
    *   Design: [plan.md:44](../000_init/plan.md#L44) calls for direct span-to-span operation with no intermediate output buffers. [port_details.md:52](../000_init/port_details.md#L52) also excludes intermediate payload copies.
    *   Code: [ZcompZsDecompressBlock.cc:97](../../../zcomp/zstd/ZcompZsDecompressBlock.cc#L97) selects the dedicated literal buffer or splits literals between it and the output. [ZcompZsDecompressBlock.cc:235](../../../zcomp/zstd/ZcompZsDecompressBlock.cc#L235) copies and moves the split literal data.
    *   Record: [Zstandard source selection](../../../zcomp/zstd/UPSTREAM.md#local-source-selection) records retention of the original literal workspace.
    *   Priority: The distinction affects how maintainers reason about scratch memory and payload copies in the decode path.
    *   Proposed action: Design correction

*   **[Medium] Intentional deviation**: LZ4 frame completion comes from a whole-frame parser with explicit end-marker checks.
    *   Design: [plan.md:307](../000_init/plan.md#L307) tells implementers to interpret `LZ4F_decompress` status and advance by separate consumed and produced counts.
    *   Code: [ZcompLz4.cc:250](../../../zcomp/lz4/ZcompLz4.cc#L250) advances the source cursor directly and [ZcompLz4.cc:257](../../../zcomp/lz4/ZcompLz4.cc#L257) handles the end marker and checksum.
    *   Record: [LZ4 source selection](../../../zcomp/lz4/UPSTREAM.md#local-source-selection) records the whole-input parser and exact writes.
    *   Priority: Following the old decoder instructions would direct a maintainer toward an entry point and state machine the port does not use.
    *   Proposed action: Design correction

*   **[Low] Intentional deviation**: The Zstandard sizing recipe names the upstream `ZSTD_compressBound` symbol where the private port uses `ZSTD_compressLen`.
    *   Design: [plan.md:333](../000_init/plan.md#L333) names the old sizing entry point.
    *   Code: [ZcompZstd.cc:71](../../../zcomp/zstd/ZcompZstd.cc#L71) calls the renamed function. [zcompreference.cc:77](../../../zcomp/interop/zcompreference.cc#L77) retains the original name for the independent upstream reference.
    *   Record: Commit `4f7cadd95` records the renamed port and its call site.
    *   Priority: The drift is limited to locating the sizing function in the private port.
    *   Proposed action: Design correction

## arc/zcomp/000_init/port_details.md

*   **[Low] Intentional deviation**: LZ4 keeps frame and checksum data in per-call locals. Its named workspace contains the match table.
    *   Design: [port_details.md:49](../000_init/port_details.md#L49) places frame and checksum state in the named workspace. [port_details.md:62](../000_init/port_details.md#L62) calls for initialization and reset of a fast stream.
    *   Code: [ZcompLz4.cc:167](../../../zcomp/lz4/ZcompLz4.cc#L167) declares a table-only workspace. [ZcompLz4.cc:240](../../../zcomp/lz4/ZcompLz4.cc#L240) creates frame state locally and [ZcompLz4.cc:97](../../../zcomp/lz4/ZcompLz4.cc#L97) computes the checksum in one call.
    *   Record: [LZ4 source selection](../../../zcomp/lz4/UPSTREAM.md#local-source-selection) records the specialized block encoder and one-shot checksums.
    *   Priority: The discrepancy changes the expected storage layout but does not affect the installed API.
    *   Proposed action: Design correction

## arc/zcomp/000_init/index.md

*   **[Low] Intentional deviation**: The phase record describes a stock verifier that skips codec plugin directories. The current verifier includes them.
    *   Design: [phase 000 index.md:89](../000_init/index.md#L89) describes the earlier coverage gap and scratch verifier.
    *   Code: [tools/zverify/source:11](../../../tools/zverify/source#L11) lists all three plugin directories and [tools/zverify/source:19](../../../tools/zverify/source#L19) classifies them as library roles.
    *   Record: [phase 001 index.md:8](index.md#L8) records closing the coverage gap.
    *   Priority: The historical wording can be mistaken for the current requirements for running the audit.
    *   Proposed action: Design correction

## zcomp/README.md

*   **[High] Missing implementation**: The Linux installation description also reads as a promise for Debian package installation.
    *   Design: [Zcomp build and install](../../../zcomp/README.md#build-and-install) says Linux installation puts the plugins alongside the common library and each plugin installs its notices.
    *   Code: [ZTargets.cmake:146](../../../cmake/ZTargets.cmake#L146) provides the direct install rule. [Debian.cmake:51](../../../packaging/debian/Debian.cmake#L51) omits all three plugin components from the generated Debian package list, as confirmed by the configured package inventory.
    *   Priority: A reader installing Debian packages can be left without any of the required runtime files.
    *   Proposed action: Code change
