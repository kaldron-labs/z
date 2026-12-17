# Implementation readiness review

This report describes the original draft. See the [author decisions](goldfish_review_report_round_1.md) for the revisions. The verdict and line numbers below apply only to the reviewed draft.

[Zcomp plan](plan.md#detailed-design-and-implementation-plan) · Stage 9 · Round 1 · Lines 259–518 · Draft f66fba75970d

**Not ready for implementation.** Four blocker findings reduce to three distinct issues. The two LZ4 bound findings describe the same calculation. The other two concern the import manifest and the Windows SDK packaging contract.

4 blocker findings, 21 major findings and 7 nits. These counts preserve each reviewer’s findings, including overlaps.

All three reviewers completed in separate fresh contexts. Implementation readiness and codebase details used the Implementation Readiness Standard. Style used its own rubric. The baseline included 20 linked workspace files and [eight approved external references](review_sources/sources.md).

## Checks behind the verdict

- **LZ4 size limit** — Both technical reviewers flagged the same narrowing. I built unmodified LZ4 at `ebb370ca83af193212df4dcbadcc5d87bc0de2f0` in temporary storage with Clang and called `LZ4F_compressFrameBound` with independent 64 KiB blocks and no optional fields. The query used no corresponding input buffers.

| Input length in bytes | Returned bound in bytes |
| ---: | ---: |
| 281474976645120 | 281492156514323 |
| 281474976645121 | 281474976645144 |
| 281474976710656 | 23 |

- **Import scope** — The saved GitHub directory listings cannot establish transitive includes. I ran dependency scans against the pinned Zstandard source with Linux Clang and MinGW GCC. Both yielded the same 34 upstream headers before porting. This does not establish native ARM or Windows runtime behavior.
- **Packaging** — The Windows staging conflict follows from the [import-library check](../../../packaging/windows/package-sdk.ps1#L64-L73). It has not been exercised on a native Windows build.
- **Overlaps** — Treat implementation-readiness-1-1 and codebase-details-1-2 as one fix. Merge the inventory, enum, role selection, instrumentation, naming and packaging proposals by topic. Preserve the original ratings below. The review concerns the proposed design. No Zcomp implementation exists to test.

## Findings by severity

### implementation-readiness-1-1 · Protect the LZ4 bound before calling C

**🔴 Blocker** · [Line 363](plan.md#2-import-lz4-frame-and-exchange-complete-frames) · LZ4 Frame

“Use matching preferences” misses an intermediate narrowing in `LZ4F_compressBound_internal` (upstream lines 392–402). With 64 KiB blocks and a 32-bit unsigned count, 2^48 input bytes become 2^32 blocks, which narrow to zero. A final size check cannot recover the discarded bits.

### implementation-readiness-1-2 · Close the source and edit manifest

**🔴 Blocker** · [Lines 343-407](plan.md#2-import-lz4-frame-and-exchange-complete-frames) · LZ4 Frame

“The required private headers” defers the Zstandard import list. Removing LZ4 HC calls alone leaves the omitted `lz4hc.h` include and HC types, constants and dispatch in the frame source. Private entry points and heap suppression sites are unspecified. The engineer must choose the file boundary and design the C interface. A missing header or retained HC reference can break the first build.

### codebase-details-1-1 · Windows SDK packaging would reject the plugin DLLs

**🔴 Blocker** · [Lines 282-288](plan.md#1-load-snappy-and-round-trip-a-byte-span) · Snappy and loader

The packet naming convention yields `libZcomp_<codec>.dll`, but lines 426–433 omit import libraries. The Windows SDK script checks every `libZ*.dll` for one. Its verifier also requires HTTP. An otherwise loadable plugin would fail the staging check. A standalone codec SDK cannot satisfy the current verifier’s unconditional HTTP requirement.

### codebase-details-1-2 · Limit the block count for the LZ4 encoder

**🔴 Blocker** · [Lines 361-363](plan.md#2-import-lz4-frame-and-exchange-complete-frames) · LZ4 Frame

The matched preference requirement does not cover the private unsigned block counters. Both the full count and an added partial block can wrap before the public bound is returned.

### implementation-readiness-1-3 · Specify portable outcomes

**🟡 Major** · [Lines 271-322](plan.md#1-load-snappy-and-round-trip-a-byte-span) · Snappy and loader

The common API lists statuses without precedence or mappings for the cases at lines 364–373, 412–416 and 471. Skipped frames, dictionary requirements, invalid headers and simultaneous capacity failures could behave differently between plugins. The plan also needs to account for structured Z errors.

### implementation-readiness-1-4 · Define the exported enum maps

**🟡 Major** · [Lines 271-273](plan.md#1-load-snappy-and-round-trip-a-byte-span) · Snappy and loader

The implementation step assigns only loading and binding to `Zcomp.cc`. The `ZtEnumNS` declarations refer to out-of-line mappings. A plain round trip does not exercise those symbols.

### implementation-readiness-1-5 · Prove independent component selection

**🟡 Major** · [Lines 440-460](plan.md#4-configure-and-document-zcomp) · Deployment

The full role selection at lines 290–296 and 478–490 can pull in all implemented plugins. The change audit also has no declared baseline. Such a build cannot demonstrate a core-only installation or expose accidental dependencies. The import commit is unrelated to future local changes.

### implementation-readiness-1-6 · Make peer exchange and performance runs reproducible

**🟡 Major** · [Lines 335-339](plan.md#1-load-snappy-and-round-trip-a-byte-span) · Snappy and loader

The peer and comparison instructions at lines 474–475 omit pinned inputs, acquisition, protocol, benchmark targets and measurement rules. Different native libraries, peer settings or startup costs would make results incomparable.

### implementation-readiness-1-7 · Make allocation attempts observable

**🟡 Major** · [Lines 465-472](plan.md#verification-plan) · Verification

The single C test file cannot by itself observe C++ new, Z heap use or the difference between instrumented and shipping objects (also lines 404–407, 508–511). An allocator call that fails or is paired with a free would evade a net allocation check. `ZmHeapMgr::trace` is debug-only.

### implementation-readiness-1-8 · Define installed discovery and licensing

**🟡 Major** · [Lines 426-447](plan.md#4-configure-and-document-zcomp) · Deployment

“Verify” leaves the plugin discovery contract, relocated install paths, dual consumer modes, Windows test invocation and license metadata unresolved. The installed CMake template recognizes only target-backed libraries and named packet plugins. Linux SDK metadata lacks an LZ4 BSD-2-Clause branch.

### implementation-readiness-1-9 · Isolate first-load order

**🟡 Major** · [Lines 421-422](plan.md#3-import-zstandard-and-exchange-complete-frames) · Zstandard

“Vary the order” does not require a new process for each order (also lines 380 and 476). Already invoked modules stay resident. Loading them again in the same process leaves the initial symbol order intact.

### codebase-details-1-3 · Name the write boundary at every handoff

**🟡 Major** · [Lines 261-308](plan.md#detailed-design-and-implementation-plan) · Handoffs

The task list lacks a complete per-slice inventory, including headers, notices, scripts, performance sources and outputs at lines 324–475. The version used to locate the Snappy source does not define the verification baseline.

### codebase-details-1-4 · Exercise enum symbols from an installed consumer

**🟡 Major** · [Lines 271-276](plan.md#1-load-snappy-and-round-trip-a-byte-span) · Snappy and loader

The common library implementation list omits the enum map definitions. External name and lookup calls can fail to link even if code using only numeric enum values works.

### codebase-details-1-5 · Specify work layout and initialization

**🟡 Major** · [Lines 311-322](plan.md#1-load-snappy-and-round-trip-a-byte-span) · Snappy and loader

The Snappy alignment wording and LZ4 “aligned work” at lines 363–373 omit layout details. Under-aligned work or stale context fields can break a call at exactly the advertised capacity.

### codebase-details-1-6 · Handle frame flags and status outcomes explicitly

**🟡 Major** · [Lines 364-373](plan.md#2-import-lz4-frame-and-exchange-complete-frames) · LZ4 Frame

The decode requirements here and at lines 316–322, 412–422 and 471 do not define all status mappings. The LZ4 size value alone cannot distinguish absent from present zero. An incomplete or skippable header may provide no usable block-size ID. A declared zero with nonempty output can escape an implementation that tests only a nonzero size.

### codebase-details-1-7 · Keep independent peers explicit and runnable

**🟡 Major** · [Lines 335-339](plan.md#1-load-snappy-and-round-trip-a-byte-span) · Snappy and loader

“Select peer dependencies only for explicit interoperability tests” omits the role registration, concrete vectors and peer protocol (lines 474, 486–490). Contributor profiles may enable the suite automatically. A benchmark corpus alone does not specify a raw block test.

### codebase-details-1-8 · Register each test and fixture variant

**🟡 Major** · [Lines 324-338](plan.md#1-load-snappy-and-round-trip-a-byte-span) · Snappy and loader

The source names violate casing rules and an original standalone C peer conflicts with repository program guidance. The shared-source test registration is unspecified. A target-name-based source convention cannot identify the common driver, fixture variants or differently named sources at lines 462–467.

### codebase-details-1-9 · Separate instrumented and shipping objects

**🟡 Major** · [Lines 400-407](plan.md#3-import-zstandard-and-exchange-complete-frames) · Zstandard

Lines 354–359 and 472 leave test hooks, HC removal, C++ interception and heap counters unspecified. Debug tracing does not observe a Release build and net live bytes can conceal temporary allocations.

### codebase-details-1-10 · Check SDK metadata and both consumer modes

**🟡 Major** · [Lines 426-445](plan.md#4-configure-and-document-zcomp) · Deployment

SDK license aggregation does not include a selected LZ4 plugin. Relocation behavior and plugin selectors are unspecified. The [archive verifier](../../../packaging/verify-source-archive#L274-L288) builds a sample twice. CMake prefix discovery alone cannot cover both modes.

### codebase-details-1-11 · Test each build and suite separately

**🟡 Major** · [Lines 440-460](plan.md#4-configure-and-document-zcomp) · Deployment

The requested standalone matrix conflicts with the active build. The combined CTest expression at lines 478–490 passes when only one suite exists. Packaging requires a specific Release environment. A foundation development package can also be mistaken for a direct codec dependency.

### codebase-details-1-12 · Measure comparable implementations

**🟡 Major** · [Line 475](plan.md#verification-plan) · Verification

The performance row identifies no executable, sampling procedure or workspace definition. The Snappy interop peer differs from the source being ported. Reserved capacity and peak live usage are different metrics.

### style-1-1 · Separate local checks from isolated builds

**🟡 Major** · [Lines 440-460](plan.md#4-configure-and-document-zcomp) · Deployment

“Only these components” conflicts with “retaining existing selections” in a populated build. An incremental local run cannot prove an isolated installation or cover two native operating systems.

### style-1-2 · State the baseline for each short span

**🟡 Major** · [Line 471](plan.md#verification-plan) · Verification

“One byte short” and “retry immediately” cover failures with different remedies. A decoder has no output bound query. Zero workspace cannot be shortened and more capacity cannot repair bad input.

### style-1-3 · Identify the comparison bytes

**🟡 Major** · [Line 474](plan.md#verification-plan) · Verification

“Compare every byte” leaves the compared buffers unnamed. Independent encoders can produce different valid encodings.

### style-1-4 · Use repository filenames in both test directories

**🟡 Major** · [Lines 324-336](plan.md#1-load-snappy-and-round-trip-a-byte-span) · Snappy and loader

The plan names mixed-case source files under `itest` and `interop` here and at line 464. [The naming rules](../../../docs/style.md#naming) require lowercase repository-owned basenames there.

### implementation-readiness-1-10 · Normalize test fixture paths

**🟢 Nit** · [Lines 325-336](plan.md#1-load-snappy-and-round-trip-a-byte-span) · Snappy and loader

The fixture filenames here and at line 464 use uppercase letters. Repository-owned integration and interoperability files must use lowercase basenames.

### style-1-5 · Distinguish size from alignment

**🟢 Nit** · [Lines 312-315](plan.md#1-load-snappy-and-round-trip-a-byte-span) · Snappy and loader

“32 KiB aligned” could describe alignment. The workspace holds a table of 16-bit entries.

### style-1-6 · Explain LZ4 defaults and completion

**🟢 Nit** · [Lines 352-373](plan.md#2-import-lz4-frame-and-exchange-complete-frames) · LZ4 Frame

The heap switch and the decoder hint lack explicit defaults and completion semantics. The default switch already equals zero and the decoder returns zero on completion.

### style-1-7 · Turn the block description into a check

**🟢 Nit** · [Lines 379-380](plan.md#2-import-lz4-frame-and-exchange-complete-frames) · LZ4 Frame

“A raw block lacks the LZ4 frame header and trailer” is descriptive. It gives the tester no pass criterion.

### style-1-8 · Move the single-frame instruction

**🟢 Nit** · [Lines 409-416](plan.md#3-import-zstandard-and-exchange-complete-frames) · Zstandard

The decoder bullet says “Emit a single frame.” The decoder accepts concatenated frames while the encoder produces one.

### style-1-9 · Name the tests that load plugins

**🟢 Nit** · [Lines 466-467](plan.md#verification-plan) · Verification

“All consumer tests” can imply downstream suites. The scope excludes downstream test runs.

### style-1-10 · Tie checks to observable evidence

**🟢 Nit** · [Lines 475-476](plan.md#verification-plan) · Verification

The plan gives no measurement rule and asks for license files in binaries. Measurements need comparable runs and notice files need archive inspection.

See the [annotated report](goldfish_review_report_round_1.md) for proposed changes.
