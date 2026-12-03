# Ztls C++ port repair plan

**Status:** Implementation in progress; see [execution results](ztls_repair2_results.md)  
**Date:** 2026-11-20  
**Scope:** All five defect classes in [defects.md](./defects.md), including the
imported engine filenames identified during planning.

## Objective and constraints

Finish the C++ conversion of the embedded Ztls engine. Replace its C object
model with constructed C++ objects, virtual behavior and real inheritance;
update its names, comments and dependent callers together.

Use the current dirty working tree as the starting point. Preserve the repairs
already present from [ztls_repair.md](ztls_repair.md), including growable
inline lists, structured errors, asynchronous signing retirement, named heaps,
application-byte telemetry and the raw-handshake driver. Earlier interrupted
builds are not evidence that this migration passes verification.

Ztls dependencies are frozen. Do not change `zu`, `zm`, `zt`, `ze`, `zf`, `zi`,
`zdbus`, OpenSSL or other dependency implementations to accommodate this port.
Change Ztls and its dependents, particularly Zquic, as their interfaces require.
Do not add old-name aliases, compatibility overloads or C dispatch-table
wrappers to preserve the previous Ztls API or ABI. Rebuild consumers.

The requested virtual interfaces take precedence over the general preference
for static polymorphism in [CPP.md](./docs/CPP.md). Keep concrete inner crypto
loops statically compiled; dispatch at operation boundaries. Preserve the TLS
wire format, algorithms, negotiation order, constant-time primitives, error
results, buffer ownership, Rx/Tx affinity and secret-clearing guarantees.

## Defect coverage and current evidence

The examples below were inspected in the working tree at revision
`92423e40ac2f1585a9a73cc1705a69831a828a9d`, with local changes. They are starting
points for a complete inventory, not an allow-list that limits the repair.

| ID | Defect | Current examples | Required end state |
| --- | --- | --- | --- |
| D1 | C multiline comments | Documentation and inline `/* ... */` comments in `ZtlsEngine.hh`, `ZtlsFusion.hh` and the engine implementations; additional occurrences elsewhere in Ztls | Repository-owned C++ uses `//` comments, preserving documentation, licenses and preprocessor behavior. |
| D2 | Function-pointer data members implementing behavior | `cipher_context_t`, `aead_context_t`, `hash_context_t`, algorithm descriptors, `message_emitter_t`, callback macros, `verify_certificate_t`, `context_t::random_bytes`, handshake extension hooks and `Cxn::certificate_verify` | Behavioral interfaces use virtual member functions and derived implementations. Mandatory operations are abstract where appropriate; optional behavior has an explicit contract. |
| D3 | Storage following a base-shaped C struct | `cipher_new` and `aead_new_direct` allocate `context_size` bytes, initialize a prefix and let `setup_crypto` interpret the rest. OpenSSL, Fusion and hash implementations embed `super` and recover enclosing objects by address | Factories construct complete concrete types. Contexts inherit their interface bases. Allocation, destruction and member access never depend on trailing object storage or a base subobject being at offset zero. |
| D4 | C struct declarations and tag aliases | `typedef struct st_cipher_context_t { ... } cipher_context_t`, `typedef const struct ...`, forward tag typedefs, macro-generated callback structs and Fusion typedefs | Native C++ declarations, forward declarations and necessary `using` aliases; no duplicate `st_*` tag and public typedef naming system. |
| D5 | C type naming and casing | `cipher_context_t`, `key_exchange_algorithm_t`, `openssl_sign_cert_t`, `st_client_hello_t`, `fusion_aesgcm_context_t` and enum tags | Concise PascalCase types and camelCase members/methods, following the repository's 28-byte naming limit. Library filenames also follow the module-prefix/CamelCase convention. |

Inspect every existing Ztls C++ source/header directory: `src`, `src/engine`,
`test`, `itest`, `example` and `interop`. Include generated declarations emitted
by Ztls-owned macros and test-only provider implementations. Expand to any new
module source directories discovered during implementation. Search dependent
callers across the repository before changing exported declarations.

## 1. Establish the migration inventory

Record the revision, configuration, local diff and untracked source files.
Inventory each owned type, function-pointer member, callback macro, allocation
and containing-object recovery cast. For each polymorphic family record:

- creator and owner; whether storage is static, embedded, stack or allocated;
- mandatory operations, optional operations and absence/failure semantics;
- concrete implementations, alignment, initialization failures and release paths;
- secret-bearing members and how they are cleared;
- every caller, including overrides and field assignments in tests and Zquic.

Distinguish behavioral members from function-pointer parameters and genuine
foreign ABI declarations. For example, OpenSSL's async job entry point and RSA
method callbacks require C-compatible functions. Keep static adapter functions
at those call boundaries. `VaultStoreFn` is a dynamic-module factory function
type, not an object dispatch table; preserve the `ZtlsVaultStore` factory symbol
and its required ABI while using normal C++ alias syntax internally. External
OpenSSL types and generated third-party declarations retain their native names.
Document each retained boundary with its owning API and reason.

Do not replace a callback-table member with a stored `ZmFn`, another raw
function pointer or an opaque `void *` dispatch table and call that a virtual
interface conversion. Existing framework continuations, such as the owned
asynchronous signature resume/retire functions, are a different mechanism;
preserve their scheduling and lifetime contracts.

## 2. Rename files and native data types

Apply these library file renames, retaining the `src/engine` directory:

| Current path | New path |
| --- | --- |
| `ztls/src/engine/tls13.cc` | `ztls/src/engine/ZtlsTLS13.cc` |
| `ztls/src/engine/openssl.cc` | `ztls/src/engine/ZtlsEngineOpenSSL.cc` |
| `ztls/src/engine/fusion.cc` | `ztls/src/engine/ZtlsFusion.cc` |
| `ztls/src/engine/hpke.cc` | `ztls/src/engine/ZtlsEngineHPKE.cc` |
| `ztls/src/engine/certificate_compression.cc` | `ztls/src/engine/ZtlsCertCompression.cc` |
| `ztls/src/engine/certificate_compression.h` | `ztls/src/engine/ZtlsCertCompression.hh` |

Update `ztls/src/Makefile.am`, the compression header's include guard and all
includes, including `ZtlsRawHandshakeTest.cc`. Keep Fusion's ISA options attached
only to its renamed implementation target. Update current-path links in
`ztls/src/engine/README.md`, `ztls/src/EGM.md` and other maintained documentation.
Keep upstream filenames only when explicitly describing provenance. Historical
audit/repair documents may retain their original-path evidence; distinguish it
from current source navigation. Regenerate build files through `z.config`.

Create a complete old-to-new type map. The following names establish the
convention; include the remaining owned helper, callback and enum types:

| Old name | New name |
| --- | --- |
| `context_t` | `Context` |
| `buffer_t` | `Buffer` |
| `key_schedule_t` / `st_key_schedule_t` | `KeySchedule` |
| `key_exchange_context_t` | `KeyExchangeContext` |
| `key_exchange_algorithm_t` | `KeyExchangeAlgo` |
| `cipher_context_t` | `CipherContext` |
| `cipher_algorithm_t` | `CipherAlgo` |
| `aead_context_t` | `AeadContext` |
| `aead_algorithm_t` | `AeadAlgo` |
| `aead_suppl_enc_t` | `AeadSupplement` |
| `hash_context_t` | `HashContext` |
| `hash_algorithm_t` | `HashAlgo` |
| `cipher_suite_t` | `CipherSuite` |
| `message_emitter_t` | `MessageEmitter` |
| `handshake_properties_t` | `HandshakeProps` |
| `openssl_sign_cert_t` | `OpenSSLSignCert` |
| `openssl_verify_cert_t` | `OpenSSLVerifyCert` |
| `fusion_aesgcm_context_t` | `FusionGcmContext` |

Use `struct CipherContext;` for forward declarations and one native C++ type
definition. Remove `st_`, `en_` and `_t` naming from owned types, including
macro-generated names. Convert enums using the repository's enum conventions,
not `enum class`. Existing correctly named types, including `Bytes` and
`CertificateChain`, need no cosmetic replacement.

Audit constness explicitly: `typedef const struct ...` currently makes the
alias itself const. Its replacement must use explicit `const CipherAlgo *`,
`const HashAlgo *`, descriptor references and corresponding span element types
where required. Do not accidentally make algorithm catalogs mutable or slice a
polymorphic descriptor into a value array. Rename members and new virtual
methods with their users; avoid redundant component prefixes inside classes.

## 3. Replace crypto dispatch tables and raw context allocation

Convert each family with its declarations, providers and callers in one
coherent change. Data-only descriptors remain ordinary structs when they have
no behavior; descriptors with creation/operation behavior gain virtual methods.

| Family | Interface and implementation work |
| --- | --- |
| Key exchange | Replace `create`, `exchange` and `on_exchange` fields with virtual operations. Derive EC and EVP implementations from `KeyExchangeContext`; release native keys and contexts through their destructors. Replace the pointer-to-pointer/free-via-`release` callback protocol with explicit ownership and destruction at the same lifecycle points. |
| Cipher | Give `CipherContext` a virtual destructor and required virtual initialization/transform operations. Descriptor factories construct concrete OpenSSL or Fusion contexts and return a typed base pointer. Remove `context_size`, prefix assignment and `setup_crypto` field installation. |
| AEAD | Convert IV access, checked serial operations, one-shot/vector operations and disposal to methods. Preserve encrypt/decrypt mode preconditions, capability queries, provisional plaintext, tag rejection and supplementary encryption ordering. Required operations for an advertised interface must have real implementations; express direction-specific requirements through the interface hierarchy where necessary. Optional checked operations return the existing unsupported result and zero bytes written. Never substitute a successful no-op for an absent operation. |
| Hash/HMAC | Make update, finalization and cloning virtual operations with explicit ownership. Preserve snapshot-without-mutation and reset semantics. Separate finalizing a digest from deleting its object, and migrate every `HASH_FINAL_MODE_FREE` caller to the new destruction contract. HMAC's unsupported clone/snapshot behavior must remain explicit. Replace hash macros that generate function tables with typed derived implementations. |
| OpenSSL signing schemes | Replace the stored `scheme_md` function pointer with virtual digest selection in the scheme interface. Preserve the Ed25519 no-external-digest case and scheme preference order. Store references/pointers to complete scheme objects, not sliced base values. |

Factories allocate each fixed-size concrete type through its own first-base
`ZmNHeap<Concrete>` and named heap ID. Singleton-managed objects follow the
existing framework exception. Do not add a generic allocation base that hides
the concrete allocation size, nor custom `new`/`delete` forwarding overloads.
Do not null-check Z heap allocation; preserve native initialization failures
and clean up partially initialized objects through their normal destructors.

Use real inheritance for OpenSSL cipher/AEAD/key-exchange contexts, HMAC and
macro-generated hash contexts, Fusion CTR/AEAD contexts and both Fusion GCM
storage variants. Replace `super`-prefix composition used as inheritance,
`&ctx->super` upcasts, containing-object reinterpret casts and offset-zero
assertions with typed base conversions and virtual calls. Ordinary composition
is still appropriate for an owned native OpenSSL state or an independent value
member; do not turn every nested value into a base class.

Keep variable-length bytes, expanded keys and GHASH tables in explicitly owned,
heap-identified arrays, using existing secret-array facilities where applicable.
Preserve the 128/256-bit SIMD storage alignment and CPU feature selection. Move
width-specific GHASH access/growth into the concrete implementation instead of
recovering an appended storage type from an untyped base address.

Normal construction must establish every base and member lifetime. Remove
aggregate prefix assignment, whole-object `memcpy` cloning, and whole-object
`ZuClear`/`memset` on polymorphic objects. Clone native state and owned members
into a separately constructed object. Destructors clear all secret-bearing
members and release native resources without overwriting a live vptr, an array
owner or a base subobject. Preserve clearing on initialization failure as well
as successful destruction. Buffers whose sizes genuinely vary remain variable
storage; they do not become raw storage for an unconstructed derived object.

## 4. Convert engine hooks and retained callback state

Replace `Ztls_CALLBACK_TYPE_0`/`_1` and handwritten `cb` structs with named
interfaces and explicit derived implementations. Cover time, random generation,
ClientHello inspection, certificate emission/signing/verification/compression,
ticket encryption/saving, traffic-secret updates, extension handling and ECH
opener creation. Remove explicit `self` parameters from member operations.

Convert `MessageEmitter::begin_message`/`commit_message` and the local extension
decoder's behavioral field as well. Replace `Context::random_bytes` with a
typed random-source interface reference/pointer, and the handshake properties'
raw extension callbacks with a typed collector interface. Preserve existing
optional-hook defaults and borrowed-span lifetimes. A hook that currently means
"delegate" must still delegate, not report success without emitting output.

Replace certificate verification's `verify_sign` function pointer plus
`void *verify_data` result with an owned `VerifySignature` interface object.
The engine must destroy it exactly once after verification or any intervening
handshake failure, reinitialization or teardown. Its concrete OpenSSL destructor
owns native cleanup; empty byte spans no longer serve as an implicit destroy
call. Update `ZtlsCxn.hh`, credentials, transport callbacks and all fixtures
together so a typed owner replaces `Cxn::certificate_verify`'s C callback pair.

Embed or statically retain stateless callback implementations where their
owners already outlive all calls. Stateful callbacks follow their actual owner
and shard; adding virtual dispatch does not require an allocation per record or
a new reference back to the hub. Keep existing asynchronous signing jobs alive
through registration, readiness, repeated pauses and retirement. Do not destroy
a native paused job as a side effect of replacing a callback object.

Migrate callback definitions, installations, invocation syntax and test
wrappers in `Ztls.hh`, `ZtlsCredentials.cc`, `ZtlsEngineOpenSSL.hh`, the renamed
engine sources, all Ztls fixtures and `zquic/src/ZquicCrypto.hh`/`.cc`. Update
dependent tests and other discovered consumers. Test wrappers that formerly
removed callbacks by assigning null must express the same capability change in
their derived implementation and descriptor. Do not retain an old dispatch
table behind a new virtual facade.

## 5. Convert comments and finish declaration cleanup

Convert all C block comments in the scoped C++ sources and headers to `//`,
including multiline documentation and inline field comments. Preserve upstream
copyright, attribution and license text in full, changing only comment syntax;
leave standalone license documents intact. Keep preprocessor continuations
valid: a `//` introduced on a macro continuation must not swallow executable
tokens, and a trailing backslash must not accidentally extend a line comment.
Move explanatory comments outside a macro body when necessary.

Use lexical/token-aware edits. Distinguish real comments from comment-like
characters inside string literals, raw strings and fixture payloads, including
URLs. Do not modify test-vector bytes. A disabled diagnostic block must stay
disabled when its comment delimiters are converted; do not delete or activate
its probe code.

Finish the type/member inventory across all Ztls directories, including private
engine structs, enum tags, Fusion helpers, callback types and macro expansions.
Use exposed-data-first structs or private-data classes consistently. Keep
headers self-contained, follow `.hh` naming and header layout, use aliases to
preserve member alignment, and keep owned names within 28 bytes. Remove obsolete
layout and "stuff data at the end" documentation when its implementation is
replaced. Retain only documented foreign API spellings at actual boundaries.

## 6. Verify behavior, ownership and integration

Add `ztls/test/ZtlsEngineObjectTest.cc` to the normal test target for the new
object model. Test behavior and lifetime rather than reproducing declarations:

- Invoke concrete cipher, AEAD, hash and key-exchange implementations through
  their interfaces. Check results against existing known vectors/providers.
- Exercise a fixture with a secondary polymorphic base, proving calls and
  destruction work without an offset-zero assumption. Do not use `offsetof`
  on a polymorphic type to reintroduce that assumption.
- Verify successful creation, partial native initialization failure, reset,
  hash snapshot/clone independence and destruction through a base pointer.
  Require one native release and the matching concrete heap release.
- Verify alignment of both Fusion storage variants on supported hardware and
  clear secret state through a safe release observer or owned-buffer fixture;
  never inspect an allocation after it has been freed.
- Verify absent optional hooks, delegation and unsupported serial operations
  preserve their existing outcomes, including untouched/provisional output.

Extend or retain the behavioral coverage in `ZtlsCryptoFailTest`, `ZtlsPKTest`,
`ZtlsBufferTest`, `ZtlsTxPacketTest`, `ZtlsRxPacketTest`, `ZtlsRxStubTest` and
`ZtlsRawHandshakeTest`. Preserve N/N+1 list growth, ALPN preference, handshake
epochs, resumption, ECH behavior, KeyUpdate and payload-only telemetry. Cover
the verifier object's failure-before-CertificateVerify cleanup and invoke each
new hook family, including ticket and compression paths.

Keep `ztlsrxpackettest`'s native repeated-pause signing case independent of its
mock signer; require Rx progress, disconnect during registration, exactly one
release and stop completion. Adapt `ztlstxpackettest` and Zquic crypto,
packet-protection and handshake tests to the virtual interfaces. Preserve
Zquic's raw-handshake, secret publication, shard ownership and epoch retirement
contracts described in [its guidelines](./zquic/GUIDELINES.md).

After the final source edits, regenerate the renamed build inputs using
`z.config -c` with the recorded configuration options and prefix. Use a clean
top-level build for the final ABI migration. Build with `make -j8` before:

```sh
make -C ztls/test test
make -C ztls/itest test
make -C ztls/interop test
make -C zquic/test test
make -C ztls/interop -j8 ztlsageinterop
```

Run the age reference CLI round trips in both directions and compare recovered
bytes. Recheck the HTTP example's request bytes, output files and command-line
diagnostics. Verify `libZtls` uses libcrypto and has no libssl dependency.

Follow [BUILD.md](./docs/BUILD.md) for separate GCC/Clang, ASan/leak detection,
release and Valgrind configurations. Reconfigure through `z.config`; clean and
rebuild the entire enabled tree when changing build type. Keep configurations
in separate source/build copies if running them concurrently. Do not edit or
reconfigure a tree while its build runs. Record the exact source snapshot and
configuration for every result.

Exercise Fusion on a supported CPU and native vault paths on their supported
platforms. Record unavailable platform checks separately. Keep the previously
recorded optimized-libcrypto Memcheck diagnostic separate from Ztls results;
retain its independent reproducer and report any portable-path run explicitly.
Do not change frozen dependencies or silently suppress reports to obtain a pass.

## Completion criteria

The implementation report must map D1–D5 to changed files and current evidence.
Completion requires all of the following:

1. No C comment tokens remain in scoped, repository-owned C++ code; licenses,
   fixture bytes and macro behavior are preserved.
2. No owned behavioral function-pointer data members, callback-table macros or
   hidden equivalent tables remain. Foreign callback parameters/adapters have
   an explicit, reviewed boundary inventory.
3. No context-size prefix allocation, appended-object convention, fake `super`
   inheritance, whole-polymorphic-object clearing/copying or offset-zero
   containing-object recovery remains. All concrete contexts are constructed
   and destroyed with their matching allocation and secret-cleanup policy.
4. No owned C struct/tag-typedef pattern or legacy `_t`/`st_`/`en_` type naming
   remains, including declarations generated by owned macros. External native
   types are distinguished from owned declarations.
5. The filename and type maps are complete. Old library filenames do not remain
   in active build inputs, includes or current navigation; no compatibility
   aliases mask incomplete caller migration.
6. Current builds are warning-free and the required behavioral/memory checks
   pass, with unsupported or external limitations reported explicitly. Searches
   and AST inspection supplement runtime evidence; a successful build alone
   does not prove removal of the C object model.

This deliverable is an implementation plan. It does not resume the paused
repair run, start builds or claim these changes have already been implemented.
