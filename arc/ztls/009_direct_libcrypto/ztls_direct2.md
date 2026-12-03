# Ztls: embedded TLS engine and direct libcrypto contracts

* **Author:** hrogers-kaldron
* **Date:** 2026-11-16
* **Status:** Consolidated implementation plan. The embedded-engine migration is planned; substantial standalone direct-libcrypto implementation already exists. This consolidation changes documentation only.

## Objective and scope

Strip the required code from zpicotls, port it to C++, and compile it into `libZtls` under `ztls/src`. The goals are improved efficiency, fewer allocations, reduced resident code, and removal of Ztls's external zpicotls dependency. Improvements must be measured, not inferred from source-line reductions.

TLS 1.3 is the only protocol version in scope. Remove TLS 1.2 records and imported-state machinery as well as its unused descriptors and fixtures. Preserve TLS 1.3 wire fields that deliberately carry legacy version values.

Retain the code used directly or indirectly by **either Ztls or Zquic**, including QUIC-only handshake interfaces and callbacks. Zquic migration is deferred: do not modify, rebuild, or retest Zquic or any other Ztls dependent. No claim of downstream compatibility or repository-wide zpicotls removal is made.

**Fusion is bundled migration input.** Strip, port, embed, rename, replace utilities, and refactor its retained implementation through the same seven phases. There is no separate Fusion package, subrepository, or standalone-interface project. Keep libcrypto external. Preserve existing backend selection, CPU qualifications, algorithms, and authentication behavior.

`ztls` continues to depend on `zi`. Migrated protocol/crypto code **may use `ZiIOBuf`, `Zi::IOBufAllocator`, and Zi utilities**, including established logging facilities. It **must not depend on `ZiMultiplex`, `ZiConnection`, or related transport orchestration**. Existing Ztls integration owns sockets, scheduling, event registration, and physical connection lifecycle. Consolidating protocol state into `Ztls::Cxn` does not authorize protocol operations to drive its transport base or multiplexer. Check actual facility use, not whole-library linkage or incidental declarations in allowed Zi headers.

All dependency source except zpicotls is frozen, including Zi and libcrypto. Rebuilding unchanged dependencies is permitted. Dependents may not be modified, rebuilt, or retested. For this task, `ztls/example` and `ztls/interop` are frozen consumer programs, including their source/build metadata; do not build or test them. Their migration is deferred with other consumers. The active migration/build/test scope is `ztls/src`, `ztls/test`, and `ztls/itest`, plus the sibling migration input. Zpicotls source/build changes are authorized as migration work. Preserve the current build configuration and installed artifacts used by frozen consumers; use task-local dependency outputs for Ztls checkpoints.

This file consolidates [ztls_direct.md](ztls_direct.md) with the [reviewed embedded-engine plan](review_context/ztls-embedded/concepts_brief.md), its [implementation review](review_context/ztls-embedded/implementation_readiness_report.md), and its [allocation review](review_context/ztls-embedded/allocation_disposition_review.md). **The reviewed embedded-engine decisions prevail over conflicting older material.** Historical review snapshots are evidence, not additional requirements. The separate connection-state class, separate handshake object, standalone Fusion, and blanket below-Zi restriction are not part of this plan.

The seven phases below are the implementation sequence. The standalone crypto contracts later in this document preserve applicable detail from the older plan; they do not introduce another phase sequence or require repeating already implemented work. Do not restore the older plan's unrestricted dependent migration, TLS 1.2 support, permanent Pico integration/hooks, backend facade, or alternate build/test matrix. Source/ABI compatibility is not a reason to introduce compatibility shims; the dependent freeze still prohibits propagating changes into those consumers now.

Preserve serialized keys, certificate encodings, Age files, HPKE ciphertexts, and public cryptographic results. Preserve retained TLS 1.3/QUIC behavior subject to the explicit TLS 1.2 removal and deferred consumer migration. Standalone cryptography continues to call libcrypto directly without protocol types or a substitutable backend facade. No new libssl dependency, dependency version change, or unrelated algorithm correction is included. Required protocol backend selection and Fusion CPU gating remain as specified above.

The source plans and review artifacts remain available for provenance. Their old file manifests, phase sequences, completion claims, and instructions are not imported wholesale. This merged document has been checked for consistency; it has not received a new independent implementation review.

## Detailed Implementation Plan

### Execution contract

The seven phases are sequential. Build and test Ztls after **every phase**, and pass that checkpoint before proceeding. Necessary local declarations, call sites, build rules, and tests may change to make the current transformation work. Do not use that permission for a later transformation.

**Phases 1–5 retain the existing integration structure, including `ZtlsPico.hh` and `ZtlsPico.cc`. They may adapt it to match pruning, C++ linkage, embedding, renaming, and utility replacement. Retained does not mean frozen. Phase 6 eliminates it.** Keep the connection/Tx split, heap/state ownership, and buffer-hook architecture until phase 6; adapt their implementations and references as required by the current phase.

| Phase | Transformation | Structure deliberately retained through the checkpoint |
| --- | --- | --- |
| 1 | Delete unused and excluded code | C implementation and existing Ztls integration, hooks, owners, and names |
| 2 | Mechanical clang C++ port | Existing structures, algorithms, ownership, hooks, and names |
| 3 | Embed in `libZtls` | Phase 2 behavior and integration shape; no separate zpicotls linkage from Ztls |
| 4 | Prefix/namespace/macro rename | Existing structures, ownership, and adaptable `ZtlsPico*` integration |
| 5 | Replace overlapping utilities | Existing connection/Tx split and integration/hook architecture |
| 6 | Natural C++ refactor and direct integration | Protocol behavior, ownership guarantees, and selected crypto backends |
| 7 | Final guideline alignment | The phase 6 architecture |

### Preparation and checkpoint discipline

Read [REBUILD.md](REBUILD.md) for build reuse, batching, one shared eight-job make jobserver, and task-residue cleanup. Its repository-wide phases are not this task. The author's instruction to preserve the current configuration overrides its non-ASan-only setting. Current Ztls uses clang/ASan; the sibling zpicotls build uses its existing clang configuration. Preserve each build's existing mode, sanitizer, CPU/backend, and dependency settings; phase 2 makes the required C-to-C++ language/linkage changes only. No alternate compiler/platform/release variants are required.

Before pruning, record the source revisions, dirty-file baseline, current compiler/build flags, backend availability, and existing Ztls test results. Record the existing standalone crypto implementations and their tests as baseline behavior; do not recreate them from the older creation manifest. Preserve unrelated working-tree changes. Capture the current Ztls binary text/load information and available allocation/memory observations using the same test workloads that will be repeated after phase 7. Keep binary size, total RSS, and resident executable pages distinct; do not call binary-size changes resident-memory savings. A reproducible performance harness and numerical acceptance thresholds remain an explicit measurement-design item, not a reason to restructure phases 1–5.

**Build selection matters:** current generated Ztls Makefiles contain substituted system zpicotls flags; overriding only `PTLS_LIBS` is insufficient. For phases 1–2, adapt Ztls-local build inputs to select the sibling's matching headers and task-local core/OpenSSL/Fusion outputs at compile, link, and runtime. Use the existing sibling build when compatible; do not install over shared system libraries. Record exact paths and generated commands in the phase log. Verify loaded-library paths and linkage before accepting test results. In phase 2 inspect demangled symbols to establish C++ linkage for all migrated core/backend entry points.

In phase 3, the in-scope Ztls source/unit-test/integration-test targets stop consuming external core, OpenSSL-adapter, and Fusion zpicotls libraries and include paths. Retain libcrypto flags. Shared top-level configuration and frozen `ztls/example` / `ztls/interop` metadata are left intact; do not rerun a repository-wide configure/build to remove their dependency. Local source lists, include paths, link inputs, and generated Ztls Makefiles may be updated without changing the existing build mode. After embedding, verify that Ztls and its checkpoint binaries neither link nor load external zpicotls libraries, including transitively through Fusion.

For each checkpoint, build changed zpicotls targets first in phases 1–2; from phase 3 they are part of `libZtls`. Build `ztls/src`, then `ztls/test`, then run `make -C ztls/test test`. Build `ztls/itest` and run `make -C ztls/itest test` for the existing integration suite on the current platform. All are Ztls-owned targets. Build unchanged dependency artifacts only when needed and under their existing configurations. Do not use top-level targets that traverse dependents. Use the shared eight-job jobserver rather than independent `-j8` builds. Record commands, artifact selection, results, and changes in a per-phase log; remove only this task's temporary/test/crash residue.

### 1. Delete unused code

Establish and record the retained call/dependency closure from both consumers, including callbacks, algorithm descriptors, and conditional backend paths. Remove proven-unused backends, tools, socket/logging I/O, and support routines; remove TLS 1.2 machinery even where old fixtures use it. Preserve TLS 1.3 certificate verification, SNI/ALPN, client authentication, tickets/resumption, async signing, alerts, KeyUpdate, and retained QUIC epoch/transport-parameter/early-data behavior. Record exposed customization before pruning it; absence from one default run is not proof of non-use.

Working inputs are sibling `lib/picotls.c`, `lib/openssl.c`, `lib/fusion.c`, `include/zpicotls.h`, `include/zpicotls/openssl.h`, `include/zpicotls/fusion.h`, their transitive helper files, and `CMakeLists.txt`. Record the exact retained/deleted file manifest as phase 1's first work product. Retain required provenance and license notices. Do not delete test coverage merely because its current harness links an unused backend.

Two bounded integration adjustments are part of pruning:

* Replace TLS 1.2 imported-state setup in `ztls/test/ZtlsRxPacketTest.cc` and `ztls/test/ZtlsRxStubTest.cc` with a real in-memory TLS 1.3 client/server handshake, reusing existing test credentials. Keep allocator geometry, fragmentation, authentication failure, provisional-plaintext disposal, provider/stub delivery, partial-record close/reconnect, stale-input rejection, and release/ownership assertions. In `ztls/test/ZtlsBufHookTest.cc`, remove TLS-1.2-only suite overrides, import helpers, record/version assertions, and handshake-rejection setup; retain or transfer applicable generic buffer assertions to its existing TLS 1.3 cases. Preserve an unsupported-version rejection case using wire input without the deleted TLS 1.2 descriptors/import API. Update `ztls/test/README.md` to describe these TLS 1.3 fixtures and preserved assertions. The buffer-hook test itself remains through phase 5. Scan all in-scope Ztls tests for TLS 1.2 imports/descriptors before deleting the production declarations. Do not add a new production import-state API to preserve these fixtures.
* Path-based certificate setup currently calls dependency-owned file I/O through `Ztls::Pico::load_certificates` in `ztls/src/ZtlsPico.cc`. Keep the path-based setup API, but move required file-reading responsibility to that existing Ztls setup boundary before deleting it from the dependency. Preserve PEM acceptance, certificate order, storage ownership, and failure behavior. Do not substitute `load_certificates_der` blindly: it performs additional key/chain checks. This is the minimum required I/O separation, not an early engine move or crypto redesign. The exact helper/file split is recorded in the phase 1 manifest.

Adapt `ztls/src/Ztls.hh`, `ZtlsPico.hh`, `ZtlsPico.cc`, affected Ztls tests, and their local build rules only as necessary for removals and those adjustments. Retain code needed by frozen Zquic without editing it.

**Checkpoint: build and test `ztls`.** Include the TLS 1.3 replacement fixture and retained certificate-file setup behavior.

**Explicit exclusions:** No C++ conversion/linkage changes (2); no engine relocation/embedding or dependency removal (3); no prefix/namespace/macro migration (4); no general Z utility substitution (5); no new classes, state consolidation, ownership redesign, hook elimination, or `ZtlsPico*` removal (6); no general guideline sweep (7). A required utility is not unused just because Z has an equivalent.

### 2. Mechanically port to C++

Build the retained sibling implementation, including Fusion and the OpenSSL adapter, with clang as C++ and with C++ symbols. Adapt C-only constructs and declarations just enough to compile; preserve algorithms, control flow, allocation patterns, ownership, and interfaces apart from language/linkage necessities. Keep the current prefixes and existing files/structure where possible; source-language build properties can select C++ without an architectural rewrite.

Remove C linkage from all retained protocol/backend declarations and definitions, including the ported OpenSSL adapter. `extern "C"` is permitted only at genuine external-library boundaries such as libcrypto. Adapt `ZtlsPico*`, other Ztls call sites, and tests to the matching declarations. Record frozen consumers' future changes without applying them.

**Checkpoint: build and test `ztls`.** Confirm matching rebuilt headers/libraries are selected and ported entry points have C++ linkage.

**Explicit exclusions:** No embedding/dependency removal (3); no prefix/namespace migration except identifiers illegal in C++ (4); no utility substitution (5); no classes/templates, state relocation, ownership redesign, hook elimination, or `ZtlsPico*` removal (6); no broad style/refcounting/sharding changes (7).

### 3. Embed in Ztls

Move the retained phase 2 code and required headers into `ztls/src` and compile it into `libZtls`. This includes the core, OpenSSL adapter, Fusion implementation, and Fusion adapter. Use the phase 1 manifest for exact source-to-destination mapping and record the moves. Make declarations reached from public Ztls headers available through Ztls-owned include paths and package headers. Keep implementation-only headers in a private subtree if needed. From this checkpoint, consumers of the migrated `libZtls` and its headers require only Ztls for the embedded engine, with no external zpicotls headers, include paths, or link-time or runtime library dependencies. Frozen consumers continue to use their existing installed artifacts until their deferred migration.

Modify `ztls/src/Makefile.am`, `ztls/test/Makefile.am`, `ztls/itest/Makefile.am`, and affected Ztls includes to use the embedded implementation. Retain Fusion's required compilation alignment/ISA settings. Remove Ztls-local external zpicotls links and runtime search paths; retain libcrypto. Apply existing `ZtlsAPI` / `ZtlsExtern` visibility annotations to retained declarations referenced across the `libZtls` boundary, including backend descriptors and globals used by Ztls templates and tests. Keep internal implementation hidden; do not override the existing `-fvisibility=hidden` configuration or introduce new wrappers. Preserve `ZtlsPico*` as the adaptable integration boundary. Do not extract Fusion into a separate interface or package. Leave frozen consumer/package metadata and shared configuration they still need unchanged.

**Checkpoint: build and test `ztls`.** Compile an in-scope translation unit through the public Ztls headers with external zpicotls headers and include paths excluded. Verify that `libZtls` exports the required entry points and descriptors, the checkpoint binaries resolve them there, and the link and runtime dependency closure contains no external zpicotls library.

**Explicit exclusions:** No prefix/namespace/macro migration (4); no utility replacement (5); no structural/API redesign, state consolidation, hook elimination, or `ZtlsPico*` removal (6); no general guideline alignment (7).

### 4. Rename all names

Replace ordinary `ptls`-prefixed names with names in namespace `Ztls_`; rename `PTLS_...` macros to `Ztls_...`. Propagate definitions, declarations, Ztls integration references, and tests without compatibility aliases. Preserve legal intermediate representations of the connection and Tx structures; they need not receive their final phase 6 class shape now. Record the rename map for future frozen-consumer migration.

`ZtlsPico*` remains the integration structure during this phase and may adapt to all renamed symbols. Its final elimination, and removal of remaining integration/filename terminology, occurs in phase 6.

**Checkpoint: build and test `ztls`.** Check migrated symbol/macro naming and absence of compatibility aliases.

**Explicit exclusions:** No utility implementation replacement (5); no classes/templates, ownership or API redesign beyond renaming, state consolidation, hook elimination, or `ZtlsPico*` removal (6); no broader naming/style/refcounting/sharding sweep (7).

### 5. Replace overlapping utilities

Work bottom-up through `zu`, `zm`, `zt`, and `ze`, then use appropriate Zi utilities under the facility boundary above. Replace overlapping allocation/container/string/clearing/logging helpers with existing Z APIs. Use `ZuDerive` for heap-identified types, `ZuClear` for secrets, and identified Z heaps. All `ZmObject`-derived dynamically allocated types use concrete identified `ZmNHeap` allocation. Meet Fusion's alignment through its backing `ZmVHeap` configuration/element alignment.

Use the disposition table below for storage destinations. Apply only substitutions that preserve the current owners, lifetime, hook architecture, and connection/Tx representation, with necessary local call-site and cleanup adaptation. Existing classes/templates may be used as utilities; that does not authorize redesigning the surrounding protocol into new classes. For every retained utility, record the replacement API or the specific phase 6 structural change preventing replacement now. Resolve overlapping utilities during the designated substitution/refactor phases, not as an unrelated phase 7 cleanup.

In particular, adapt `ZtlsPico*` and the retained hook implementations as needed, but keep their architecture until phase 6. A changed allocation function must have matching disposal and preserve secret clearing and alignment. Allocations migrated to Z heaps/arrays/scratch adopt the existing `ZmHeapFail` policy; remove their obsolete malloc-style null/OOM branches and do not invent a nullable Z allocator layer. Preserve recoverable errors from libcrypto, provider/capacity admission, and other separately fallible operations. Do not put a live backend context into relocating array storage without the required lifecycle refactor. Preserve libcrypto allocation/free APIs for opaque libcrypto objects.

**Checkpoint: build and test `ztls`.** Verify changed storage semantics and that no frozen dependency source was modified.

**Explicit exclusions:** No connection/Tx/handshake consolidation, new owner classes, scratch lifetime redesign, signing-closure redesign, direct buffer integration replacing hooks, or `ZtlsPico*` elimination (6); no general style/refcounting/sharding sweep (7). Refactor-stage proposals are not prerequisites to finish phases 1–5.

### 6. Refactor into natural C++ and eliminate the integration layer

Consolidate the retained `ptls_t`, `ptls_tx_t`, and existing handshake state **directly into `Ztls::Cxn`**. There is no intermediate connection-state member object and no separate handshake object. Remove both old outer state allocations. Use immutable, mutable shared/contended, Rx-owned, and Tx-owned member groups, starting both thread-owned groups with `alignas(Zm::CacheLineSize)`. Current ownership-group precedent is in `ztls/src/Ztls.hh` on `Link`; move the relevant state into the connection deliberately. Keep transient handshake material's retirement distinct from connection-lifetime traffic/exporter state.

Replace detached-Tx allocation with an explicit post-handshake ownership handoff of the connection's Tx-owned members. Preserve generation checks, key-update ordering, asynchronous signing completion/retirement, reconnect behavior, and orderly teardown. Rx and Tx operate only on their own mutable state; physical connection integration dispatches cross-thread work. Do not share one mutable crypto context across the two owners.

Eliminate buffer hooks on both sides entirely. Existing and migrated code directly use `Zi::IOBufAllocator` and Zi buffer ownership/types. Remove hook registration, callbacks, origin adaptation and instrumentation used solely by the hooks. Preserve provider/allocator selection, alignment/capacity, packet admission, and buffer release. Publish received plaintext only after authentication. Preserve direct packet-backed output and justified alternate-key scratch paths; do not add hidden gathering buffers.

**Delete `ztls/src/ZtlsPico.hh` and `ztls/src/ZtlsPico.cc`.** Absorb their retained functionality into the native implementation, update all Ztls callers/build inputs/tests, and remove the old integration namespace and legacy `zpicotls`/`picotls`/`Pico` implementation terminology. Replace `ZtlsBufHookTest` with coverage of direct allocator behavior; retain its relevant assertions, not its obsolete hooks. Final in-scope runtime code, public integration, and `ztls/src`, `ztls/test`, and `ztls/itest` build/test references contain no legacy shim or external zpicotls dependency. Required upstream attribution/license/provenance records remain; frozen consumer references, including `ztls/example` and `ztls/interop`, are deferred outside the migration scope.

Apply the final storage dispositions below where they require structural changes. Introduce natural C++ classes/templates as useful for the retained behavior, not as a new universal transport/provider framework.

**Checkpoint: build and test `ztls`.** Exercise direct allocator behavior, Rx/Tx separation, rekey, async completion/cancellation/reconnect, and removal of all old hooks/integration files.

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
| 4 | Cipher and AEAD contexts | Final representation remains unselected; preserve current representation through phase 5. See proposal below. |
| 5 | Key-exchange and handshake state | Direct members of `Ztls::Cxn`; no separate object or allocation for the handshake state. Use heap-identified `ZtArray` / `ZtBArray` / `ZtCArray` for owned variable-length members as appropriate. |
| 6 | Decoded ClientHello | `ZtScratch` with heap-identified `ZtArray`; stack scratch with heap fallback, scoped to processing. |
| 7 | Collected extensions | `ZtScratch` with heap-identified `ZtArray`. |
| 8 | Certificate collections | Heap-identified `ZtArray`. |
| 9 | Async signing job | Heap-identified `ZmFn` with lambda capture/context; operation state belongs to the connection's handshake state. |
| 10 | Fusion AES keys | Heap-identified `ZtBArray` or `ZtArray`. |
| 11 | Fusion GHASH precomputation | Heap-identified `ZtArray`. |
| 12 | Fusion scratch | `ZtScratch` with heap-identified `ZtBArray`. |
| 13 | SNI/ALPN strings | Heap-identified `ZtCArray`. |
| 14 | Pending handshake secrets | Heap-identified `ZtBArray`. |
| 15 | Optional exporter secrets | Heap-identified `ZtBArray`. |
| 16 | Certificate-request bytes | Heap-identified `ZtBArray`. |
| 17 | Retained ECH / certificate compression | Heap-identified `ZtBArray`. |
| 18 | Logging | `ZiLog` / `ZeException`, captured lambdas, and established Z patterns/macros. No dependency-owned socket/file logging. |

Use `ZuClear` on secrets before replacement, retirement, or release. Existing `ZtArraySecret<true>` may handle primitive-array clearing; structured crypto entries need appropriate member cleanup. Track initialized lengths, not just capacities, and preserve clearing on both scratch paths. Meet Fusion's alignment using the backing `ZmVHeap`; do not modify frozen allocator APIs.

`ZtScratch` takes the `ZuDerive`-named **array type**. Initialize decoded ClientHello and extension terminators explicitly. Scratch references and borrowed input views must not escape their valid invocation. Distinguish absent CertificateRequest from a pending request with an empty context. Preserve NUL termination where C-string consumers require it while keeping protocol lengths authoritative. Preserve certificate chain order and ownership, and retain libcrypto-managed X509/key/context lifecycles. Captured log data must remain valid until formatting executes. These are preservation constraints, not additional architectural layers.

**Item 4 proposal — not an author decision:** Use noncopyable RAII cipher/AEAD value members in their owner groups, with small control state inline and libcrypto handles released through libcrypto. Where dynamic backend backing remains necessary, use a `ZuDerive`-named, identified, suitably aligned typed `ZtArray` with stable storage until disposal. Fusion storage follows items 10–11 without duplicate copies. Reuse contexts across records; preserve rekey and authentication behavior. Choose the final representation before changing it in phase 6. Phases 1–5 do not depend on this choice.

### 7. Align with Z guidelines

Complete the general naming, style, reference-counting, sharding, and lifetime alignment within Ztls using the existing framework. Verify connection member grouping/alignment, the allowed Zi utility versus prohibited transport dependencies, heap IDs and `ZuDerive`, secret erasure, and absence of the old integration/hook machinery. Finish Ztls documentation and record the migration map for deferred consumers without modifying them.

**Checkpoint: build and test `ztls`.** Repeat the recorded baseline workloads under the same configuration and report measured changes and any unmeasured goals separately.

**Explicit exclusions:** No later implementation phase is defined. No protocol expansion, independent backend/package project, unrelated optimization/redesign, dependency source changes, or dependent rebuild/retest.

### Verification coverage and remaining design work

Preserve and adapt existing Ztls unit/integration coverage throughout, including the standalone crypto coverage below. The mandatory suite is not permission to discard dependency-owned protocol coverage: identify retained cases in sibling `t/picotls.c`, `t/openssl.c`, `t/fusion.c`, `t/exact-rx.c`, and `t/vector-tx.c` during phase 1, and put the required cases/vectors in Ztls-owned test targets. Do not drag unused minicrypto/CLI/socket harnesses into production to run them. Keep assertions for handshake/resumption, certificate failure/client auth, ALPN, fragments/truncation/bad tags, provisional plaintext, Tx vector and serial paths, KeyUpdate, async retirement, and allocator ownership. Retained QUIC engine cases run under Ztls-owned tests; do not build or test Zquic itself.

The precise closure/file manifest and selected test extraction are phase 1 work products, not an excuse to redesign classes early. The final cipher/AEAD representation, detailed phase 6 handoff/retirement interfaces, ticket upgrade/rollback policy, and performance harness/acceptance thresholds still need decisions before the transformations they govern. Preserve current ticket behavior through phases 1–5. No late-phase design choice authorizes broadening an earlier phase or changing frozen modules.


## Existing standalone crypto contracts to preserve

These contracts apply to the existing standalone cryptographic APIs. They do not dictate the representation of migrated TLS hash/HMAC/cipher contexts, override the 18 allocation dispositions, or select item 4's TLS cipher/AEAD proposal. In particular, an opaque libcrypto context continues to use libcrypto allocation/free APIs even when its owner or port-owned storage uses Z facilities.

Preserve these behaviors at every phase checkpoint. Phases 1–5 make only the adaptations assigned to each phase; they do not redesign these APIs. Phase 6 integrates retained protocol functionality and removes the old integration layer while preserving standalone operations and their error boundaries. Any discovered baseline discrepancy is recorded separately, rather than silently expanding an early phase into a standalone crypto rewrite.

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

Check fallible EVP calls and expected output lengths. Native allocation/provider/EVP failure must not produce a successful cryptographic result. Preserve the distinction from the Z allocation policy in phase 5.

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

Use HKDF/SHA256 extract-only, expand-only, and extract-and-expand respectively. Extract requires 32 output bytes. Expand/derive permit up to `255 * 32` bytes and treat zero output length as success without a native derive call. Reset parameters before every derivation and supply explicit empty salt/key/info so earlier parameters cannot leak into later operations. Clear the supplied output span on failure.

HPKE uses one initialized owner per schedule for all four labeled derivations. Age's HKDF helper uses one owner and derive call. Preserve empty inputs, HPKE version/suite/label/length/context bytes, Age salt/info, and secret cleanup on every exit.

`Ztls::ChaCha20Poly1305` is a noncopyable/nonmovable owner of one `EVP_CIPHER_CTX`, with empty default construction, nonthrowing destruction, `bool init(bool encrypt, ZuBSpan key)`, and:

```cpp
bool seal(ZuBSpan nonce, ZuBSpan aad, ZuBSpan input, ZuSpan<uint8_t> output);
bool open(ZuBSpan nonce, ZuBSpan aad, ZuBSpan input, ZuSpan<uint8_t> output);
```

The algorithm uses a 32-byte key and 12-byte nonce. Process AAD before data; seal appends the 16-byte tag, while open separates and verifies it before success. Validate direction, fixed sizes, arithmetic, and capacity before native writes. Leave excess output capacity unchanged. Preflight failure publishes no plaintext; insufficient capacity clears the supplied span. Once processing begins, failure clears the complete intended result prefix.

Support disjoint buffers and exact in-place data operation. Partial overlap remains an unsupported caller precondition; do not add gathering/scratch copies to support it. Process data/AAD in updates no larger than `INT_MAX`, using size-based cursors and checking reported lengths, without narrowing or imposing a new public length cap. Preserve empty-span validity and the small, cleared finalization scratch used for empty plaintext.

Reuse the context/key across Age chunks with a new nonce per chunk. HPKE uses its derived nonce at sequence zero; Age wrapping uses an all-zero nonce. Age payload nonces comprise four zero bytes and a big-endian eight-byte `(counter << 8) | final`, with the 56-bit counter limit, empty-payload, and final-chunk behavior preserved. On Age read failure, clear all accumulated produced plaintext, including earlier authenticated chunks. HPKE clears the entire expected plaintext prefix on failure. Do not publish provisional plaintext.

The older requirement to retain `Pico::AeadCtx` / `CipherCtx` indefinitely is superseded for the in-scope implementation by phase 6. Frozen QUIC consumers remain deferred. The existing standalone ChaCha20-Poly1305 class does not decide the migrated TLS cipher/AEAD representation.

### Initialization and erasure

`cryptoInit()` retains a thread-safe function-local static result from `OPENSSL_init_crypto(OPENSSL_INIT_LOAD_CONFIG, nullptr) == 1`, reporting failure and installing no protocol hooks. `Random::init()` uses it; out-of-line `Random::random()` preserves empty-span success and uses `RAND_bytes_ex` with a size-based length after initialization.

Through phase 5, retained protocol initialization first initializes crypto and installs callbacks once using thread-safe initialization; do not replace/reinstall hooks after protocol use begins. Preserve `Ztls::init()` initialization-failure reporting through `ZeException` and the TLS context setup error callback's false result. Phase 6 removes hook installation and all Pico initialization plumbing while retaining native initialization, failure reporting, and concurrency behavior. Standalone operations remain independent of protocol setup. Frozen consumer initialization paths are not migration work here.

Use the newer plan's `ZuClear` erasure policy for port-owned secret storage and phase 5 substitutions, retaining the old plan's exact clearing extents and lifetime points. Do not carry forward its instruction to replace erasure calls with `OPENSSL_cleanse` as the chosen migration primitive. Libcrypto-owned resources retain native disposal.

### Standalone regression coverage and exclusions

Retain the existing Ztls-owned tests and the contracts they exercise. Preserve required coverage as part of the seven existing checkpoints; do not introduce the older six-phase sequence, dependency/dependent testing, or a new build configuration. Record baseline coverage gaps and handle tests needed by a transformation within that phase.

| Test | Assertions to retain |
| --- | --- |
| `ZtlsCryptoTest` | SHA1/256/384/512 and SHA3/SHAKE known answers. Preserve multi-update hashing, repeated snapshots, update after snapshot and reset, HMAC finish/reset/rekey, empty/short/block/long keys, fixed eight-byte counter messages, and invalidated-owner recovery. |
| `ZtlsCryptoFailTest` | Separate-process unavailable-provider setup; MD/HMAC exceptions and boolean KDF/AEAD setup failure; invalidated-owner clearing and cleanup. This is not exhaustive native-allocation failure injection and requires no production fault-injection API. |
| `ZtlsKDFTest` | HKDF extract/expand/derive known answers, maximum/empty outputs, scrypt, context reuse, invalid inputs, and clearing. |
| `ZtlsAEADTest` | Known answers, invalid tags/AAD, exact in-place operation, empty data, short buffers, setup-failure recovery, context reuse, clearing, and unchanged tails. |
| `ZtlsInitTest` | Successful standalone initialization independent of protocol setup and successful concurrent and repeated protocol initialization. Use completion synchronization such as `ZmBlock` or `ZmSemaphore`. Retain callback-stability assertions through phase 5. In phase 6, exercise successful protocol initialization through the public entry point as the hooks are removed. |
| `ZtlsAgeTest` | Existing vectors, empty payloads, exact chunk boundaries, truncation/final-bit failures, and failure after an earlier successful chunk with accumulated plaintext cleanup. |
| `ZtlsHPKETest` | Public round-trip/tampering behavior, early-failure plaintext clearing, unchanged tails, and an external fixed-input hybrid HPKE decryption vector. |

Run these under the current Ztls configuration and checkpoint discipline. Do not build or execute the frozen `ztlsageinterop` consumer from the older plan; retain Ztls-owned format/vector assertions. The older ASan/LSan/memcheck/platform matrix does not add build variants or override the reviewed configuration constraints.

Keep `ZtlsTOTP.hh/.cc` behavior unchanged: the documented native-endian truncation discrepancy is a separate behavioral issue. Preserve its documentation in `ztls/README.md`; do not add clock injection or clock-dependent TOTP vectors for this migration. Fixed-counter HMAC known answers test the primitive, not TOTP conformance. Preserve working long-key HMAC support rather than restoring its former limitation.

## Allocation review qualifications

The [focused allocation review](review_context/ztls-embedded/allocation_disposition_review.md) supplies additional implementation qualifications to the 18 dispositions above. Apply them within the designated phases:

- Replacing allocation APIs does not itself reduce allocation count. Measure wrapper/pointee allocations, retained capacity, and copies. Fusion currently combines key/table storage; splitting it must not be assumed to save memory. Reuse backing where lifetimes allow, without sharing mutable Rx/Tx contexts.
- Use typed ownership for live contexts, with construction/destruction and stable addresses. Growing arrays must not invalidate backend pointers or callback arguments. Derive backing alignment from an appropriate element type/configuration; a byte array alone does not establish SIMD alignment. Dispose native resources before clearing/releasing their port-owned backing.
- A signing continuation is not the complete async operation. Keep digest/job/wait state in connection handshake state; preserve readiness/resumption/cleanup, generation checks, and callback retirement before state destruction. Do not create a connection-owned closure with a strong capture back to the same connection. Any required transport dispatch remains in Ztls integration, outside migrated protocol/crypto operations.
- Decoded ClientHello scratch uses the identified array type, with a constructed and initialized entry. Extension scratch preserves the legacy entry limit and terminator while those interfaces remain. Callbacks may not retain descriptors or borrowed input views beyond their lifetimes.
- Certificate arrays must distinguish owned DER data from views. Reuse existing certificate vocabulary where appropriate; libcrypto verification collections remain libcrypto-owned. Retire ephemeral handshake secrets at their actual endpoint, while exporters may persist for the connection lifetime.
- Allocate Fusion overlap scratch only when needed and clear it on both stack and fallback paths. Preserve initialized lengths for AES/GHASH and secret arrays; spare capacity is not an initialized-secret length. `ZtCArray` does not itself guarantee the NUL required by C-string consumers.
- Heap-identified `ZmFn` captures need not force allocation; keep captures small and avoid copying handshake state. Logging captures must own data needed for deferred formatting. Preserve CertificateRequest absence versus empty-context presence.
- Direct `IOBufAllocator` use must preserve provider-owned packet backing, private receive plaintext, allocator/owner selection, capacity/alignment, admission results, and release semantics. Capacity rejection is separately fallible even under `ZmHeapFail`; secret/scratch array dispositions do not automatically turn those objects into I/O buffers.

These qualifications do not add new classes before phase 6, modify frozen facilities, select the outstanding cipher/AEAD proposal, or make the later interface, ticket-policy, and measurement decisions complete.
