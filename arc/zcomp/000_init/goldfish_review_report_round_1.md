# Goldfish review resolutions

Status: resolved

[Zcomp plan](plan.md) · Stage 9 · Round 1 · Reviewed draft f66fba75970d

The author accepted 28 findings, including amended remedies, and declined
four proposed checks. No items remain contested, escalated or unaddressed.
The [original findings](implementation_readiness_report_round_1.md) retain the
reviewers’ reasoning and original line numbers. The links below point to
the revised sections of the plan. This records author decisions only.

## Decisions by finding

### implementation-readiness-1-1 · Protect the LZ4 bound before calling C

**🔴 Blocker** · [LZ4 Frame](plan.md#2-import-lz4-frame-and-exchange-complete-frames)

**Accepted** — Use a checked 64-bit ceiling with a shift and mask before either LZ4 encode path. Test the boundary through sizing alone.

### implementation-readiness-1-2 · Close the source and edit manifest

**🔴 Blocker** · [LZ4 Frame](plan.md#2-import-lz4-frame-and-exchange-complete-frames)

**Accepted** — Use the pinned input lists and transitive header inventory. Extract only the required C paths and adapt each implementation to Z standards.

### codebase-details-1-1 · Windows SDK packaging would reject the plugin DLLs

**🔴 Blocker** · [Snappy and loader](plan.md#1-load-snappy-and-round-trip-a-byte-span)

**Accepted** — Use prefix-free Windows module DLLs, preserve the existing linkable-library checks and add standalone verification for the common SDK.

### codebase-details-1-2 · Limit the block count for the LZ4 encoder

**🔴 Blocker** · [LZ4 Frame](plan.md#2-import-lz4-frame-and-exchange-complete-frames)

**Accepted** — Apply the same block-count check as implementation-readiness-1-1 to both sizing and compression.

### implementation-readiness-1-3 · Specify portable outcomes

**🟡 Major** · [Snappy and loader](plan.md#1-load-snappy-and-round-trip-a-byte-span)

**Accepted** — Return actual counts, including zero, or a negative error. Specify frame, dictionary, checksum and capacity outcomes. Heap exhaustion follows `ZmHeapFail`.

### implementation-readiness-1-4 · Define the exported enum maps

**🟡 Major** · [Snappy and loader](plan.md#1-load-snappy-and-round-trip-a-byte-span)

**Accepted** — Define the ordinal `Kind` map in the common library. Negative operation errors are signed constants. The status object has been removed.

### implementation-readiness-1-5 · Prove independent component selection

**🟡 Major** · [Deployment](plan.md#4-configure-and-document-zcomp)

**Accepted** — Record the base revision and use separate clean jobs for core, single-plugin and combined selections.

### implementation-readiness-1-6 · Make peer exchange and performance runs reproducible

**🟡 Major** · [Snappy and loader](plan.md#1-load-snappy-and-round-trip-a-byte-span)

**Accepted** — Pin the peer revisions and specify exchange commands, data sets and separate Release benchmarks.

### implementation-readiness-1-7 · Make allocation attempts observable

**🟡 Major** · [Verification](plan.md#verification-plan)

**Declined** — Inspect initialization and call paths in source. Omit allocation counters, injected attempts and object scans.

### implementation-readiness-1-8 · Define installed discovery and licensing

**🟡 Major** · [Deployment](plan.md#4-configure-and-document-zcomp)

**Accepted** — Publish common-library discovery metadata, load plugins by path and install each port’s attribution and license separately.

### implementation-readiness-1-9 · Isolate first-load order

**🟡 Major** · [Zstandard](plan.md#3-import-zstandard-and-exchange-complete-frames)

**Declined** — Enforce one visible C factory per plugin in the source and build definitions. Use ordinary real-module calls without permutations of load order.

### codebase-details-1-3 · Name the write boundary at every handoff

**🟡 Major** · [Handoffs](plan.md#detailed-design-and-implementation-plan)

**Accepted** — List the files created and modified at each handoff and keep generated outputs in the build directory.

### codebase-details-1-4 · Exercise enum symbols from an installed consumer

**🟡 Major** · [Snappy and loader](plan.md#1-load-snappy-and-round-trip-a-byte-span)

**Accepted** — Exercise the common library’s kind mappings in both directions from the installed sample.

### codebase-details-1-5 · Specify work layout and initialization

**🟡 Major** · [Snappy and loader](plan.md#1-load-snappy-and-round-trip-a-byte-span)

**Accepted** — Give each single-threaded instance aligned, named heap storage at initialization and release it at finalization. Callers supply only the input and output spans.

### codebase-details-1-6 · Handle frame flags and status outcomes explicitly

**🟡 Major** · [LZ4 Frame](plan.md#2-import-lz4-frame-and-exchange-complete-frames)

**Accepted** — Preserve optional size presence, check actual counts, handle skipped frames per format and spell out negative errors.

### codebase-details-1-7 · Keep independent peers explicit and runnable

**🟡 Major** · [Snappy and loader](plan.md#1-load-snappy-and-round-trip-a-byte-span)

**Accepted** — Make peer-dependent roles explicit. Build the independent C peers separately and provide their paths through the selected test build.

### codebase-details-1-8 · Register each test and fixture variant

**🟡 Major** · [Snappy and loader](plan.md#1-load-snappy-and-round-trip-a-byte-span)

**Accepted** — Register per-codec units and the real loader and interop drivers. Check module setup failures in source and omit synthetic plugins.

### codebase-details-1-9 · Separate instrumented and shipping objects

**🟡 Major** · [Zstandard](plan.md#3-import-zstandard-and-exchange-complete-frames)

**Declined** — Use production sources throughout. Source inspection covers allocation paths without creating instrumented variants.

### codebase-details-1-10 · Check SDK metadata and both consumer modes

**🟡 Major** · [Deployment](plan.md#4-configure-and-document-zcomp)

**Accepted** — Generate the common library’s pkg-config file and CMake target. Exercise both discovery modes with relocated plugins.

### codebase-details-1-11 · Test each build and suite separately

**🟡 Major** · [Deployment](plan.md#4-configure-and-document-zcomp)

**Accepted** — Run each suite separately and isolate packaging jobs. Remove direct application use of system `libzstd` in coordination with its last consumer. Leave the MinGW BFD dependency unchanged.

### codebase-details-1-12 · Measure comparable implementations

**🟡 Major** · [Verification](plan.md#verification-plan)

**Accepted** — Compare the ports with independently built, pinned C baselines under matching conditions. Record reserved workspace, output size and timing.

### style-1-1 · Separate local checks from isolated builds

**🟡 Major** · [Deployment](plan.md#4-configure-and-document-zcomp)

**Accepted** — Keep the active local build settings and run clean component selections in native CI.

### style-1-2 · State the baseline for each short span

**🟡 Major** · [Verification](plan.md#verification-plan)

**Accepted** — Use the encoder bound and actual decoded length as distinct capacity baselines. Retry after a capacity failure.

### style-1-3 · Identify the comparison bytes

**🟡 Major** · [Verification](plan.md#verification-plan)

**Accepted** — Compare recovered bytes and the decoded length with the original input in each direction.

### style-1-4 · Use repository filenames in both test directories

**🟡 Major** · [Snappy and loader](plan.md#1-load-snappy-and-round-trip-a-byte-span)

**Accepted** — Use lowercase filenames under `itest` and `interop`. The independent driver uses a C++ translation unit around C engines.

### implementation-readiness-1-10 · Normalize test fixture paths

**🟢 Nit** · [Snappy and loader](plan.md#1-load-snappy-and-round-trip-a-byte-span)

**Accepted** — Use lowercase integration and interoperability source filenames consistently. Keep the unit test filename in Z class style.

### style-1-5 · Distinguish size from alignment

**🟢 Nit** · [Snappy and loader](plan.md#1-load-snappy-and-round-trip-a-byte-span)

**Accepted** — Distinguish workspace size from alignment inside the plugin. Reserve the Snappy table as 16-bit entries and check the LZ4 layout at initialization.

### style-1-6 · Explain LZ4 defaults and completion

**🟢 Nit** · [LZ4 Frame](plan.md#2-import-lz4-frame-and-exchange-complete-frames)

**Accepted** — Explain the LZ4 heap-mode default, frame completion and progress. Include the checked expansion bound when content size is absent.

### style-1-7 · Turn the block description into a check

**🟢 Nit** · [LZ4 Frame](plan.md#2-import-lz4-frame-and-exchange-complete-frames)

**Declined** — Exercise valid LZ4 frames, including stored blocks. Omit the additional negative raw-block fixture.

### style-1-8 · Move the single-frame instruction

**🟢 Nit** · [Zstandard](plan.md#3-import-zstandard-and-exchange-complete-frames)

**Accepted** — State the single-frame guarantee on the Zstandard encoder and whole-sequence behavior on the decoder.

### style-1-9 · Name the tests that load plugins

**🟢 Nit** · [Verification](plan.md#verification-plan)

**Accepted** — Identify exactly which programs load plugins by path and which tests use a single implementation directly.

### style-1-10 · Tie checks to observable evidence

**🟢 Nit** · [Verification](plan.md#verification-plan)

**Accepted** — Record comparable Release settings and timing. Omit repeated-run investigation, binary inspection and source or package license audits. Preserve all attribution and distribution requirements.
