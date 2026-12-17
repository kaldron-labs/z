# Implementation readiness review

[Zcomp plan](plan.md#detailed-design-and-implementation-plan) · Stage 9 · Round 2 · Lines 202–419 · Draft `02112bf3336f`

**Round 2 resolved.** The [author decisions](goldfish_review_report.md)
cover both original blockers. The revised plan limits span lengths to
32 bits and retains encoded-length validation. The author removed the
installed SDK verification proposal.

The table records original reviewer counts, including overlaps. The
findings and line numbers below describe the reviewed draft. They precede
the decision to compile the ported algorithms as C++ and the removal of
staging buffers. The revised plan has not had another independent review.

| Reviewer | Status | Blockers | Major | Nits |
| --- | --- | ---: | ---: | ---: |
| Implementation readiness | Completed | 1 | 7 | 0 |
| Codebase details | Completed | 1 | 8 | 0 |
| Style | Completed | 0 | 2 | 5 |

The three reviewers used fresh contexts. Both technical reviewers applied
the Implementation Readiness Standard. Style used its own rubric. Each
read the full plan, [supplement](port_details.md) at `f1835c9ac2df` and
the [source list](review_sources/sources.md), including all eight saved
pages. The directory snapshots do not contain the full source trees.
The reviewers did not verify native peer builds. The review covers the
implementation and verification sections of the plan.

## Evidence checked during resolution

- **Setup selection.** I ran `cmake -P` on temporary copies of the
  [setup resolver](../../../cmake/ResolveBuild.cmake) on Linux with
  `CMAKE_SYSTEM_NAME` set to each target. Restricting the application
  requirement alone removed `zstd` from Windows setup. Appending it to
  the setup list only for Windows with `binutils` restored the existing
  Windows lists. The separate application rule kept direct users working.
  No Windows installer was run.
- **Zstandard contexts.** With Clang 21 on Linux I built the 23 C units in
  slice 3 from the pinned upstream checkout with the three specified
  feature definitions. The static encoder and decoder required 1,303,576
  and 95,976 bytes respectively in this build. One pair of contexts
  handled seven round trips from zero through 1 MiB. Every nonempty
  payload returned a destination-size error with one byte less space and
  succeeded on retry. A skippable-only frame had a zero bound and decoded
  to zero bytes. This exercise covered unmodified upstream code. The
  proposed port and its cleanup paths remain untested.

| Setup selection | Current `zstd` | Application change alone | With Windows setup rule |
| --- | --- | --- | --- |
| Windows foundation | Present | Missing | Present |
| Windows direct consumer | Present | Present | Present |
| Linux foundation | Present | Absent | Absent |
| Linux direct consumer | Present | Present | Present |

## Findings by severity

### implementation-readiness-2-1 · Pass the expected plugins to the installed sample

**Out of scope** — The proposed installed SDK sample was removed from scope.


### codebase-details-2-1 · Check Snappy lengths before narrowing

**🔴 Blocker** · [Lines 255–266](plan.md#1-load-snappy-and-round-trip-a-byte-span) · Snappy and loader

- **Discrepancy** — The specified Snappy prefix check can accept an unrepresentable length as zero.
- **Rationale** — At the imported revision, the prefix parser accumulates in 32 bits. The body decoder also adds one to a four-byte literal length in 32 bits. A final count check cannot recover an already truncated length.

### implementation-readiness-2-2 · Preserve the Windows BFD setup input

**🟡 Major** · [Lines 376–388](plan.md#4-configure-and-document-zcomp) · Deployment

- **Discrepancy** — Removing `zstd` from `m` changes the Windows installed-tool check that the plan requires preserving.
- **Rationale** — [Windows setup](../../../scripts/setup-windows-tools.ps1#L646-L654) derives the check from the resolver and [can return before provisioning](../../../scripts/setup-windows-tools.ps1#L526). The [inventory](port_details.md#application-dependencies) leaves that path unchanged.

### implementation-readiness-2-3 · Choose one workspace layout for each port

**🟡 Major** · [Lines 270–276, 343–347](plan.md#2-import-lz4-frame-and-exchange-complete-frames) · LZ4 Frame

- **Discrepancy** — The supplement leaves a choice between fixed and sized heaps, permits either combined or separate Zstandard allocations, and makes the fixed LZ4 layout opaque to C++.
- **Rationale** — [Memory guidance](../../../skills/audit/references/memory.md) at lines 72–79 flags fixed-size objects on `ZmVHeap`. The [private ports](port_details.md#codec-workspaces) currently treat the LZ4 size as a runtime query.

### implementation-readiness-2-4 · Distinguish a false size from a short destination

**🟡 Major** · [Lines 293–309, 350–360, 408–409](plan.md#2-import-lz4-frame-and-exchange-complete-frames) · LZ4 Frame

- **Discrepancy** — Error precedence remains ambiguous when a frame declares less output than it produces and fills an exact declared-size destination. The Zstandard bound query has no explicit policy for dictionary IDs.
- **Rationale** — [LZ4 frame decoding](review_sources/lz4frame.html) can leave pending output before checking a size mismatch. The two specified Zstandard sizing calls report frame extent and size.

### implementation-readiness-2-5 · Provide the nondefault frame fixtures

**🟡 Major** · [Lines 311–317, 362–365, 413](plan.md#2-import-lz4-frame-and-exchange-complete-frames) · LZ4 Frame

- **Discrepancy** — The prescribed encoders cannot create all the required fixtures.
- **Rationale** — The [peer command](port_details.md#independent-peers-and-measurement) defines generic encode and decode only. Ordinary single-pass Zstandard compression emits a size.

### implementation-readiness-2-6 · Specify how CI runs the matrix

**Out of scope** — The additional CI matrix was removed. Peer and benchmark commands remain under codebase-details-2-8.


### implementation-readiness-2-7 · Close the private source inventory

**🟡 Major** · [Lines 321–324](plan.md#3-import-zstandard-and-exchange-complete-frames) · Zstandard

- **Discrepancy** — The supplement permits unspecified platform-specific source additions after the ARM scan.
- **Rationale** — [The inventory](port_details.md#file-inventory) leaves the source write boundary open.

### implementation-readiness-2-8 · Apply the build flags to the C objects

**🟡 Major** · [Lines 225–227, 399–401](plan.md#1-load-snappy-and-round-trip-a-byte-span) · Snappy and loader

- **Discrepancy** — The build instructions apply Z options only to adapters.
- **Rationale** — ASan is target-local in [z_target_build_options](../../../cmake/ZTargets.cmake#L27-L33), so separate private C object targets can remain uninstrumented.

### codebase-details-2-2 · Distinguish allowed paths from retained code

**🟡 Major** · [Lines 204–206, 321–341](plan.md#detailed-design-and-implementation-plan) · Handoffs

- **Discrepancy** — The private source allowlist remains open.
- **Rationale** — The [file inventory](port_details.md#file-inventory) describes upstream inputs and allows a reduced set and platform additions after rescanning. It does not require a plan amendment before accepting new paths.

### codebase-details-2-3 · Cover the imported C in the existing sanitizer builds

**🟡 Major** · [Lines 225–227, 399–401](plan.md#1-load-snappy-and-round-trip-a-byte-span) · Snappy and loader

- **Discrepancy** — The plan applies Z build options to the adapter but leaves instrumentation of the separately compiled C objects unspecified.
- **Rationale** — [Build options](../../../cmake/ZTargets.cmake#L27-L33) apply CPU and ASan flags per target. Instrumenting the adapter alone would leave the codec implementation outside the sanitizer check.

### codebase-details-2-4 · Avoid staging a second copy of complete LZ4 input

**🟡 Major** · [Lines 270–276, 304–309](plan.md#2-import-lz4-frame-and-exchange-complete-frames) · LZ4 Frame

- **Discrepancy** — The private layout reserves a 4 MiB input staging buffer per instance despite the complete contiguous input contract.
- **Rationale** — The saved [LZ4 frame code](review_sources/lz4frame.html) at lines 1839–1864 borrows complete blocks directly and stages only partial blocks. With the output buffer, the current layout exceeds 8 MiB before heap rounding.

### codebase-details-2-5 · Reset borrowed Zstandard state on every exit

**🟡 Major** · [Lines 343–360](plan.md#3-import-zstandard-and-exchange-complete-frames) · Zstandard

- **Discrepancy** — The supplement leaves separate versus combined allocations, heap ranges and the private reset implementation open.
- **Rationale** — The [saved Zstandard header](review_sources/zstd-header.html) describes session and parameter resets without guaranteeing removal of all borrowed input and output pointers.

### codebase-details-2-6 · Distinguish Zstandard dictionary IDs from skippable variants

**🟡 Major** · [Lines 350–365](plan.md#3-import-zstandard-and-exchange-complete-frames) · Zstandard

- **Discrepancy** — The Zstandard sizing path does not say how to handle dictionary-bearing frames.
- **Rationale** — [The pinned header](review_sources/zstd-header.html) distinguishes frame extent queries from frame metadata. A skippable frame uses `dictID` for its magic variant.

### codebase-details-2-7 · Carry the selection through both Linux discovery modes

**Out of scope** — The installed selection check was removed with the sample.


### codebase-details-2-8 · Specify the peer build and benchmark invocation

**🟡 Major** · [Lines 392–404, 413–419](plan.md#verification-plan) · Verification

- **Discrepancy** — The job list does not specify how `ZCOMP_PEER_ROOT` reaches CMake through either frontend, which engine sources and flags build each peer, or how to run both benchmarks.
- **Rationale** — [The configuration frontend](../../../cmake/ZConfigureCLI.cmake#L40-L55) forwards a fixed option list. The supplied commands build only three test targets.

### codebase-details-2-9 · Include a Debian packaging step

**Out of scope** — No new distribution packaging job is planned.


### style-2-1 · Keep the mandatory LZ4 header checksum

**🟡 Major** · [Lines 278–279](plan.md#2-import-lz4-frame-and-exchange-complete-frames) · LZ4 Frame

- **Discrepancy** — “No optional fields or checksums” can be read as omitting the mandatory LZ4 header checksum.
- **Rationale** — The saved frame specification includes HC in every descriptor, and `lz4frame.c` lines 807 and 1417–1418 write and verify it.

### style-2-2 · Sequence application dependency removal

**🟡 Major** · [Lines 376–382](plan.md#4-configure-and-document-zcomp) · Deployment

- **Discrepancy** — “Remove the direct application requirement” instructs readers to remove a dependency that existing direct consumers still need.
- **Rationale** — The [build inventory](port_details.md#application-dependencies) defers removal of the probe and package mappings until the last consumer migrates.

### style-2-3 · Name the CMake function

**🟢 Nit** · [Lines 223–226](plan.md#1-load-snappy-and-round-trip-a-byte-span) · Snappy and loader

- **Discrepancy** — “When their slices land” and “shared helper” leave the step and construct implicit.
- **Rationale** — [Project vocabulary](../../../docs/style.md#vocabulary) favors a precise term, and [the packet backend](../../../zpkt/src/CMakeLists.txt#L15) defines a function.

### style-2-4 · Clarify the Snappy move

**🟢 Nit** · [Lines 240–246](plan.md#1-load-snappy-and-round-trip-a-byte-span) · Snappy and loader

- **Discrepancy** — “Move” suggests removing the existing copy in slice 1.
- **Rationale** — The same paragraph defers removal, and [the inventory](port_details.md#file-inventory) prohibits deleting tracked files.

### style-2-5 · Name the LZ4 completion signal

**🟢 Nit** · [Lines 304–306](plan.md#2-import-lz4-frame-and-exchange-complete-frames) · LZ4 Frame

- **Discrepancy** — “Zero means frame completion” follows two byte counts without naming the result being tested.
- **Rationale** — `LZ4F_decompress` reports counts through pointers and returns a separate hint.

### style-2-6 · Identify which call takes the compression level

**🟢 Nit** · [Lines 348–349](plan.md#3-import-zstandard-and-exchange-complete-frames) · Zstandard

- **Discrepancy** — “At the same default level” appears to apply to both Zstandard calls.
- **Rationale** — Only `ZSTD_compressCCtx` takes a level.

### style-2-7 · Link both verification sections

**Updated** — The plan now links the [test targets](port_details.md#test-targets) and [suite commands](port_details.md#running-the-codec-tests) directly.
