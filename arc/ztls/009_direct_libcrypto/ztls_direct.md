# Direct libcrypto use in Ztls

## Objective

Make OpenSSL libcrypto the explicit cryptographic dependency of Ztls. Backend
substitutability, including a future minicrypto implementation, is no longer a goal.
Standalone cryptography should call libcrypto without passing through picotls
types or a backend-selection facade. Keep zpicotls for TLS protocol processing
and the adapters needed by TLS and QUIC.

This is an implementation plan; no migration has been performed yet.

## Scope and resulting structure

- `ZtlsMD` and `ZtlsHMAC` own libcrypto contexts and retain the required streaming
  behavior, with API changes propagated to their dependents.
- Age and HPKE use libcrypto HKDF and ChaCha20-Poly1305. Small shared helpers are
  appropriate for context ownership, authenticated encryption, and derivation;
  they must implement operations rather than describe interchangeable backends.
- Public-key operations, SHA3/SHAKE, scrypt, and general random generation already
  call libcrypto. Remove their artificial backend placement without rewriting
  working algorithms or duplicating their ownership and error-handling logic.
- Reduce `ZtlsBackend` to actual protocol integration, then give its remaining
  declarations a purpose-specific home, using `ZtlsPico` for picotls adapters.
  Remove `ZtlsBackend.hh` and `ZtlsBackend.cc` once their users have migrated.
- Retain picotls certificate callbacks, ticket helpers, cipher-suite descriptors,
  record sinks, buffer hooks, handshake state, and record processing. Fusion is
  a separate acceleration choice and remains supported.

Preserve serialized keys, certificates, Age files, HPKE ciphertexts, TLS/QUIC
wire behavior, and public cryptographic results. This is an intentional breaking
change. Source and binary compatibility are not requirements for any affected
API, type, namespace, header, symbol, or initialization contract. Propagate changes
without restraint to all dependents, including libraries, applications, tests,
examples, and build inputs. Do not retain old interfaces, overloads, aliases,
forwarders, shims, or deprecated paths solely for backwards compatibility, and do
not introduce another interchangeable-backend facade. Keep existing interfaces
only where they remain the desired design, never to avoid changing callers.

## Detailed Implementation Plan

The decisions and file manifest below precede implementation. The phases at the
end specify atomic changes and verification gates. Read applicable repository
guidance through `AGENTS.md`, including the affected module rules. Preserve
unrelated working-tree changes. New C++ code follows the existing Z heap,
singleton, naming, and header rules.

### File-change manifest

Execution constraints from the subsequent user instructions and `REBUILD.md`
override the original build procedure: do not reconfigure, run `make clean`, or
rebuild any Ztls dependency, `zpkt`, or `zutcp`. Reuse the current configuration
unchanged, including its existing compiler flags. Coordinate all agent builds
through one eight-job make jobserver. Build only Ztls and affected dependents;
use supplemental make rules for newly registered sources without regenerating
configured files. Do not run unrelated phases of `REBUILD.md`.

Paths in each cell are exact repository-relative filenames, not directory globs.
The table records the known changes; it is not a restriction on dependent
propagation. Additional dependent files are in scope wherever the migration
requires them. Record newly discovered changes in the manifest as work proceeds;
no separate approval is required for those dependent updates. Generated Automake
outputs are regenerated through `z.config`; never hand-edit them. The planning
and review artifacts are separate from the implementation file inventory.

| Action | Paths | Purpose |
| --- | --- | --- |
| Create | `ztls/src/ZtlsAlg.hh`, `ztls/src/ZtlsAlg.cc` | Digest identifiers, metadata, EVP digest selection |
| Create | `ztls/src/ZtlsMD.cc`, `ztls/src/ZtlsHMAC.cc` | Concrete context ownership and streaming implementations |
| Create | `ztls/src/ZtlsKDF.hh`, `ztls/src/ZtlsKDF.cc` | HKDF/SHA256 and existing scrypt operation |
| Create | `ztls/src/ZtlsAEAD.hh`, `ztls/src/ZtlsAEAD.cc` | Reusable ChaCha20-Poly1305 operation |
| Create | `ztls/src/ZtlsPKOps.hh`, `ztls/src/ZtlsPKOps.cc` | Concrete EVP key owner and shared key operations |
| Create | `ztls/src/ZtlsRandom.cc` | Standalone RNG implementation |
| Create | `ztls/test/ZtlsCryptoTest.cc`, `ztls/test/ZtlsCryptoFailTest.cc`, `ztls/test/ZtlsInitTest.cc`, `ztls/test/ZtlsKDFTest.cc`, `ztls/test/ZtlsAEADTest.cc` | Crypto contracts, unavailable-provider failures, initialization |
| Modify | `ztls/src/ZtlsLib.hh`, `ztls/src/ZtlsLib.cc` | Remove inclusion cycle, declare crypto initialization and formatting |
| Modify | `ztls/src/ZtlsMD.hh`, `ztls/src/ZtlsHMAC.hh`, `ztls/src/ZtlsRandom.hh` | Replace backend calls with concrete operation owners |
| Modify | `ztls/src/ZtlsPK.hh`, `ztls/src/ZtlsKEM.hh`, `ztls/src/ZtlsKEM.cc`, `ztls/src/ZtlsCOSE.hh` | Key ownership, operation namespaces, hybrid-key lifetime |
| Modify | `ztls/src/ZtlsPico.hh`, `ztls/src/ZtlsPico.cc`, `ztls/src/Ztls.hh` | Protocol adapters, synchronized hooks, suite descriptors, TLS callers |
| Modify | `ztls/src/ZtlsAge.cc`, `ztls/src/ZtlsHPKE.cc`, `ztls/src/ZtlsSec.cc` | Direct HKDF/AEAD and relocated crypto operations |
| Modify | `ztls/src/ZtlsCOSE.cc`, `ztls/src/ZtlsVault.cc` | Translate streaming-crypto failures at existing result boundaries |
| Modify | `ztls/test/ZtlsPKTest.cc`, `ztls/test/ZtlsX25519Test.cc`, `ztls/test/ZtlsAgeTest.cc`, `ztls/test/ZtlsSecTest.cc` | Key-operation callers and migration assertions |
| Modify | `ztls/test/ZtlsHPKETest.cc` | Early-failure plaintext clearing and unchanged output tails |
| Modify | `ztls/test/ZtlsBufHookTest.cc`, `ztls/test/ZtlsTxPacketTest.cc`, `ztls/test/ZtlsRxPacketTest.cc` | Protocol namespace and direct suite references |
| Modify | `zquic/src/Zquic.hh`, `zquic/src/Zquic.cc`, `zquic/src/ZquicCrypto.hh`, `zquic/src/ZquicCrypto.cc` | Native key ownership, protocol initialization, RNG and token error handling |
| Modify | `zum/src/zumd_key_validation.cc`, `zum/src/zumd_jwt.cc` | Shared PK operation callers |
| Modify | `zum/test/ZumRuntimeRecoveryTest.cc`, `zum/test/ZumClientTest.cc`, `zum/test/ZumOAuthTest.cc`, `zum/test/ZumJWTTest.cc`, `zum/test/ZumWebAuthnTest.cc` | Shared PK operation callers |
| Modify | `zum/test/ZumTestSupportToken.cc`, `zum/test/ZumTestSupportIdentity.cc`, `zum/test/ZumTestSupportOIDC.cc`, `zrest/example/zrestd.cc` | Shared PK operation callers |
| Modify | `configure.ac`, `ztls/src/Makefile.am`, `ztls/test/Makefile.am` | Public crypto include flags, source/header registrations, direct test linkage |
| Modify | `ztls/README.md`, `docs/DEPENDENCIES.md` | Concrete crypto dependency and protocol boundary |
| Delete | `ztls/src/ZtlsBackend.hh`, `ztls/src/ZtlsBackend.cc`, `ztls/src/ZtlsOpenSSL.cc` | Remove the substitutable facade after all definitions and users move |

The consumer inventory found backend key callers in Zum and Zrest as well as
Ztls and Zquic. Search all dependents before and during implementation, migrate
additional consumers directly, and keep the manifest current. Do not stop at the
initial inventory or add compatibility code to avoid propagating a change.
Historical audit reports are not implementation consumers and stay intact.

PEM certificate loading, the TLS RNG callback, ticket encryption, TLS/QUIC key
schedules, and Fusion algorithms retain their existing implementations. No new
libssl calls, dependency version changes, TOTP algorithm correction, or broad
renaming are included.

### Final declarations and dependency graph

All new headers use `ZtlsLib.hh` for exports. `ZtlsLib.hh` depends on Zu/Zm/Zt
facilities only and no longer includes a crypto or protocol header. It declares
`bool cryptoInit()` and `size_t format_error(int, char *, size_t)` in `Ztls`.
`strerror_()` calls that formatter directly. Formatting remains byte-for-byte
compatible: move the mixed OpenSSL/picotls formatter and its private alert/error
lookup functions to `ZtlsLib.cc`. Picotls headers are private implementation
dependencies there.

| Current declarations | Final location and replacement |
| --- | --- |
| `MDAlg`, `MDType`, SHA aliases, `MDTraits`, `ZtEnumImplNS(MDAlg)` | `ZtlsAlg.hh/.cc`, namespace `Ztls`; preserve enum values, sizes, names, and aliases |
| Private `evp_md()` selection | Export `const EVP_MD *evpMD(MDType)` from `ZtlsAlg.hh/.cc`; preserve current fallback to SHA256 |
| `X25519KeySize` | `ZtlsPKOps.hh`, namespace `Ztls`, unchanged constant |
| `ptls_iovec_t` trait, `Ztls_Fusion` guards | `ZtlsPico.hh`; preserve architecture defaults and runtime CPU checks |
| `TxPacket`, `PlaintextSink`, `RecordSink` | `ZtlsPico.hh`, namespace `Ztls::Pico`; behavior and thread ownership unchanged |
| `PKey`, `pkey_new()`, `pkey_free()` | Replace with concrete `Ztls::PK::Key` owner below; delete allocation/free forwarders |
| All `pkey_rsa_*`, `pkey_ec_*`, `pkey_ed25519_*`, `pkey_x25519_*`, `pkey_mlkem768_*`, `pkey_sign`, `pkey_verify`, `pkey_csr`, `CSRFn`, `ed25519_to_x25519` | `ZtlsPKOps.hh/.cc`, namespace `Ztls::PK`; retain algorithm and validation logic, substitute concrete key references as described below |
| Private `pkey_check` | `bool PK::check(const Key &, bool privateKey)` in `ZtlsPKOps.hh/.cc`; shared by key operations and DER certificate loading |
| `pkey_load_pem` | `bool PK::loadPEM(Key &, const char *)` in `ZtlsPKOps.hh/.cc`, transactional replacement |
| `CertStore`, `SignCert`, `VerifyCert`, `TicketKey` and their operations | `ZtlsPico.hh/.cc`, namespace `Ztls::Pico`; retain existing callback implementations |
| `load_certificates`, `load_certificates_der` | `ZtlsPico.hh/.cc`; DER loader takes `const PK::Key &` |
| `random_bytes_cb`, `key_exchanges`, `cipher_suites`, `cipher_suite`, TLS 1.2 suite accessors | Delete forwarding functions; callers use concrete `ptls_openssl_*` objects/functions and `ptls_find_cipher_suite` |
| `fusion_cipher_suite` | Move to `Pico::fusion_cipher_suite` in `ZtlsPico.hh/.cc`; retain CPU gating and suite assembly |
| `hash_algorithm`, `hash_size`, `hmac_create`, `chacha20poly1305` | Delete once migrated; protocol suites use explicit picotls SHA256/SHA384 descriptors |
| `shake256`, `sha3_256` | Namespace `Ztls`, declarations in `ZtlsMD.hh`, definitions in `ZtlsMD.cc`; retain existing bool results and clearing |
| `scrypt` | `Ztls::KDF::scrypt` in `ZtlsKDF.hh/.cc`, same signature and behavior |
| `random_bytes`, backend `init` | Replace with `Random::random`, `cryptoInit`, and `Pico::init` as specified below |
| `Ztls_OpenSSL`, `Ztls_memcmp` | Delete; use `CRYPTO_memcmp` at any actual comparison call sites |

`ZtlsAlg.hh` includes OpenSSL types and Zt enum definitions. `ZtlsMD.hh` and
`ZtlsHMAC.hh` include `ZtlsAlg.hh`; neither includes picotls. `ZtlsPKOps.hh`
includes `ZtlsAlg.hh` and OpenSSL types, not `ZtlsPK.hh`. `ZtlsPK.hh` includes
`ZtlsPKOps.hh` and `ZtlsMD.hh`. KDF/AEAD/Random headers depend on `ZtlsLib.hh`,
spans, and OpenSSL types only. `ZtlsPico.hh` includes `ZtlsPKOps.hh`, Zi Tx
facilities, and picotls/OpenSSL backend headers. `Ztls.hh` includes `ZtlsPico.hh`.
Age and HPKE include KDF/AEAD and their domain headers; remove their Pico include.
No low-level crypto header includes `Ztls.hh` or `ZtlsPico.hh`.

### Key ownership and migration

`PK::Key` is a concrete, noncopyable, nonmovable owner stored by value. It has one
private `EVP_PKEY *m_key = nullptr`, a default constructor, an out-of-line
destructor, `EVP_PKEY *get() const`, and `void reset(EVP_PKEY *)`. Reset adopts a
new native key and releases the previous one; passing the same pointer is a
no-op. This class has no heap allocation of its own and no virtual/backend API.

`PK::AnyPK` contains `Key key` by value. Replace old mutable `PKey *` parameters
with `Key &`, and old `const PKey *` parameters with `const Key &`; leave all
other arguments and result types unchanged. Generation/import constructs and
validates a temporary native key, adopting it only on success. A failed operation
retains the previous valid key. Use `get()` only at the libcrypto/picotls boundary.
Move the old static key helpers into `ZtlsPKOps.cc` without changing algorithms.

The hybrid secret key's `xKey` becomes a value `PK::Key`; remove its manual
allocation/free guard. For TLS key state, keep an owned `PK::Key` value and a
borrowed `const PK::Key *` that points either to that value for PEM-loaded keys or
to the key in the retained in-memory `AnyPK` reference. Preserve the latter's
existing reference lifetime. QUIC's PEM-loaded key is an owned `PK::Key` value.
`Pico::sign_cert_new(const PK::Key &)` passes `get()` to the existing picotls
initializer; preserve its native key reference acquisition and async lifecycle.
Certificate adapters must be disposed before their containing protocol state
releases its key owners. No new reference-count cycles are introduced.

### Digest and MAC contracts

Implement non-template owning bases `MD_` and `HMAC_` in their respective
headers/`.cc` files. The existing `MD<Type>`/`HMAC<Type>` templates supply the
digest identifier and compile-time `Size`, using base methods directly rather
than adding forwarding functions. Both owners delete copy and move operations;
destructors never throw. Streaming signatures follow the resulting ownership and
failure contracts; change signatures and all callers together whenever required.

`MD_` stores the digest identifier, an active `EVP_MD_CTX`, and a lazily allocated
snapshot `EVP_MD_CTX`. Construction initializes the active context. `update()`
uses `EVP_DigestUpdate`. `finish()` copies into the snapshot and finalizes only
that copy. Reuse the snapshot context for later calls; do not allocate one per
snapshot. `reset()` reinitializes the active context without computing a digest.

`HMAC_` starts unkeyed. `start(key)` frees any previous operation context, creates
one `EVP_MAC_CTX`, and initializes HMAC with the selected digest. A zero-length
key uses a non-null byte address with length zero so it cannot mean key reuse.
HMAC performs standard long-key preprocessing in libcrypto. `finish()` finalizes
and reinitializes with `EVP_MAC_init(ctx, nullptr, 0, nullptr)`, retaining the
provider-held key and digest. `reset()` performs the same keyed reinitialization
without finalization. No separate plaintext key buffer or duplicated keyed
context is retained. `update/finish/reset` require a successful `start`.

Fetch HMAC once in a private `ZmSingleton` in `ZtlsHMAC.cc`; fetch HKDF once in an
independent private `ZmSingleton` in `ZtlsKDF.cc`. Use library cleanup ordering
(`ZmSingletonCleanup<ZmCleanup::Library>`) and free the fetched algorithms in
their destructors. Acquire them after `cryptoInit()`. Failed fetch state is
reported, not periodically retried. Fetched algorithms are immutable; mutable
contexts are owned by their operation and never shared between threads. Native
contexts retain their algorithm references. Drain operations before library
cleanup and do not call `OPENSSL_cleanup()` from these owners.

Steady-state bounds: no provider fetch per message/derive/chunk; one MAC context
per `start`; no new MAC context for finish/reset; one active digest context plus
one lazy snapshot context per owner; one KDF context per schedule; one AEAD
context per key/direction. Provider-internal allocations are outside these bounds.

### Failures and caller boundaries

Check all fallible EVP calls and expected output lengths. Do not return
cryptographic output as successful after an allocation or EVP failure.

- MD construction and streaming failures throw `ZeException` built with
  `ZeEXCEPT(Error, "ZtlsMD", ...)`; HMAC uses component `ZtlsHMAC`. Include the
  failed operation name and immediately captured OpenSSL diagnostic, without
  key/input bytes. Do not rely on assertions for EVP failures.
- On a streaming failure, free the operation contexts and invalidate the owner.
  Clear exactly `Size` destination bytes if `finish` was given sufficient output
  capacity. A failed HMAC finalization or keyed reset also invalidates the owner,
  even if finalization had produced bytes. HMAC recovers only through a new
  successful `start`; MD recovers through `reset`, which recreates its contexts.
  Updating/finishing an invalid owner throws. An undersized output clears only
  the supplied span, throws, and invalidates the owner.
- KDF and AEAD return `bool` and never introduce `ZeException` throws for native
  allocation/provider/EVP failures. They clear the writable result extent on
  failure; destructors are nonthrowing. A failed KDF call invalidates its context;
  `init()` is required before reuse. A failed AEAD call releases its context;
  `init()` is required before reuse. Existing Z allocation failure policy remains
  unchanged; no redundant null checks for Z heap allocations.
- Age's public encrypt/decrypt and SSH key parsing methods catch streaming
  `ZeException` and return their existing exception union. `verifyHeader` and
  `parseSshED` translate these failures to false. Keep secret/output guards active
  while catching. HPKE maps boolean KDF/AEAD failures to its existing returned
  operation errors, not a new exception mechanism.
- Both COSE hash-and-verify overloads catch streaming `ZeException` and return
  false. Vault's indirect-store `init` returns it in `VaultResult`. QUIC's
  `tokenHMAC` catches it, clears the tag destination, and returns false.
- Other direct MD/HMAC callers use the resulting streaming API and allow the
  documented `ZeException` to propagate through their application error
  handling. This includes TOTP and WebSocket handshake utilities; this migration
  does not promise that their allocation/provider failures return false.

### HKDF and AEAD APIs

Add concrete `Ztls::KDF::HKDF` with noncopyable/nonmovable `EVP_KDF_CTX` ownership,
nonthrowing destruction, `bool init()`, and these bool operations:

```cpp
bool extract(ZuBSpan salt, ZuBSpan ikm, ZuSpan<uint8_t> prk);
bool expand(ZuBSpan prk, ZuBSpan info, ZuSpan<uint8_t> output);
bool derive(ZuBSpan salt, ZuBSpan ikm, ZuBSpan info, ZuSpan<uint8_t> output);
```

These use HKDF/SHA256 in extract-only, expand-only, and extract-and-expand modes,
respectively. Extract requires 32 output bytes; expand/derive allow up to 255*32
bytes and treat zero output length as successful without calling derive. Reset
parameters before each derivation, supplying explicit empty salt/key/info values
so a previous operation cannot leak parameters into the next one. On failure,
clear the supplied output span. HPKE constructs one initialized HKDF owner per
schedule, reusing it for all four labeled derivations. Age's `hkdf` helper uses
one owner and `derive` per call. Preserve the exact empty-input semantics, HPKE
version/suite/label/length/context bytes, and Age salt/info bytes. Clear secrets
with existing guards on every exit.

Add noncopyable/nonmovable `Ztls::ChaCha20Poly1305` in `ZtlsAEAD.hh/.cc`, owning
one `EVP_CIPHER_CTX`, with default empty construction, nonthrowing destruction,
`bool init(bool encrypt, ZuBSpan key)`, and:

```cpp
bool seal(ZuBSpan nonce, ZuBSpan aad, ZuBSpan input, ZuSpan<uint8_t> output);
bool open(ZuBSpan nonce, ZuBSpan aad, ZuBSpan input, ZuSpan<uint8_t> output);
```

Initialize with a 32-byte key and fixed ChaCha20-Poly1305 algorithm. Each call
sets its 12-byte nonce and processes AAD before data. Seal appends the 16-byte
tag; open separates the trailing tag and verifies it with `EVP_DecryptFinal_ex`
before reporting success. Validate direction and fixed lengths. Output capacity
may exceed the result; leave its unused tail unchanged. Before native writes,
check length arithmetic and required capacity. Preflight failure writes no
plaintext; clear the supplied output span if capacity itself is insufficient.
After processing begins, any failure clears the complete intended result prefix.

Permit disjoint buffers and exact in-place data operation. Partial data overlap
is an unsupported caller precondition; do not add scratch copies to support it.
Feed data and AAD in updates of at most `INT_MAX` bytes, using size-based cursors
and checking each reported length. This preserves large inputs without silent
narrowing or an artificial public length cap. Use a small scratch finalization
buffer if needed for the zero-plaintext case and cleanse it; never form invalid
pointers from empty spans.

Reuse the EVP context and key for all Age chunks, setting a fresh nonce per
chunk. HPKE uses its derived nonce directly (sequence zero). Age wrapping uses
an all-zero nonce. Age payload uses four zero bytes followed by the big-endian
eight-byte value `(counter << 8) | final`. Preserve the 56-bit counter limit,
empty payload, and final-chunk behavior. On Age read failure, clear all accumulated
`produced` plaintext, including previously authenticated chunks, using the
existing guard; HPKE clears its entire expected plaintext prefix on failure.
Never publish provisional plaintext. Retain `Pico::AeadCtx`/`CipherCtx` for QUIC.

### Initialization and protocol integration

`Ztls::cryptoInit()` uses a thread-safe function-local static result of
`OPENSSL_init_crypto(OPENSSL_INIT_LOAD_CONFIG, nullptr) == 1`. It installs no
picotls hooks and returns false on failure. `Random::init()` calls it.
`Random::random()` is out of line, preserves the empty-span success case, then
checks crypto initialization and uses `RAND_bytes_ex` with size-based length.

Add `bool Pico::init()`: initialize crypto, then call `Pico::install()`, returning
false without installing hooks if crypto initialization fails. Make `install()`
itself thread-safe with a function-local static initializer that assigns both
buffer callbacks once; remove its unsynchronized mutable `done` flag. Do not
replace or reinstall hooks after protocol use has begun.

`Ztls::init()` retains its void signature, calls `Pico::init`, and throws a
`ZeException` with component `Ztls` if initialization fails. TLS
`App::init_context` calls `Pico::init()` explicitly and reports false through its
existing error callback. QUIC `TLS::init` replaces `Backend::init` with
`Pico::init`, preserving its false result. QUIC token/CID RNG paths use
`Random::init/random` only; they do not install protocol hooks. Existing
`Zquic::init()` still initializes the protocol through `Ztls::init()`.

Move sinks, certificate adapters, ticket operations, and Fusion suite assembly
without changing their Rx/Tx ownership, async lifetimes, or buffer contracts.
Use concrete picotls suite/random/key-exchange symbols at their callers instead
of pure forwarding functions. Replace explicit repository-owned
`ptls_clear_memory` calls in moved sinks and Pico contexts with `OPENSSL_cleanse`
at the same extents and lifecycle points. Leave picotls' internal hooks untouched.

### TOTP and verification scope

Keep `ZtlsTOTP.hh/.cc` unchanged. Existing truncation interprets four digest bytes
as a native-endian integer; standard TOTP vectors expose a pre-existing
little-endian discrepancy. This migration preserves that behavior. Record the
defect in `ztls/README.md` with source/symbol references; fixing it requires a
separate behavioral change.

Do not add clock injection or clock-dependent TOTP vectors. Instead,
`ZtlsCryptoTest` verifies independent HMAC-SHA1 known answers over fixed eight-byte
counter messages, proving the migrated primitive used by TOTP. It does not claim
that the existing TOTP truncation conforms to the standard. Cover empty, short,
block-sized, and longer-than-block HMAC keys; the long-key behavior is a deliberate
correction of the previous primitive limitation.

Register the following new TAP executables in `ztls/test/Makefile.am`:

- `ZtlsCryptoTest`: SHA1/256/384/512 known answers, multi-update hashing, repeated
  snapshots, update-after-snapshot, reset, HMAC finish/reset/rekey, fixed counter
  messages, HKDF extract/expand/derive known answers and maximum/empty outputs,
  AEAD known answers, bad tags/AAD, exact in-place operation, empty data, short
  buffers, recovery after failed setup, and unchanged output tails.
- `ZtlsCryptoFailTest`: run as a separate process; before creating crypto
  operations set default OpenSSL properties to an unavailable provider name.
  Assert MD throws, HMAC start throws, HKDF init returns false, and AEAD init
  returns false; verify cleanup under sanitizers. Assert documented output clearing
  on invalidated-owner finish and operation failure. Do not add production fault
  injection APIs or claim that this injects every possible allocation failure.
- `ZtlsInitTest`: snapshot picotls buffer callback pointers; use standalone
  crypto and confirm they remain unchanged. Invoke `Pico::init` concurrently
  from test workers and use `ZmBlock`/`ZmSemaphore` completion, not sleeps. Confirm
  stable installed callbacks, repeated success, and functioning buffer hooks.
- `ZtlsKDFTest` and `ZtlsAEADTest`: separate executables for the HKDF/scrypt and
  ChaCha20-Poly1305 vectors, context reuse, invalid inputs, clearing, and tails
  specified above. Keeping these fixtures separate does not reduce coverage.

Extend `ZtlsAgeTest` with failure after an earlier successful chunk, exact chunk
boundaries, empty payloads, truncation and final-bit failures. Use existing Age
vectors and external `ztlsageinterop` for wire compatibility. Extend HPKE coverage
in `ZtlsCryptoTest` using independent fixed-input schedule/AEAD vectors; existing
`ZtlsHPKETest` supplies public round-trip/tampering coverage. Review cleanup on
each fallible native call and run ASan/LSan and memcheck; these complement, rather
than establish, allocation-failure injection coverage.

### Atomic phases and completion gates

1. **Common declarations and build setup.** Create Alg, move enum definitions
   out of Backend, and break the Lib/Backend header cycle. Add `$CRYPTO_CFLAGS`
   to the shared `Z_CPPFLAGS` after pkg-config discovery in `configure.ac`, since
   installed concrete crypto headers include OpenSSL types. Keep direct
   `$CRYPTO_LIBS` linkage on Ztls and add it to the new native-API tests; native
   destruction/operations remain out of line so callers need no new EVP link
   symbols. Register files atomically with their introduction. Reuse generated
   build files without reconfiguration; supplemental make rules register the new
   compilation units for this execution. Gate: targeted eight-job Ztls build and
   existing Ztls tests; no duplicate enum definition or recursive header dependency.
2. **Streaming crypto.** Add MD/HMAC implementations and new crypto/failure
   tests, remove the SHA1 adapter and backend HMAC accessor, and update the stated
   caller error boundaries in the same phase. Retain protocol hash descriptors
   until their callers migrate. Gate: build libraries before tests; run new crypto
   tests, Ztls tests, and affected QUIC token, Zum, and WebSocket suites.
3. **Standalone derivation/encryption.** Add KDF/AEAD and move SHA3/SHAKE/scrypt;
   migrate Age, HPKE, Sec, and KEM users atomically. Remove standalone Pico
   algorithm accessors after the last caller moves. Gate: new crypto tests,
   `ZtlsAgeTest`, `ZtlsHPKETest`, `ZtlsKEMTest`, `ZtlsHybridTest`, `ZtlsSecTest`,
   relevant Vault tests, and explicit Age interoperability when available.
4. **Concrete key ownership.** Add PKOps and migrate AnyPK, hybrid keys, TLS/QUIC
   key owners, certificate key access, and every dependent key caller
   together. Remove PKey/new/free from Backend. Gate: affected-module builds, Ztls PK,
   X25519/KEM/hybrid/CSR tests, certificate/async tests, affected Zum tests, and
   build both Zrest examples.
5. **Protocol boundary and facade deletion.** Move remaining protocol/formatting
   definitions, replace forwarding symbol calls, implement the initialization
   split and initialization tests, and migrate all dependent protocol callers.
   Remove Backend/OpenSSL files and their registrations only after no consumers
   remain. Gate: affected-module builds; Ztls hook, async, Rx/Tx packet and integration
   suites; Zquic crypto, packet-protection, handshake and integration suites;
   affected higher-layer suites. Verify Fusion remains enabled on supported CPUs.
6. **Documentation and final acceptance.** Update the listed documentation,
   retaining the TOTP limitation. Search executable source/build inputs for stale
   Backend declarations, selection macros, and standalone picotls crypto calls.
   Run the full configured tests and finish supported-platform verification.

Each phase includes its source lists, installed headers, caller includes, and
tests; do not defer its build changes to a later phase. Batch affected-module
builds through the eight-job jobserver and build test binaries before `make test`.
Keep all Ztls dependencies frozen. Leave the current build configuration alone;
do not configure release, sanitizer, compiler, or platform variants. Use
`libtool exec` for diagnostic tools when needed. No warnings are accepted.
Record baseline and final results without overwriting unrelated changes, and
remove only residue created by this execution.

Completion requires propagation to every dependent with no backwards-compatibility
provisions, removal of the facade, no picotls contexts in standalone
MD/HMAC/HKDF/AEAD, preserved wire and key formats, passing relevant suites,
operational protocol hooks/Fusion, and the stated fetch/context reuse bounds.
Measure unresolved hot-path regressions before acceptance. This plan does not
claim that direct EVP use is inherently faster or that tests have already passed.
