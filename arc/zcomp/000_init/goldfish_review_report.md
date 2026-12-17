# Goldfish review resolutions

Status: resolved

[Zcomp plan](plan.md) · Stage 9 · Round 2 · Reviewed draft `02112bf3336f`

The [readiness report](implementation_readiness_report.md) retains the
original review. These decisions supersede conflicting
[round 1 decisions](goldfish_review_report_round_1.md). The revised
[implementation details](port_details.md) reflect the agreed scope.

| Accepted | Contested | Declined | Superseded | Escalated | Unaddressed |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 14 | 2 | 6 | 2 | 0 | 0 |

## Decisions by finding

### implementation-readiness-2-1 · Pass the expected plugins to the installed sample

**Declined** — Remove the installed SDK fixture and selection checks from the plan.

### codebase-details-2-1 · Check Snappy lengths before narrowing

**Accepted** — Limit both spans to 32-bit lengths and observe smaller codec limits. Keep ordinary validation of encoded lengths and actual counts. Omit oversized test cases and additional overflow machinery.

### implementation-readiness-2-2 · Preserve the Windows BFD setup input

**Accepted** — Keep Windows setup provisioning `zstd` whenever MinGW BFD is selected. Preserve the BFD build scripts, package lock and installed-tool checks.

### implementation-readiness-2-3 · Choose one workspace layout for each port

**Accepted** — Use named fixed-size `ZmHeap` objects for the Snappy hash table and LZ4 state. Use one named, sized `ZmVHeap` allocation for the Zstandard contexts. Allocate in `init()` and release in `final()`.

### implementation-readiness-2-4 · Distinguish a false size from a short destination

**Accepted** — Return `Capacity` for a destination smaller than a valid declaration, `Invalid` for decoded output inconsistent with that declaration and `Unsupported` for a recognized external dictionary requirement. Use the actual count on success.

### implementation-readiness-2-5 · Provide the nondefault frame fixtures

**Declined** — Limit fixtures to the representations needed by the reference use cases. Omit the proposed collection of optional frame profiles.

### implementation-readiness-2-6 · Specify how CI runs the matrix

**Declined** — Omit the additional packaging and CI matrix. Use the existing Z build and test workflows.

### implementation-readiness-2-7 · Close the private source inventory

**Contested** — The canonical revisions and required operations define the import scope. Determine the minimal source subset during porting and record the result in each manifest.

### implementation-readiness-2-8 · Apply the build flags to the C objects

**Superseded** — Compile the ported C algorithms as Z C++ with normal target settings. This removes the separate C object targets.

### codebase-details-2-2 · Distinguish allowed paths from retained code

**Contested** — Use the same import boundary as implementation-readiness-2-7. The list of upstream inputs guides extraction without freezing every transitive header.

### codebase-details-2-3 · Cover the imported C in the existing sanitizer builds

**Superseded** — The normal Z C++ build options cover the entire plugin, including the ported algorithms.

### codebase-details-2-4 · Avoid staging a second copy of complete LZ4 input

**Accepted** — Read each block directly from the input span and write into the final destination. Remove both temporary LZ4 buffers and use the output already produced for linked history.

### codebase-details-2-5 · Reset borrowed Zstandard state on every exit

**Accepted** — All three plugins discard references to caller storage on success and failure. Reuse the initialized contexts and essential workspace. No codec stages input or output.

### codebase-details-2-6 · Distinguish Zstandard dictionary IDs from skippable variants

**Declined** — Omit specialized dictionary, skippable and concatenated frame handling and fixtures. Use the common error convention for recognized unsupported features.

### codebase-details-2-7 · Carry the selection through both Linux discovery modes

**Declined** — Remove the duplicate installed selection check along with the SDK fixture.

### codebase-details-2-8 · Specify the peer build and benchmark invocation

**Accepted** — Use original upstream implementations as independent references in the existing Z interoperability and benchmark roles. Keep production setup free of peer configuration.

### codebase-details-2-9 · Include a Debian packaging step

**Declined** — Omit the additional distribution packaging job.

### style-2-1 · Keep the mandatory LZ4 header checksum

**Accepted** — Retain the mandatory LZ4 header checksum and disable optional block and content checksums on encode.

### style-2-2 · Sequence application dependency removal

**Accepted** — Separate current application discovery from final dependency removal. Keep the Windows tool requirement independent of both steps.

### style-2-3 · Name the CMake function

**Accepted** — Name the shared CMake function `z_add_comp_plugin` in `cmake/ZTargets.cmake` and identify slices 2 and 3 explicitly.

### style-2-4 · Clarify the Snappy move

**Accepted** — Extract and port csnappy now. Retire the old private copy during the separate consumer migration.

### style-2-5 · Name the LZ4 completion signal

**Accepted** — Name the upstream frame decoder return value as the completion signal and use the separate produced count for the result.

### style-2-6 · Identify which call takes the compression level

**Accepted** — Use `ZSTD_compressBound(n)` for sizing. Pass `ZSTD_CLEVEL_DEFAULT` to both the encoder context estimate and the compression operation.

### style-2-7 · Link both verification sections

**Accepted** — Link the [test targets](port_details.md#test-targets) and [suite commands](port_details.md#running-the-codec-tests) separately.
