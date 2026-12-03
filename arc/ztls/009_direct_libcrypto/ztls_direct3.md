# Ztls embedded TLS engine and direct libcrypto contracts

**Status** — Implementation plan incorporating the decisions from the implementation-readiness review of `ztls_direct2.md`.

## Objective and scope

Prune zpicotls to the code Ztls needs, port the retained code to C++, and compile it into `libZtls` under `ztls/src`. Simplify ownership and replace every zpicotls facility that an existing Z facility can provide while preserving the required behavior. Build and functional tests determine completion. Performance observations are informational.

TLS 1.3 is the only protocol version in scope. Remove TLS 1.2 records, imported-state machinery, descriptors, and fixtures. Preserve TLS 1.3 wire fields that deliberately carry legacy version values. Preserve existing Ztls behavior within the retained scope, including ticket issuance and resumption, cipher and AEAD behavior, serialized keys, certificate encodings, Age files, HPKE ciphertexts, and public cryptographic results.

Ztls functionality determines what stays in the migration. Delete unused source files and dead code within retained files. Code used only by Zquic can be removed from the migration input. Zquic and other dependents are frozen, including `ztls/example` and `ztls/interop` and their build metadata. Leave their source, builds, tests, and installed artifacts alone. Consumers that later move to the migrated Ztls will obtain the embedded engine entirely from Ztls.

The active source, build, and test scope is `ztls/src`, `ztls/test`, `ztls/itest`, and the sibling zpicotls migration input, with directly related documentation under `ztls`. Use task-local dependencies and build outputs for Ztls checkpoints. All other dependency source is frozen, including Zi and libcrypto. Rebuild unchanged dependency artifacts when needed for a checkpoint.

Fusion follows the same seven phases as the rest of the migration input. Preserve the retained backends, their selection and CPU qualifications, and their authentication behavior. Keep libcrypto external. Standalone crypto calls libcrypto directly. Leave dependency versions and unrelated algorithms alone and add no libssl dependency.

Migrated protocol and crypto code may use `ZiIOBuf`, `Zi::IOBufAllocator`, and Zi utilities such as logging. Ztls integration owns sockets, scheduling, registration, and physical connection lifecycle through `ZiMultiplex`, `ZiConnection`, and related facilities. That transport boundary still applies when the protocol state lives directly in `Ztls::Cxn`. Verify facility use at the call sites.

This plan supersedes [ztls_direct2.md](ztls_direct2.md) and incorporates the dispositions in its [implementation readiness report](review_context/ztls-direct2/implementation_readiness_report.md). Earlier sources remain available for provenance in [ztls_direct.md](ztls_direct.md), the [embedded-engine plan](review_context/ztls-embedded/concepts_brief.md), its [readiness review](review_context/ztls-embedded/implementation_readiness_report.md), and the [allocation review](review_context/ztls-embedded/allocation_disposition_review.md).

## Detailed Implementation Plan

### Execution contract

The seven phases are sequential. Build and test Ztls after **every phase**, and pass that checkpoint before proceeding. Necessary local declarations, call sites, build rules, and tests may change to make the current transformation work. Do not use that permission for a later transformation.

Phases 1–5 retain the `ZtlsPico.hh` and `ZtlsPico.cc` integration boundary, the connection/Tx split, state ownership, and buffer hooks. Adapt their implementations and callers only as needed for the current phase. Phase 1 replaces PEM and certificate loading so the superseded code can be pruned. Phase 5 replaces equivalent facilities within the existing structure. Phase 6 completes replacements that require the new ownership or integration structure, consolidates state in the connection, and removes the integration layer and hooks.

| Phase | Transformation | Structure deliberately retained through the checkpoint |
| --- | --- | --- |
| 1 | Delete unused and excluded code | C implementation and existing Ztls integration, hooks, owners, and names |
| 2 | Mechanical C++ port with clang and ASan | Existing structures, algorithms, ownership, hooks, and names |
| 3 | Embed in `libZtls` | Phase 2 behavior and integration structure. Ztls supplies the embedded engine to its consumers. |
| 4 | Prefix/namespace/macro rename | Existing structures, ownership, and adaptable `ZtlsPico*` integration |
| 5 | Replace zpicotls facilities with existing Z equivalents | Existing connection/Tx split and integration/hook architecture |
| 6 | Natural C++ refactor and direct integration | Protocol behavior, ownership guarantees, and selected crypto backends |
| 7 | Final guideline alignment | The phase 6 architecture |

### Preparation and checkpoint discipline

Follow the build reuse, batching, shared eight-job make jobserver, and cleanup guidance in [REBUILD.md](REBUILD.md). At implementation start, record the effective build directories, compiler and linker flags, sanitizer, CPU and backend settings, and output paths. Build the phase 2 zpicotls port with clang and ASan. Use a compatible Ztls checkpoint build that loads those outputs and the ASan runtime. Preserve other relevant configuration settings.

Before pruning, record the source revisions, dirty-file baseline, backend availability, and existing Ztls test results. Use the existing standalone implementations and tests as the behavior baseline. Preserve unrelated working-tree changes. The plan requires no dedicated benchmark harness, extensive performance qualification, or measurable improvement.

For phases 1–2, select matching sibling headers and task-local core, OpenSSL adapter, and Fusion build outputs at compile, link, and runtime. Check the generated Ztls rules and libtool inputs for substituted include flags, library paths, and runtime search paths. Record the actual commands and resolved paths in the phase log. Use compatible local outputs and leave shared installations untouched.

From phase 3, use the embedded engine for Ztls library and test builds. Retain libcrypto flags and keep regeneration scoped to the Ztls build inputs needed for the checkpoint. Preserve shared configuration and frozen consumer build metadata.

In phases 1–2, first build the changed zpicotls targets. For every phase, build `libZtls.la` in `ztls/src` and build and run `make -C ztls/test test` and `make -C ztls/itest test` for the selected platform. Ensure that unchanged prerequisites, including the `zdbus/util/zdbusbus` helper when the native Vault integration test uses it, are available. Use the shared eight-job jobserver and target the Ztls suites directly. Record commands, artifact selection, results, and changes in the phase log. Clean only this task's temporary, test, and crash residue.

### 1. Delete unused code

Trace the code and files that Ztls uses directly or indirectly, including callbacks, descriptors, and conditional backend paths. Delete a source file or code within a retained file if Ztls remains functional without it. Remove unused backends, tools, socket and logging I/O, and support routines. Preserve TLS 1.3 certificate verification, SNI and ALPN, client authentication, tickets and resumption, async signing, alerts, and KeyUpdate. Account for Ztls customization and conditional paths when deciding what is dead.

Start with sibling `lib/picotls.c`, `lib/openssl.c`, `lib/fusion.c`, `include/zpicotls.h`, `include/zpicotls/openssl.h`, `include/zpicotls/fusion.h`, their transitive inputs, and `CMakeLists.txt`. Record retained and removed files and code, the planned moves into Ztls, and the test coverage being carried forward as phase 1 work products. Retain required provenance and license notices.

Two bounded integration adjustments are part of pruning:

* Replace TLS 1.2 imported-state setup in `ztls/test/ZtlsRxPacketTest.cc` and `ztls/test/ZtlsRxStubTest.cc` with a real in-memory TLS 1.3 client/server handshake, reusing existing test credentials. Keep allocator geometry, fragmentation, authentication failure, provisional-plaintext disposal, provider/stub delivery, partial-record close/reconnect, stale-input rejection, and release/ownership assertions. In `ztls/test/ZtlsBufHookTest.cc`, remove TLS-1.2-only suite overrides, import helpers, record/version assertions, and handshake-rejection setup; retain or transfer applicable generic buffer assertions to its existing TLS 1.3 cases. Preserve an unsupported-version rejection case using wire input without the deleted TLS 1.2 descriptors/import API. Update `ztls/test/README.md` to describe these TLS 1.3 fixtures and preserved assertions. The buffer-hook test itself remains through phase 5. Scan all in-scope Ztls tests for TLS 1.2 imports/descriptors before deleting the production declarations. Do not add a new production import-state API to preserve these fixtures.
* Keep the path-based certificate setup API at the existing Ztls setup boundary in `ztls/src/ZtlsPico.cc`. Use existing Z file and Base64 facilities for PEM input and `ZfASN1` for ASN.1 handling. Remove the superseded zpicotls PEM loading code, including unused parts of `lib/pembase64.c`. Preserve current PEM acceptance, certificate ordering and encodings, ownership, cleanup after failure, and error behavior. Keep the path-based setup's existing validation behavior when reusing shared helpers. The DER entry point performs additional key and chain checks. Exercise path-based setup through the existing certificate fixtures in `ZtlsBufHookTest` and the Ztls packet integration tests.

Adapt `ztls/src/Ztls.hh`, `ZtlsPico.hh`, `ZtlsPico.cc`, affected Ztls tests, and their local build rules as required by the removals and the two adjustments above.

**Checkpoint — build and test `ztls`.** Include the TLS 1.3 replacement fixture and retained certificate-file setup behavior.

**Explicit exclusions:** No C++ conversion/linkage changes (2); no engine relocation/embedding or dependency removal (3); no prefix/namespace/macro migration (4); no general Z utility substitution (5); no new classes, state consolidation, ownership redesign, hook elimination, or `ZtlsPico*` removal (6); no general guideline sweep (7). General utility replacement belongs to phase 5. The path-based PEM and certificate-loading change above is part of phase 1.

### 2. Mechanically port to C++

Compile and run the retained sibling implementation, including Fusion and the OpenSSL adapter, as C++ with clang and ASan. Make the minimum source and build changes required for the port. Preserve algorithms, control flow, allocation patterns, ownership, interfaces, and existing names to the extent the language and linkage permit. Carry over the feature definitions required by the retained closure, including Fusion and Brotli where retained. When the build assigns definitions only to C flags, make them available to the corresponding C++ targets. Keep Fusion ISA flags scoped to the translation units that already require them.

Remove C linkage from all retained protocol/backend declarations and definitions, including the ported OpenSSL adapter. `extern "C"` is permitted only at genuine external-library boundaries such as libcrypto. Adapt `ZtlsPico*`, other Ztls call sites, and tests to the matching declarations. Record frozen consumers' future changes without applying them.

**Checkpoint — build and test `ztls`.** Verify matching headers and loaded libraries, clang and ASan, retained backend selection and Fusion CPU gating, and C++ linkage for the migrated core and backend entry points using demangled symbols.

**Explicit exclusions:** No embedding/dependency removal (3); no prefix/namespace migration except identifiers illegal in C++ (4); no utility substitution (5); no classes/templates, state relocation, ownership redesign, hook elimination, or `ZtlsPico*` removal (6); no broad style/refcounting/sharding changes (7).

### 3. Embed in Ztls

Move the retained phase 2 code and required headers into `ztls/src` and compile it into `libZtls`. This includes the core, OpenSSL adapter, Fusion implementation, and Fusion adapter. Use the phase 1 manifest for exact source-to-destination mapping and record the moves. Make declarations reached from public Ztls headers available through Ztls-owned include paths and package headers. Keep implementation-only headers in a private subtree if needed. From this checkpoint, consumers of the migrated `libZtls` and its headers require only Ztls for the embedded engine, with no external zpicotls headers, include paths, or link-time or runtime library dependencies. Frozen consumers continue to use their existing installed artifacts until their deferred migration.

Modify `ztls/src/Makefile.am`, `ztls/test/Makefile.am`, `ztls/itest/Makefile.am`, and affected Ztls includes to use the embedded implementation. Retain Fusion's required compilation alignment/ISA settings. Remove Ztls-local external zpicotls links and runtime search paths; retain libcrypto. Apply existing `ZtlsAPI` / `ZtlsExtern` visibility annotations to retained declarations referenced across the `libZtls` boundary, including backend descriptors and globals used by Ztls templates and tests. Keep internal implementation hidden; do not override the existing `-fvisibility=hidden` configuration or introduce new wrappers. Preserve `ZtlsPico*` as the adaptable integration boundary. Do not extract Fusion into a separate interface or package. Leave frozen consumer/package metadata and shared configuration they still need unchanged.

**Checkpoint — build and test `ztls`.** Compile an in-scope translation unit through the public Ztls headers with external zpicotls headers and include paths excluded. Verify that `libZtls` exports the required entry points and descriptors, the checkpoint binaries resolve them there, and the link and runtime dependency closure contains no external zpicotls library.

**Explicit exclusions:** No prefix/namespace/macro migration (4); no utility replacement (5); no structural/API redesign, state consolidation, hook elimination, or `ZtlsPico*` removal (6); no general guideline alignment (7).

### 4. Rename all names

Replace ordinary `ptls`-prefixed names with names in namespace `Ztls_`; rename `PTLS_...` macros to `Ztls_...`. Propagate definitions, declarations, Ztls integration references, and tests without compatibility aliases. Preserve legal intermediate representations of the connection and Tx structures; they need not receive their final phase 6 class shape now. Record the rename map for future frozen-consumer migration.

`ZtlsPico*` remains the integration structure during this phase and may adapt to all renamed symbols. Its final elimination, and removal of remaining integration/filename terminology, occurs in phase 6.

**Checkpoint — build and test `ztls`.** Check migrated symbol/macro naming and absence of compatibility aliases.

**Explicit exclusions:** No utility implementation replacement (5); no classes/templates, ownership or API redesign beyond renaming, state consolidation, hook elimination, or `ZtlsPico*` removal (6); no broader naming/style/refcounting/sharding sweep (7).

### 5. Replace zpicotls facilities with existing Z equivalents

Review every retained zpicotls facility for an existing Z equivalent. Work bottom-up through the relevant Z modules, including `zu`, `zm`, `zt`, `ze`, `zf`, and the permitted Zi facilities. Use the Z equivalent wherever it preserves the required behavior and fits the current structure. This applies throughout the retained code, including allocation, containers, strings, clearing, logging, and other facilities. Use `ZuDerive` for heap-identified types, `ZuClear` for secrets, and identified Z heaps. All `ZmObject`-derived dynamically allocated types use concrete identified `ZmNHeap` allocation. Meet Fusion's alignment through its backing `ZmVHeap` configuration or element alignment.

Use the disposition table below for storage destinations. Keep the current owners, lifetimes, hook architecture, and connection/Tx representation, and adapt call sites and cleanup as needed. In the phase log, record the Z replacement used, the phase 6 change needed to use it, or why existing Z facilities cannot provide the retained behavior. Complete the deferred replacements in phase 6.

In particular, adapt `ZtlsPico*` and the retained hook implementations as needed, but keep their architecture until phase 6. A changed allocation function must have matching disposal and preserve secret clearing and alignment. Allocations migrated to Z heaps/arrays/scratch adopt the existing `ZmHeapFail` policy; remove their obsolete malloc-style null/OOM branches and do not invent a nullable Z allocator layer. Preserve recoverable errors from libcrypto, provider/capacity admission, and other separately fallible operations. Do not put a live backend context into relocating array storage without the required lifecycle refactor. Preserve libcrypto allocation/free APIs for opaque libcrypto objects.

**Checkpoint — build and test `ztls`.** Verify changed storage semantics and that no frozen dependency source was modified.

**Explicit exclusions:** No connection/Tx/handshake consolidation, new owner classes, scratch lifetime redesign, signing-closure redesign, direct buffer integration replacing hooks, or `ZtlsPico*` elimination (6); no general style/refcounting/sharding sweep (7). Refactor-stage proposals are not prerequisites to finish phases 1–5.

### 6. Refactor into natural C++ and eliminate the integration layer

Consolidate the retained `ptls_t`, `ptls_tx_t`, and existing handshake state **directly into `Ztls::Cxn`**. There is no intermediate connection-state member object and no separate handshake object. Remove both old outer state allocations. Use immutable, mutable shared/contended, Rx-owned, and Tx-owned member groups, starting both thread-owned groups with `alignas(Zm::CacheLineSize)`. Current ownership-group precedent is in `ztls/src/Ztls.hh` on `Link`; move the relevant state into the connection deliberately. Keep transient handshake material's retirement distinct from connection-lifetime traffic/exporter state.

At the existing post-handshake handoff, transfer use of the cache-line-aligned Tx members to Tx. Preserve generation checks, KeyUpdate ordering, reconnect behavior, and teardown. Rx and Tx use their own mutable state and crypto contexts. Ztls integration dispatches cross-thread work. Keep async signing digest, job, and wait state in the connection's handshake members. Preserve callback completion, cancellation, and retirement before releasing the state. Connection-owned continuations use small captures and avoid strong references back to the connection.

Eliminate Rx and Tx buffer hooks, registrations, origin adaptation, and instrumentation specific to those hooks. Use `Zi::IOBufAllocator` and Zi buffer ownership directly. Keep registered Rx backing for ciphertext and preserve zero-length stub admission. Use the existing unregistered plaintext allocator, keep provisional plaintext private until authentication, and clear discarded provisional data and unused padding. Preserve allocator and owner selection, provider-backed packet output, alignment and usable capacity, partial-reservation cleanup, and recoverable admission failures including registered Tx pool exhaustion. Retain justified alternate-key scratch paths.

**Delete `ztls/src/ZtlsPico.hh` and `ztls/src/ZtlsPico.cc`.** Absorb their retained functionality into the native implementation, update all Ztls callers/build inputs/tests, and remove the old integration namespace and legacy `zpicotls`/`picotls`/`Pico` implementation terminology. Replace `ZtlsBufHookTest` with coverage of direct allocator behavior; retain its relevant assertions, not its obsolete hooks. Final in-scope runtime code, public integration, and `ztls/src`, `ztls/test`, and `ztls/itest` build/test references contain no legacy shim or external zpicotls dependency. Required upstream attribution/license/provenance records remain; frozen consumer references, including `ztls/example` and `ztls/interop`, are deferred outside the migration scope.

Apply the final storage dispositions below where they require structural changes. Introduce natural C++ classes/templates as useful for the retained behavior, not as a new universal transport/provider framework.

**Checkpoint — build and test `ztls`.** Exercise direct allocator behavior, Rx/Tx separation, rekey, async completion/cancellation/reconnect, and removal of all old hooks/integration files.

**Explicit exclusions:** No separate broad style/formatting or refcounting/sharding policy sweep assigned to phase 7. The connection grouping, lifetime adaptations, and required allocation rules above are intrinsic to the new representation. No new protocol features, dependency source changes, or downstream migration.

### Final allocation and container dispositions

These are final destinations for **retained** code, not a requirement to preserve unused facilities or move structural work ahead of phase 6. Phase 5 performs bounded substitutions; phase 6 performs the storage/owner/lifetime redesigns identified above. Always use `ZuDerive` for heap-identified dynamically allocated vocabulary types, for example:

```cpp
namespace Ztls {
  ZuDerive(KeyData, (ZtBArray<ZtArrayHeapID<"Ztls.KeyData">>));
}
```

| # | State / storage | Author disposition |
| --- | --- | --- |
| 1 | Connection and detached Tx state | Direct Rx/Tx member groups in `Ztls::Cxn`; no separate state allocations. |
| 2 | Key schedule | Heap-identified `ZtArray` / `ZtBArray`. |
| 3 | Hash and HMAC contexts | Heap-identified `ZtArray` / `ZtBArray`. |
| 4 | Cipher and AEAD contexts | Keep the existing backend contexts and lifecycle. Apply the Fusion backing-storage changes below and adapt ownership for the direct connection members in phase 6. Preserve reuse, rekey, authentication, and native cleanup. |
| 5 | Key-exchange and handshake state | Direct members of `Ztls::Cxn`; no separate object or allocation for the handshake state. Use heap-identified `ZtArray` / `ZtBArray` / `ZtCArray` for owned variable-length members as appropriate. |
| 6 | Decoded ClientHello | `ZtScratch` with heap-identified `ZtArray`; stack scratch with heap fallback, scoped to processing. |
| 7 | Collected extensions | `ZtScratch` with heap-identified `ZtArray`. Preserve the existing entry limit and terminator for retained interfaces. |
| 8 | Certificate collections | Heap-identified `ZtArray`. Distinguish owned DER data from borrowed views and preserve chain order. Libcrypto verification collections remain libcrypto-owned. |
| 9 | Async signing job | Heap-identified `ZmFn` with a small lambda capture that avoids copying handshake state. The operation state belongs to the connection's handshake members. |
| 10 | Fusion AES keys | Heap-identified `ZtBArray` or `ZtArray`. |
| 11 | Fusion GHASH precomputation | Heap-identified `ZtArray`. |
| 12 | Fusion scratch | `ZtScratch` with heap-identified `ZtBArray`. Allocate overlap scratch only when needed and clear it on the stack and heap paths. |
| 13 | SNI/ALPN strings | Heap-identified `ZtCArray`. |
| 14 | Pending handshake secrets | Heap-identified `ZtBArray`. |
| 15 | Optional exporter secrets | Heap-identified `ZtBArray`. |
| 16 | Certificate-request bytes | Heap-identified `ZtBArray`. |
| 17 | Retained ECH / certificate compression | Heap-identified `ZtBArray`. |
| 18 | Logging | `ZiLog` / `ZeException`, captured lambdas, and established Z patterns/macros. No dependency-owned socket/file logging. |

Use `ZuClear` on migrated port-owned secrets before replacement, retirement, or release. Existing `ZtArraySecret<true>` can clear primitive arrays. Structured entries clean up their members explicitly. Track initialized lengths and clear secret scratch on both allocation paths. Use typed ownership for live contexts and keep backend pointers and callback arguments stable until disposal. Release native resources before clearing and freeing their backing. Derive Fusion's alignment from the backing `ZmVHeap` configuration or element alignment and reuse backing where lifetimes allow.

`ZtScratch` takes the `ZuDerive`-named array type. Construct and initialize the decoded ClientHello entry and initialize extension terminators explicitly. Keep scratch references, descriptors, and borrowed input views within the invocation that owns them. Distinguish an absent CertificateRequest from a pending request with an empty context. Preserve NUL termination for C-string users and use protocol lengths for wire data. Own anything needed for deferred log formatting.

Preserve ticket issuance and resumption through all seven phases. Retain the existing ticket format, key handling, and backend lifecycle. Verify resumption with the retained Ztls tests. This migration carries forward existing behavior without introducing a new ticket policy.

### 7. Align with Z guidelines

Complete the general naming, style, reference-counting, sharding, and lifetime alignment within Ztls using the existing framework. Verify connection member grouping/alignment, the allowed Zi utility versus prohibited transport dependencies, heap IDs and `ZuDerive`, secret erasure, and absence of the old integration/hook machinery. Finish Ztls documentation and record the migration map for deferred consumers without modifying them.

**Checkpoint — build and test `ztls`.** Verify the final ownership, allocation, and dependency boundaries and the retained functional behavior. Check the phase logs and the remaining imported code for any facility that still has a suitable existing Z replacement.

**Explicit exclusions:** No later implementation phase is defined. No protocol expansion, independent backend/package project, unrelated optimization/redesign, dependency source changes, or dependent rebuild/retest.

### Verification coverage

Preserve and adapt existing Ztls unit and integration coverage, including the standalone tests below. In phase 1, identify the cases for retained Ztls behavior in sibling `t/picotls.c`, `t/openssl.c`, `t/fusion.c`, `t/exact-rx.c`, and `t/vector-tx.c`. Carry required cases and vectors into Ztls-owned tests. Keep coverage for handshake and resumption, certificate failure and client authentication, ALPN, fragments and truncation, bad tags, provisional plaintext, Tx vector and serial paths, KeyUpdate, async retirement, and allocator ownership.

The retained-code inventory, file mappings, and test selection are phase 1 work products. Record them as the closure is established and use them for the later phases.

## Existing standalone crypto contracts to preserve

The existing standalone implementations are the behavior baseline. Preserve their observable behavior, validation, error results, ownership, and output clearing. Any behavior differences described in older plans are documentation issues for this migration. Opaque libcrypto contexts retain native allocation and disposal.

Keep the existing standalone regression tests passing at every phase. Limit adaptations to those required by the current transformation.

### Structure, declarations, and ownership

The direct-libcrypto implementation already has the following homes. Preserve these responsibilities without recreating a backend abstraction:

| Facility | Existing implementation home | Contract |
| --- | --- | --- |
| Digest identifiers, traits, and EVP selection | `ztls/src/ZtlsAlg.hh`, `ZtlsAlg.cc` | Preserve enum values, digest sizes/names, SHA aliases, and the existing SHA256 fallback in `evpMD`. |
| Streaming digest and MAC | `ztls/src/ZtlsMD.hh`, `ZtlsMD.cc`, `ZtlsHMAC.hh`, `ZtlsHMAC.cc` | Concrete native-context ownership with the streaming semantics below. |
| Derivation and scrypt | `ztls/src/ZtlsKDF.hh`, `ZtlsKDF.cc` | Concrete HKDF/SHA256 operation and existing scrypt behavior. |
| Standalone authenticated encryption | `ztls/src/ZtlsAEAD.hh`, `ZtlsAEAD.cc` | Concrete reusable ChaCha20-Poly1305 operation. |
| Public-key operations | `ztls/src/ZtlsPKOps.hh`, `ZtlsPKOps.cc` | Concrete native-key owner, existing algorithms and validation. |
| Random generation | `ztls/src/ZtlsRandom.hh`, `ZtlsRandom.cc` | Direct libcrypto initialization and size-based RNG operation. |
| Library initialization and diagnostics | `ztls/src/ZtlsLib.hh`, `ZtlsLib.cc` | Export definitions, crypto initialization, and error formatting without a public crypto/protocol header cycle. |

Low-level crypto headers do not include `Ztls.hh` or `ZtlsPico.hh`. MD/HMAC use the algorithm declarations; PKOps does not depend on the high-level PK header. Age and HPKE use KDF/AEAD and their domain headers without a protocol-integration dependency. Preserve the direct implementations of public-key operations, SHA3/SHAKE, scrypt, and RNG rather than duplicating their algorithms or error handling. Use `CRYPTO_memcmp` where constant-time comparisons are required; do not restore the removed comparison/backend facade.

`Ztls::PK::Key` is a concrete noncopyable, nonmovable value owner of one `EVP_PKEY *`, with no outer heap allocation or virtual interface. Its out-of-line destructor releases the handle. `get()` exposes it at native-library boundaries. `reset(EVP_PKEY *)` adopts a replacement, releases the old handle, and treats the same-pointer case as a no-op. Generation/import validates a temporary native key and commits only on success, leaving the previous valid key intact on failure.

`PK::AnyPK` and hybrid secret-key state contain their key owners by value. TLS credential state preserves the distinction between an owned PEM-loaded key and a borrowed key whose `AnyPK` reference is retained. Preserve native reference acquisition by certificate-signing adapters, their async lifetime, and disposal before releasing their key owners. Do not introduce reference cycles. Frozen QUIC key ownership is recorded context, not authorization to modify QUIC.

### Digest and HMAC behavior and allocation bounds

`MD_` and `HMAC_` are noncopyable, nonmovable owning bases with nonthrowing destructors. `MD<Type>` / `HMAC<Type>` supply the digest identifier and compile-time `Size` without redundant forwarding layers.

`MD_` owns one active `EVP_MD_CTX` and one lazily allocated snapshot context. Construction initializes the active context. `update()` advances it; `finish()` copies it into the snapshot and finalizes only that copy. Repeated snapshots and update-after-snapshot work without consuming the active digest. Reuse the snapshot; `reset()` reinitializes active state without computing a digest.

`HMAC_` begins unkeyed. `start(key)` replaces the prior operation with one `EVP_MAC_CTX` initialized for the selected digest. A zero-length key uses a non-null byte address with length zero, distinguishing an empty key from key reuse. Preserve libcrypto's long-key preprocessing. `finish()` finalizes and reinitializes using `EVP_MAC_init(ctx, nullptr, 0, nullptr)`; `reset()` performs that keyed reinitialization without finalization. Neither retains another plaintext key buffer or duplicated keyed context. `update`, `finish`, and `reset` require successful `start`.

HMAC and HKDF algorithm fetches each use their own private `ZmSingleton`, acquired after `cryptoInit()`, with `ZmSingletonCleanup<ZmCleanup::Library>` cleanup. Report a failed fetch rather than periodically retrying it. Fetched algorithms are immutable and may be shared; mutable contexts belong to their operation and may not be shared between threads. Native contexts retain algorithm references. Drain operations before library cleanup; these owners do not call `OPENSSL_cleanup()`.

Preserve the standalone allocation bounds: no provider fetch per message, derivation, or chunk; one MAC context per `start`, none newly allocated for finish/reset; one active plus one lazy snapshot digest context per owner; one KDF context per schedule; one AEAD context per key/direction. Provider-internal allocations are outside these bounds. These are standalone baseline constraints, not a selected TLS context design.

### Native failures and caller boundaries

Preserve the existing checks of fallible EVP calls and output lengths, and keep native failures distinct from the Z allocation policy in phase 5.

- MD construction/streaming failures throw `ZeException` using `ZeEXCEPT(Error, "ZtlsMD", ...)`; HMAC uses `ZtlsHMAC`. Capture the operation name and OpenSSL diagnostic immediately, without secret/input bytes. Assertions do not replace failure handling.
- A streaming failure releases operation contexts and invalidates the owner. If `finish` has enough capacity, clear exactly `Size` output bytes. If capacity is insufficient, clear only the supplied span, invalidate, and throw. HMAC finalization or keyed-reset failure invalidates even when finalization produced bytes. HMAC recovers through a successful new `start`; MD recovers through `reset`, recreating contexts as needed. Update/finish on an invalid owner throws.
- Standalone KDF/AEAD return `bool` for native allocation/provider/EVP failure and have nonthrowing destructors. Failure invalidates/releases the operation context; call `init()` before reuse. Preserve the output-clearing extents below. Do not introduce streaming exceptions into these boolean APIs.
- Age public encrypt/decrypt and SSH parsing translate streaming exceptions into their existing exception union; `verifyHeader` and `parseSshED` return false. Keep secret/output guards active. HPKE maps KDF/AEAD failures into its existing operation errors.
- Both COSE hash-and-verify overloads translate streaming exceptions to false. Vault indirect-store initialization returns them in `VaultResult`. Existing other MD/HMAC callers may propagate the documented exception through application handling; do not promise universal boolean failure behavior.

The older document also records QUIC token-HMAC failure translation and TOTP/WebSocket callers. Preserve the underlying standalone API contracts, but do not edit, rebuild, or retest frozen consumers to revisit those boundaries in this migration. Diagnostic meanings and native-error capture remain; byte-for-byte retention of legacy `picotls` diagnostic labels does not override the phase 6 removal of that terminology.

### HKDF and standalone AEAD

`Ztls::KDF::HKDF` has noncopyable/nonmovable `EVP_KDF_CTX` ownership, nonthrowing destruction, `bool init()`, and these boolean operations:

```cpp
bool extract(ZuBSpan salt, ZuBSpan ikm, ZuSpan<uint8_t> prk);
bool expand(ZuBSpan prk, ZuBSpan info, ZuSpan<uint8_t> output);
bool derive(ZuBSpan salt, ZuBSpan ikm, ZuBSpan info, ZuSpan<uint8_t> output);
```

HKDF uses SHA256 in extract-only, expand-only, and extract-and-expand mode respectively. Extract requires 32 output bytes. Expand and derive permit up to `255 * 32` bytes. With an initialized context, a request for zero output bytes succeeds without a native derive call. Each native derivation resets parameters and supplies explicit empty salt, key, or info as needed. Failure clears the supplied output span.

HPKE uses one initialized owner per schedule for all four labeled derivations. Age's HKDF helper uses one owner and derive call. Preserve empty inputs, HPKE version/suite/label/length/context bytes, Age salt/info, and secret cleanup on every exit.

`Ztls::ChaCha20Poly1305` is a noncopyable/nonmovable owner of one `EVP_CIPHER_CTX`, with empty default construction, nonthrowing destruction, `bool init(bool encrypt, ZuBSpan key)`, and:

```cpp
bool seal(ZuBSpan nonce, ZuBSpan aad, ZuBSpan input, ZuSpan<uint8_t> output);
bool open(ZuBSpan nonce, ZuBSpan aad, ZuBSpan input, ZuSpan<uint8_t> output);
```

The existing AEAD uses a 32-byte key and a 12-byte nonce. It processes AAD before data and appends or verifies a 16-byte tag. Seal size overflow, open input shorter than the tag, and insufficient output capacity clear the supplied span. When the intended result length fits, failure clears that prefix and leaves the tail intact, including failure for an invalid context, direction, or nonce before native writes.

Preserve disjoint buffers and exact in-place data operation. Partial overlap is outside the caller contract. Preserve size-based cursors and updates no larger than `INT_MAX`. AAD updates check native status. Data updates and finalization also check output lengths. Keep empty spans valid and retain the cleared finalization scratch.

Reuse the context and key across Age chunks with a new nonce per chunk. Preserve the existing nonce and framing behavior. HPKE uses its derived nonce at sequence zero. Age wrapping uses an all-zero nonce. Age payload nonces comprise four zero bytes and a big-endian eight-byte `(counter << 8) | final`. Preserve the 56-bit counter limit, empty payloads, and final chunks. An Age read failure clears all accumulated plaintext, including earlier authenticated chunks. HPKE rejects a ciphertext shorter than the tag or an insufficient output span before touching plaintext. Later failures clear the expected plaintext prefix. Publish plaintext only after authentication.

Phase 6 removes the Pico integration types, including `Pico::AeadCtx` and `Pico::CipherCtx`, while preserving the retained protocol cipher and AEAD behavior.

### Initialization and erasure

`cryptoInit()` retains a thread-safe function-local static result from `OPENSSL_init_crypto(OPENSSL_INIT_LOAD_CONFIG, nullptr) == 1`, reporting failure and installing no protocol hooks. `Random::init()` uses it; out-of-line `Random::random()` preserves empty-span success and uses `RAND_bytes_ex` with a size-based length after initialization.

Through phase 5, retained protocol initialization first initializes crypto and installs callbacks once using thread-safe initialization; do not replace/reinstall hooks after protocol use begins. Preserve `Ztls::init()` initialization-failure reporting through `ZeException` and the TLS context setup error callback's false result. Phase 6 removes hook installation and all Pico initialization plumbing while retaining native initialization, failure reporting, and concurrency behavior. Standalone operations remain independent of protocol setup. Frozen consumer initialization paths are not migration work here.

Use `ZuClear` for secrets in port-owned storage migrated in phases 5–6. Preserve existing clearing extents and lifetime points. Standalone crypto and native resource disposal keep their existing behavior.

### Standalone regression coverage and exclusions

Run the existing Ztls-owned tests at every checkpoint. The assertions below describe the baseline and its adaptation as the protocol hooks are removed.

| Test | Assertions to retain |
| --- | --- |
| `ZtlsCryptoTest` | SHA1/256/384/512 and SHA3/SHAKE known answers. Preserve multi-update hashing, repeated snapshots, update after snapshot and reset, HMAC finish/reset/rekey, empty/short/block/long keys, fixed eight-byte counter messages, and invalidated-owner recovery. |
| `ZtlsCryptoFailTest` | Separate-process unavailable-provider setup; MD/HMAC exceptions and boolean KDF/AEAD setup failure; invalidated-owner clearing and cleanup. This is not exhaustive native-allocation failure injection and requires no production fault-injection API. |
| `ZtlsKDFTest` | HKDF extract/expand/derive known answers, maximum/empty outputs, scrypt, context reuse, invalid inputs, and clearing. |
| `ZtlsAEADTest` | Known answers, invalid tags/AAD, exact in-place operation, empty data, short buffers, setup-failure recovery, context reuse, clearing, and unchanged tails. |
| `ZtlsInitTest` | Successful standalone initialization independent of protocol setup and successful concurrent and repeated protocol initialization. Use completion synchronization such as `ZmBlock` or `ZmSemaphore`. Retain callback-stability assertions through phase 5. In phase 6, exercise successful protocol initialization through the public entry point as the hooks are removed. |
| `ZtlsAgeTest` | Existing vectors, empty payloads, exact chunk boundaries, truncation/final-bit failures, and failure after an earlier successful chunk with accumulated plaintext cleanup. |
| `ZtlsHPKETest` | Public round trips and tampering checks, plaintext-prefix clearing on encapsulation rejection, unchanged tails, and an external fixed-input hybrid HPKE decryption vector. |

Run these with the selected checkpoint configuration. Ztls-owned format and vector tests cover the retained Age behavior. `ztlsageinterop` remains a frozen consumer.

Keep `ZtlsTOTP.hh/.cc` behavior unchanged: the documented native-endian truncation discrepancy is a separate behavioral issue. Preserve its documentation in `ztls/README.md`; do not add clock injection or clock-dependent TOTP vectors for this migration. Fixed-counter HMAC known answers test the primitive, not TOTP conformance. Preserve working long-key HMAC support rather than restoring its former limitation.
