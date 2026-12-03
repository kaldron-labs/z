# Migrate Zquic to Ztls

- **Author** hrogers-kaldron
- **Status** Ready for implementation
- **Date** 2026-11-19

## Objective

Make Ztls the provider of the TLS 1.3 engine and reusable cryptographic
facilities used by Zquic. Remove the external zpicotls dependency from Zquic
and the Z build. Preserve the current QUIC and TLS behavior, including the
current certificate acceptance rules and transport ownership. Repair the
existing Zquic terminal output failure and QUIC-path TLS `KeyUpdate`
handling as part of the migration.

The embedded Ztls engine has the handshake state machine, traffic-secret and
extension hooks, credential helpers, and packet cryptographic operations.
It currently exposes a TLS record path. Zquic consumes raw handshake messages
and needs to know the encryption level of the incoming and outgoing bytes.
Zquic also still includes the deleted `ZtlsPico.hh` and uses external
zpicotls types in installed headers. Phase 1 builds the Ztls additions in
isolation. Phase 2 switches Zquic to the new interface.

The scope covers the Ztls additions, Zquic source and tests, build and package
metadata, and immediate dependent API adjustments. Keep UDP I/O, CRYPTO stream
reassembly and recovery, packet protection policy, and packet-number-space
lifecycle in Zquic. Retain the current algorithms, ticket policy, and owner
threads. Limit validation changes to the two repairs above. Functional tests
and dependency checks determine completion. Use existing Z facilities
wherever they meet the required contract.

## Technical plan

```mermaid
flowchart LR
  Q["Zquic CRYPTO streams on Rx"]
  T["Ztls raw TLS 1.3 handshake"]
  F["Caller-owned CRYPTO flight with epoch ranges"]
  P["Zquic packet protection and key lifetime"]
  C["Ztls credentials and crypto primitives"]
  Q -->|ordered bytes and input epoch| T
  T --> F
  F --> Q
  T -->|direction, epoch, suite and secret| P
  C --> T
  C --> P
```

### Ztls handshake interface

Add the raw driver beside the record drivers in `ZtlsEngine.hh` and
`engine/tls13.cc`. Both entry points share message assembly and dispatch,
`Ztls::Cxn` state, transcript, key schedule, credential callbacks, ticket
handling, and emitter vocabulary. Keep record framing and protection in the
record driver. The raw driver handles input-epoch checks and reports output
ranges by epoch.

Expose `Ztls_::raw_handshake` and `Ztls_::raw_read_epoch` using the normal
Ztls export annotations. The handshake call takes the connection, handshake
properties, an operation (`Start`, `Input`, or `ResumeSignature`), input
epoch, read-only input span, and writable output span. It returns the existing
engine status, produced length, and a fixed-size Z array of five cumulative
offsets. Each call starts its output at offset zero. Zquic uses those offsets
to describe Initial, 0-RTT, Handshake, and Application slices in order.

- `Start` generates the client's first flight. `ResumeSignature` continues
  an already suspended server signature. Both take empty peer input. Use
  the existing signature machinery. Zquic keeps its current synchronous
  signer configuration, and Ztls socket transport keeps its existing
  async scheduling.
- `Input` takes ordered bytes at one epoch. Use the same state-to-epoch
  mapping for `raw_read_epoch` and input dispatch. Reject a wrong epoch
  before consuming peer bytes. Preserve the old raw assembler behavior
  for split and coalesced messages. Retain incomplete tails in engine
  state and pass the end-of-input boundary to the shared message handlers
  after assembly, as the old raw driver does. The caller advances past
  accepted input, including a tail the engine retained.
- On success, `Ztls_ERROR_IN_PROGRESS`, or `Ztls_ERROR_ASYNC_OPERATION`,
  expose only complete emitted messages. The offsets start at zero, are
  monotonic, and end at the produced length within capacity. The 0-RTT
  range is empty. A retry ClientHello belongs to Initial even when early
  secrets already exist. All other results expose zero length and zero
  offsets.
- Keep EndOfEarlyData suppression and compatibility CCS disabled for
  QUIC. Preserve raw `NewSessionTicket` delivery. Reject TLS `KeyUpdate`
  with `unexpected_message` in the raw dispatch before the shared
  key-update handler touches receive state. Zquic sends a transport
  connection close with `CRYPTO_ERROR(0x010a)` as required by RFC 9001 §6.
  Zquic continues to update QUIC packet keys through key phases. Regular
  TLS record connections keep their existing `KeyUpdate` handling.

### Buffers and ownership

Add a bounded, borrowed output mode to the shared formatter. A capacity
or alignment failure returns a distinct terminal raw output status. The
formatter keeps the supplied backing and successful bytes intact through
return. Use ordinary Ztls formatting storage for existing internal scratch.
On terminal output failure the caller discards the private span.

Reuse the caller's `ZiIOBuf` in `advanceTLS`, publish the output only after the
driver reports valid status and ranges, and retain that buffer through the
existing CRYPTO flight views. Keep direct in-order input, current reassembly
for fragmented input, provider headroom, and retransmission range identity.
Use `ZuSpan` for borrowed ranges, and the existing Z heap and container
vocabulary for any owned storage.

Keep the TLS connection state on the Zquic link's Rx owner. Store
`Ztls::Cxn` directly in the Rx-owned `Crypto` instance. Initialize it after
the callbacks, credential handles, and context are ready. On reset, retire
both connection state groups before releasing the context, credential
handles, or storage borrowed by callbacks. Keep link generation and
drain ordering intact. The engine reports secrets synchronously to the Rx
owner. Zquic makes the resulting outbound key state available to Tx after
accepting the flight. Keep the existing 0-RTT and Handshake key retirement
points and clear secrets through the existing Z paths.

### Reusable Ztls facilities

| Zquic use | Ztls disposition |
| --- | --- |
| SNI, ALPN, client random, negotiated suite, completion, and callback owner | Use native engine state and accessors. Export `get_client_random` for key logging. |
| Traffic secrets, QUIC transport-parameter extension, session tickets, and early-data acceptance | Pass the existing engine callbacks and properties through the raw path. Keep transport-parameter encoding, required-extension handling, and QUIC error mapping in Zquic. |
| PEM chain and private key, trust store file or directory, certificate signing and verification, ticket-key ownership | Use `ZtlsCredentials.hh` and `Ztls::PK` with the same setup policy and cleanup order. Keep chain ownership with the Ztls context and use its owned storage cleanup. |
| Packet keys, IVs, header-protection keys and key updates | Export the existing hash-selectable `hkdf_expand_label`. Preserve selection by the negotiated suite, including SHA-384. Reuse Z crypto and direct libcrypto operations already used for QUIC Initial and Retry processing. |
| Vector AEAD encryption, decryption, and header-protection ciphers | Reuse the embedded AEAD and cipher descriptors, inline operations and native context setup/cleanup. Replace the old `Ztls::Pico` context owners with Ztls-owned direct context lifetime support. Preserve the packet-number nonce, AAD, direct packet output, and the existing receive key-trial behavior. |

Keep cryptographic operations callable independently of the socket transport.
Use `ZtlsAPI` and `ZtlsExtern` for the declarations Zquic actually requires
across the library boundary. The packet protection path uses vector AEAD and
a separate header mask operation today. Retain that path and its descriptor
selection.

## Alternatives considered

- Keeping a zpicotls compatibility shim would reduce immediate call-site
  changes and keep a second TLS interface and ownership model alive.
- Duplicating TLS in Zquic would give QUIC its own driver and duplicate
  transcript, credential, ticket, and key-schedule behavior.
- Reusing the TLS record interface would introduce record parsing and
  protection between the TLS state machine and an existing QUIC CRYPTO stream.
  A raw driver on the shared engine preserves the existing layering.

## Detailed Implementation Plan

### Rebuilding

Follow [REBUILD.md](REBUILD.md) for every rebuild, including prerequisite,
reference, and dependency-isolation builds. Record the effective
configuration at implementation start and keep the compiler, flags,
sanitizer setting, platform, and features. Follow the module dependencies
in REBUILD and skip targets disabled by that configuration. Reuse build
outputs and batch affected targets. Use subagents where the module
dependencies allow parallel work, with one shared eight-job make jobserver
across all builders. Follow REBUILD's debugging guidance and clear test and
crash residue from the worktree and `/tmp` after each checkpoint.

For the dependency check, regenerate the build in task-local isolation
with the same configuration and without access to external zpicotls.
This verifies the new build inputs under the existing feature settings.

### 1. Establish the reference and add the Ztls boundary

- Audit every production and fixture use of `ptls_*`, `PTLS_*`,
  `Ztls::Pico`, and external zpicotls includes. Map each use to a Ztls
  equivalent, the raw driver, or an existing Z facility. If a comparison
  needs the old stack, build the parent of `92423e40a` with matching
  zpicotls artifacts in isolation. Record the reference revision,
  toolchain, and library paths.
- Update `ztls/src/ZtlsEngine.hh` and `ztls/src/engine/tls13.cc` with the
  shared assembly and the raw driver, read-epoch query, and bounded output
  mode above. Export `get_client_random`, `hkdf_expand_label`, `cipher_new`,
  and `cipher_free`. Zquic packet owners use these cipher functions and
  the already exported `aead_new_direct` and `aead_free`. Keep descriptor
  selection and callback requirements. Use the declarations in
  `ZtlsEngineOpenSSL.hh` and reuse Ztls credential APIs.
- Add `ztls/test/ZtlsRawHandshakeTest.cc` and register it in
  `ztls/test/Makefile.am`. Exercise the raw engine directly with a client and
  a server, including split input, multiple messages, read and write levels,
  a retry ClientHello, bounded output, and a post-handshake ticket. Check the
  encoded bytes, caller buffer identity, output boundaries, and untouched
  capacity past the returned length. Cover wrong-epoch input, exact-fit
  and insufficient output capacity, and terminal output with no published
  ranges. Check that the raw driver rejects TLS `KeyUpdate` before
  changing receive traffic state.
- **Checkpoint.** Build `libZtls` under the REBUILD configuration. Run
  `make -C ztls/test test` and `make -C ztls/itest test` against the same
  artifact. Compile and link a consumer that calls the new exports using
  the staged Ztls headers and shared library. Phase 1 verifies Ztls by
  itself. Phase 2 is the first integrated Zquic and Ztls build.

### 2. Switch Zquic and its tests

- Change `zquic/src/ZquicCrypto.hh` and `ZquicCrypto.cc` together. Replace
  the connection, callbacks, credentials, descriptors, and crypto contexts.
  Wire the raw driver and translate result and epoch metadata at the existing
  `Crypto` boundary. Translate the existing QUIC settings directly to the
  native Ztls context. Use `ZtlsCredentials.hh` for certificate chain,
  trust store, signer, and ticket-key setup. Check crypto initialization
  and return failure through the existing QUIC result path. Bind the
  callback owner with `Cxn::initialize`. On reset, retire both connection
  state groups before releasing callback dependencies, then reset the
  native context by typed assignment.
- Adapt `ZquicLink.hh`, `ZquicCliLink.hh`, and
  `ZquicSrvLink.hh` where flight metadata, credential wiring, or early-data
  results reach those call sites.
- In `zquic/src/Zquic.hh`, keep `HubParams::alpn(ZuSpan<ZuCSpan>)` and remove
  the external iovec overload. Store ALPN views as `ZuCSpan` and return
  `ZuSpan<const ZuCSpan>` from `alpn_list()`. Move the hub's ticket-key
  references to Ztls. Use `Ztls_::Bytes` for engine-facing packet vectors
  in `ZquicPacket.hh` and `CryptoOffsets` at the Zquic flight boundary.
  Replace the legacy pointer/count ingress in the flight tests with the
  native retained-buffer and typed-offset path. Update callers and the
  epoch documentation in `ZquicTypes.hh` as needed.
- After accepting the raw driver result, pass flight and key state
  through the existing `snapshotTxCrypto` and `installTxCrypto` path.
  Keep generation checks, deferred server Rx retirement, and client
  confirmation on `HANDSHAKE_DONE`. Use shared/contended atomics for
  routine Rx/Tx updates. Reserve cross-shard posts for existing
  exceptional handoffs and wakeups, including teardown when required.
  Keep packet and recovery ownership on their existing threads.
- Repair the terminal output failure path in `advanceTLS`. When the raw
  driver reports that failure, discard the output and mark the handshake
  unusable on Rx before returning. Guard direct and deferred CRYPTO entry.
  Publish neither the flight nor a Tx snapshot from that step. Retire the
  failed handshake through existing Rx cleanup once the active callback
  unwinds. Use the existing owner-drain continuation if Tx teardown is
  needed. Exercise both input paths in `ZquicRuntimeTest.cc`, checking
  that insufficient output publishes no flight and that later input
  cannot resume the failed handshake.
- Route the raw driver's TLS `KeyUpdate` rejection through the existing
  Zquic transport close path with error `0x010a`. Verify the close code
  in `ZquicRuntimeTest.cc` and retain existing QUIC key-phase tests.
- Migrate `ZquicAPITest.cc`, `ZquicAckPublishTest.cc`, `ZquicCryptoTest.cc`,
  `ZquicHandshakeTest.cc`, `ZquicPacketProtectionTest.cc`,
  `ZquicPressureTest.cc`, `ZquicStreamTest.cc`, and `ZquicTimerTest.cc`
  under `zquic/test`. Use Ztls descriptors and Z spans in fixtures. Keep
  the independent packet vectors and the tests that check original flight
  storage, ACK and loss behavior, and retries with old or next receive keys.
- Migrate `zquic/{src,test,itest,example}/Makefile.am` with the source switch.
  Use the scoped Ztls library and headers. Link `CRYPTO_LIBS` and use
  `CRYPTO_CFLAGS` where callers compile against or call libcrypto directly.
  Remove Zquic's external TLS flags. Adjust any in-tree consumers of the
  changed public ALPN or span types within the same phase.
- **Checkpoint.** Build Zquic and its example programs. Compile and link
  a consumer that uses the changed interface against staged Zquic and Ztls
  headers and shared libraries. Run `make -C zquic/test test` and
  `make -C zquic/itest test`. Check that `libZquic` and its test binaries
  resolve the migrated functions from Ztls and have no direct or
  transitive zpicotls library dependency. Inspect compiler dependency
  files for the installed headers.

### 3. Remove the dependency from the build and docs

- Remove the zpicotls pkg-config checks, variables, and global CPPFLAGS
  injection from `configure.ac`. Remove stale `PTLS` substitutions from
  every affected `Makefile.am` and from `zgrpc/src/Zgrpc.pc.in`. The current
  Makefile references span `zdash`, `zdf`, `zfix`, `zgrpc`, `zgtk`,
  `zhttp`, `zjrpc`, `zmcp`, `zquic`, `zrest`, `ztc`, `zum`, and
  `zws`. Use a tracked-file search for the exact list at implementation
  time, including conditional targets, recipes and static-link metadata.
  Preserve normal Z library dependencies and declare libcrypto where
  the target uses it. In `Zgrpc.pc.in`, replace `@PTLS_LIBS@` in
  `Libs.private` with `@CRYPTO_LIBS@` for the Zquic and Ztls private
  link closure. Review active packaging and interoperability scripts
  for hard-coded paths or dependencies.
- Update `docs/DEPENDENCIES.md`, `docs/BUILD.md`,
  `docs/Z_STL_BOOST_FOLLY_BDE_RUST.md`, `zfix/README.md`,
  `zquic/README.md`, `ztls/README.md`, `ztls/src/engine/README.md`, and
  `ztls/test/README.md`. Document the raw handshake and ownership contract.
  Keep upstream attribution, licenses, source provenance, and historical
  records.
- **Checkpoint.** Regenerate the build system and configure and build in a
  task-local environment where zpicotls headers, libraries and pkg-config
  metadata are unavailable to discovery, compilation, linking, or the
  runtime loader. Keep the configuration recorded at the start.
  Verify the enabled build graph, staged headers and package metadata,
  and library and binary dependency closure. Check the generated Zgrpc
  private link metadata and link a static consumer if the selected build
  enables static libraries. Run both Ztls suites and both Zquic suites
  again. Build the dependent Zhttp target and run the local HTTP/3 smoke
  via `zhttp/interop/zhttpqir` and `zhttp/itest/zhttpqirsmoketest`.
  Record the prerequisites if running the wider Zhttp interop suite.
  Audit active source and build files for remaining external zpicotls
  references.

## Verification criteria

- Use `ZquicHandshakeTest` for end-to-end TLS and transport parameters.
  Run the existing QUIC early-data coverage and the existing Ztls ticket
  and credential tests for shared facilities. Add one ticket issuance
  and reuse case if the existing fixtures leave raw ticket delivery
  untested. Add assertions where the migration introduces a new
  boundary or removes existing coverage.
- Use `ZquicPacketProtectionTest` for vector protection and key derivation.
  Keep the existing packet vectors, including long and short headers and
  receive key trials. Preserve byte-for-byte output where fixtures fix
  the inputs.
- Use `ZquicCryptoTest` for CRYPTO flight retention through first send,
  recovery, and retransmission. Reuse the existing packet-space retirement
  tests, including coverage that late work cannot repopulate a retired
  space. Keep the existing endpoint and queue behavior for admission
  failure and reconnect.
- A dependent can compile and link against the staged Zquic and Ztls
  package with the normal declared Z dependencies. Configure, headers,
  package metadata, compiler inputs and runtime closure require zero
  external zpicotls artifacts.
- Run the functional checks under the recorded REBUILD configuration.
  Record commands and results at each checkpoint. Use
  [Zquic guidelines](zquic/GUIDELINES.md) and [I/O ownership](docs/IO.md)
  for buffer, shard, and teardown checks.

*Drafted with EGM*
