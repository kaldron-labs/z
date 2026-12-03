# Ztls audit findings

Static audit against [docs/AUDIT.md](../../zfix/000_session_repair/audit.md) of the working tree at
`92423e40a`, including local TLS engine changes and the untracked
`ZtlsRawHandshakeTest.cc`. Scope covered 85 C++ source and header files across
`ztls/src` (including the embedded engine), `test`, `itest`, `example`, and
`interop`. The module has no `util` or `bench` source directory. I traced
relevant framework contracts and call sites outside the module. All findings
are from source inspection. No build, runtime tests, or performance measurements
were run.

## Red flags

1. **TLS Rx blocks during async signature registration.** The receive path
   reaches `asyncHandshake_0`, which calls `asyncAddHandle`. That function
   posts to the event loop and blocks TLS Rx in `ZmBlock<bool>` until the
   other shard answers. Parameter validation separates the two shards, so this
   establishes a stall on unrelated Rx work, with no demonstrated same-shard
   deadlock. Have the event loop post the result back to the originating Rx
   connection and generation. Carry retirement through registration failure
   and success. [Rx caller](../../../ztls/src/Ztls.hh#L1208),
   [blocking registration](../../../ztls/src/Ztls.hh#L2103),
   [thread validation](../../../ztls/src/Ztls.hh#L1865)

2. **Native signature retirement repeatedly resumes a paused provider on
   Rx.** `retire_sign_digest` immediately calls `ASYNC_start_job` again on
   each `ASYNC_PAUSE`. The normal resume path recognizes a fresh pause and
   obtains the provider's readiness descriptor. Retirement has no such wait,
   yield, or work bound. Keep the retired connection alive until provider
   completion and use the readiness continuation for a subsequent pause.
   The existing mocked signing fixture supplies its own retirement callback
   and does not establish native provider behavior.
   [Native retirement](../../ztls/src/engine/openssl.cc#L997),
   [normal resume](../../ztls/src/engine/openssl.cc#L1022),
   [Rx retirement](../../../ztls/src/Ztls.hh#L1238),
   [fixture](../../../ztls/itest/ztlsrxpackettest.cc#L182)

3. **Rx turns can drain application work and server shutdown without a
   budget.** The 32-record budget in `receiveInput_` does not bound calls to
   `processRx_`, which keeps dispatching while the application consumes
   buffered stream data. A framing callback can release a backlog once a
   complete message arrives. Separately, server stop calls `downLinks` on Rx
   to gather and shut down the entire registry in a single turn. Bound each
   turn and post continuations on Rx. Preserve connection generation checks,
   traversal lock scope, and the stop completion barrier.
   [Record budget](../../../ztls/src/Ztls.hh#L628),
   [application dispatch](../../../ztls/src/Ztls.hh#L823),
   [registry walk](../../../ztls/src/Ztls.hh#L2028),
   [shutdown caller](../../../ztls/src/Ztls.hh#L2673)

4. **Secret Service failures lose identity, and remote error text borrows the
   reply frame.** `KeyRing_::call` maps distinct local D-Bus failures such as
   timeout, cancellation, and disconnect to one message. It passes the
   frame-backed `errorName` span directly to `ZeEXCEPT` for remote errors.
   The event captures the span by value and can outlive the local result that
   retains the frame. Preserve the client error code and own the remote
   error name in the returned event. Apply the same error preservation to
   prompt match registration. [Return path](../../../ztls/src/ZtlsVaultLinux.cc#L276),
   [match registration](../../../ztls/src/ZtlsVaultLinux.cc#L243),
   [frame and client error](../../../zdbus/src/Zdbus.hh#L30),
   [borrowed field](../../../zdbus/src/ZdbusEnvelope.hh#L60),
   [event capture](../../../ze/src/ZePlatform.hh#L355)

5. **TLS and vault error reporting discard original failure details.**
   `format_error` gives the formatting thread's OpenSSL queue precedence
   over the supplied TLS code. The Tx failure path posts only the code and
   operation name to Rx and formats the error there. A producer's OpenSSL
   detail can be lost, and unrelated queue entries can mask the TLS result.
   The generic Tx overload also carries its error solely as text across the
   post. Capture a structured event at the failing operation and retain the
   TLS code, plus any provider detail captured on that thread. Vault file
   operations and Windows credential calls likewise collapse native failures
   into generic events despite access to `ZeError` or `GetLastError()`.
   Preserve the native code in the event while keeping the existing
   missing-file and missing-credential semantics.
   [TLS formatter](../../../ztls/src/ZtlsLib.cc#L81),
   [Tx propagation](../../../ztls/src/Ztls.hh#L1111),
   [vault file publication](../../../ztls/src/ZtlsVault.cc#L165),
   [file read](../../../ztls/src/ZtlsVault.cc#L242),
   [Windows read and write](../../../ztls/src/ZtlsVaultWindows.cc#L44)

6. **Certificate and negotiation storage has unexplained limits.** The
   bundled engine retains 16 ALPN offers, 16 compression algorithm offers and
   16 peer certificates in fixed arrays. Additional entries are omitted from
   the values passed onward. The PEM loader likewise stops after 16
   certificates and succeeds with the prefix. These limits affect protocol
   and configuration results. Establish and document the intended bounds and
   overflow behavior together with the owners of the negotiation and
   verification contracts. Use sized storage where the contract requires
   retaining the full list.
   [ClientHello arrays](../../ztls/src/engine/tls13.cc#L126),
   [offer parsing](../../ztls/src/engine/tls13.cc#L3463),
   [certificate parsing](../../ztls/src/engine/tls13.cc#L3022),
   [PEM loader](../../../ztls/src/ZtlsCredentials.cc#L254)

7. **ALPN and age stanza selection repeatedly compare string keys.** The
   ALPN handler scans every peer offer for each configured protocol. Index
   the configured names once, scan peer offers once, and select the best
   configured rank to preserve server preference. The age decrypt loop
   tests five literal prefixes per stanza and rechecks the matching prefix in
   the individual parser. Match the stanza type once with `ZuMatcher` and
   dispatch it by ID. Preserve unknown-stanza handling, the body rules, and
   parser-specific argument checks.
   [ALPN](../../../ztls/src/Ztls.hh#L1664),
   [stanza classification](../../../ztls/src/ZtlsAge.cc#L1146),
   [parser prefix recheck](../../../ztls/src/ZtlsAge.cc#L952)

8. **Fixed-size engine objects use variable-size heaps.** The TLS key
   schedule, engine HMAC context, OpenSSL X9.62 and EVP key exchange
   contexts, and both Fusion GCM storage types allocate using the
   compile-time size of their concrete type through `ZmVHeap`. Give each
   supported concrete allocation its own `ZmNHeap` identity while
   preserving teardown, alignment, and secret clearing. Confirm the
   engine's pointer recovery and layout assumptions before changing its
   context types. The generic cipher and AEAD allocators take runtime sizes
   from descriptors.
   [Schedule](../../ztls/src/engine/tls13.cc#L1093),
   [HMAC](../../ztls/src/engine/tls13.cc#L6234),
   [X9.62](../../ztls/src/engine/openssl.cc#L259),
   [EVP](../../ztls/src/engine/openssl.cc#L463),
   [Fusion](../../ztls/src/engine/fusion.cc#L1124)

9. **Heap-allocated fixture and example links lack link-specific heap IDs.**
   Concrete client and server links are allocated directly in the example
   programs and packet integration fixtures. The generic link base carries
   no `ZmNHeap`. The connection wrapper does have a named heap, but its
   allocation is separate. Give the allocated link types their own first-base
   `ZmNHeap` and heap IDs. The Rx stub already has heap IDs on its allocated
   types and lists those heap bases after the interface bases.
   [Client example](../../../ztls/example/ztlsclient.cc#L254),
   [server example](../../../ztls/example/ztlsserver.cc#L87),
   [Rx integration](../../../ztls/itest/ztlsrxpackettest.cc#L225),
   [Tx integration](../../../ztls/itest/ztlstxpackettest.cc#L208),
   [async fixture](../../../ztls/test/ZtlsAsyncTest.cc#L86),
   [buffer fixture](../../../ztls/test/ZtlsBufferTest.cc#L652),
   [generic link](../../../ztls/src/Ztls.hh#L332),
   [Rx stub heap bases](../../../ztls/test/ZtlsRxStubTest.cc#L23)

10. **Rx-written and Tx-written counters share the same unaligned member
    group.** `m_rxInCount` and `m_rxInBytes` are updated on Rx.
    `m_txInCount` is updated on application-record publication on Tx, beside
    the Rx counters. Move the exclusive counters into the existing aligned
    owner groups. `m_txInBytes` also runs through the packet publication
    path used by Rx during the handshake, so establish its handoff rules
    before moving it. The source shows the conflicting layout. The cost has
    not been measured.
    [Rx writes](../../../ztls/src/Ztls.hh#L621),
    [packet publication](../../../ztls/src/Ztls.hh#L780),
    [member layout](../../../ztls/src/Ztls.hh#L1375)

11. **Retained OpenSSL compatibility code falls outside the configured
    provider baseline.** The engine carries an OpenSSL pre-1.1 shim and
    BoringSSL branches. The supported configure path requires
    `libcrypto >= 3.5` and probes for the OpenSSL ML-KEM provider interface.
    Remove branches outside the supported contract after checking any
    explicit alternate-provider obligations. Review old inline AEAD wrappers
    separately for supported external callers. The wrappers are labeled
    obsolete and have no in-tree call sites.
    [Configure requirement](../../configure.ac#L209),
    [pre-1.1 shim](../../ztls/src/engine/openssl.cc#L70),
    [BoringSSL branch](../../ztls/src/engine/openssl.cc#L668),
    [obsolete wrappers](../../../ztls/src/ZtlsEngine.hh#L1549)

12. **Identifiers exceed 28 bytes and underscores imply absent wrapper
    relationships.** Examples over the limit include
    `build_certificate_verify_signdata`, `client_handle_encrypted_extensions`
    and `client_hello_decode_server_name`. Engine headers also expose long
    names such as `openssl_raw_pubkey_verify_certificate_t`. Inventory
    declarations and users together, including Zquic users of the engine
    headers, and preserve any explicitly required external spelling.
    `lower_`, `digit_` and `tlsver_` have no corresponding wrappers.
    The same applies to the vault's private `read_` and `write_`.
    The engine's variadic `Ztls_CALLBACK_TYPE` and `Ztls_buffer_push`, and
    test `ZTLS_CHECK_RT` macros lack the numbered form in the style guide.
    [Engine identifiers](../../ztls/src/engine/tls13.cc#L1538),
    [encrypted extensions](../../ztls/src/engine/tls13.cc#L2717),
    [server-name decoder](../../ztls/src/engine/tls13.cc#L3325),
    [engine declaration](../../../ztls/src/ZtlsEngineOpenSSL.hh#L197),
    [age helpers](../../../ztls/src/ZtlsAge.cc#L41),
    [version helper](../../../ztls/src/Ztls.hh#L1304),
    [vault helpers](../../../ztls/src/ZtlsVault.cc#L242),
    [variadic engine macros](../../../ztls/src/ZtlsEngine.hh#L680),
    [packet buffer macro](../../../ztls/src/ZtlsEngine.hh#L1177),
    [unit test macro](../../../ztls/test/ZtlsBufferTest.cc#L43),
    [key test macro](../../../ztls/test/ZtlsPKTest.cc#L27)

13. **State layout and template scope hide dependencies.** `Ztls::Cxn`
    declares exposed protocol state after its constructors and methods.
    `SignatureWatch` and the client example's `Link` also put exposed
    fields after methods. Move the fields ahead of behavior and alias
    member types such as `key_exchange_algorithm_t *` and the nested
    certificate callback so names align. `SS::Props<Item>::Entry` does
    not depend on `Item`. Move that type outside the template while
    keeping the iterator that depends on `Item` local. The Rx and Tx
    ownership boundaries of `Cxn` are already explicitly aligned.
    [Connection layout](../../../ztls/src/ZtlsCxn.hh#L126),
    [signature watch](../../../ztls/src/Ztls.hh#L1395),
    [example link fields](../../../ztls/example/ztlsclient.cc#L150),
    [property entry](../../../ztls/src/ZtlsVaultSS.hh#L103)

14. **Friend access bypasses the client credential parameter boundary.**
    `Client::init` moves `params.m_key` directly from `ClientParams`.
    Add a narrow move accessor on the owning type. The transport's accesses
    through pointers to its own `Link` type are covered by the same-type
    exception.
    [Client setup](../../../ztls/src/Ztls.hh#L2472),
    [parameter declaration](../../../ztls/src/Ztls.hh#L191)

15. **Repeated code and redundant loop expressions obscure intent.** The
    Tx error overloads repeat retirement and notification logic. The
    packet integration programs independently generate and clean up
    equivalent localhost certificates through shell commands. Consolidate
    the shared steps while preserving the distinct error and fixture
    semantics. Cache invariant bounds in the age Bech32 and X25519 loops.
    Read each indexed byte once in the age decimal check and interop
    line trim.
    [Tx error overloads](../../../ztls/src/Ztls.hh#L1111),
    [Rx fixture](../../../ztls/itest/ztlsrxpackettest.cc#L42),
    [Tx fixture](../../../ztls/itest/ztlstxpackettest.cc#L26),
    [Bech32 loop](../../../ztls/src/ZtlsAge.cc#L143),
    [X25519 loop](../../../ztls/src/ZtlsPKOps.cc#L724),
    [decimal check](../../../ztls/src/ZtlsAge.cc#L932),
    [interop trim](../../../ztls/interop/ztlsageinterop.cc#L29)

16. **Transport and ECH name setters cast equivalent character pointers.**
    ALPN and SNI selection cast the data of byte views to `const char *`
    before assigning length-delimited names. ECH does the same before
    calling its name assignment helper. Accept Z spans at the internal
    boundary and use the framework conversion there. Preserve explicit
    length and the existing C-string convention for external callers.
    [SNI and ALPN casts](../../../ztls/src/Ztls.hh#L1664),
    [ECH decoding](../../ztls/src/engine/tls13.cc#L887),
    [ECH storage](../../ztls/src/engine/tls13.cc#L973)

## Amber flags

- **TLS suite table uses an arbitrary per-hub capacity.** Each hub carries
  16 pointers and fills the table from a null-terminated backend catalog
  with no bound tied to the destination. The current catalog fits.
  Derive storage from the supported descriptor count plus the terminator,
  or use a sized initialization-time array.
  [Hub table and initialization](../../../ztls/src/Ztls.hh#L2297),
  [backend catalog](../../ztls/src/engine/openssl.cc#L2523)
- **The Linux Rx packet fixture repeats capacities in storage and checks.**
  `SignJob` stores a 256-byte input and 64 algorithm slots. The callback
  derives the input limit from its field but repeats 64 for algorithms.
  Derive both checks from the declared capacities and tie the fixture
  sizes to the engine bounds or to an explicit fixture contract.
  [Storage and checks](../../../ztls/itest/ztlsrxpackettest.cc#L162)
- **Direct vault reads traverse more JSON than the lookup requires.**
  `File_::read_` walks every account and value to validate the aggregate.
  The load path then walks the accounts and selected account again through
  `FilePick`. Collect the selected views during the validation pass or
  reuse the existing traversal results. Preserve rejection of malformed
  unrelated records and the current duplicate-key behavior.
  [Load](../../../ztls/src/ZtlsVault.cc#L200),
  [validation walk](../../../ztls/src/ZtlsVault.cc#L270)
- **The HTTP client example bypasses framework file I/O and copies its
  request through temporary arrays.** It uses `FILE` and ignores write
  counts, asserts on open failure, and builds the request separately before
  appending it to the TLS stream. Use `ZiFile` with checked results and
  stream the request components directly. Preserve command-line diagnostics
  and the fixture's output files.
  [Request](../../../ztls/example/ztlsclient.cc#L54),
  [file output](../../../ztls/example/ztlsclient.cc#L109)
- **Error formatting uses a varargs buffer path.** `format_error` calls
  `snprintf` in three branches. Replace those branches with bounded Z
  formatting and preserve the exported formatter's size and termination
  contract. The text produced by `strerror_` is presentation.
  [Formatter](../../../ztls/src/ZtlsLib.cc#L81),
  [wrapper](../../../ztls/src/ZtlsLib.hh#L44)

## Evidence and limits

- The HMAC and HKDF singleton lookups are in their owning implementation
  files. The vault module is loaded without `ZiModule::GC` and explicitly
  unloaded only when factory resolution fails. These paths follow the
  corresponding audit rules.
  [HMAC](../../../ztls/src/ZtlsHMAC.cc#L20),
  [HKDF](../../../ztls/src/ZtlsKDF.cc#L19),
  [vault module](../../../ztls/src/ZtlsVault.cc#L775)
- Timed semaphore waits in the packet and D-Bus fixtures wait for actual
  notifications. Time is a failure deadline, and the interop fixture waits
  for bus name acquisition. `Provider::rx` in the Rx stub implements the
  provider's wait/wake contract.
  [Tx fixture](../../../ztls/itest/ztlstxpackettest.cc#L264),
  [D-Bus fixture](../../../ztls/itest/ztlsvaultdbustest.cc#L249),
  [interop](../../../ztls/interop/ztlsvaultinterop.cc#L54),
  [stub](../../../ztls/test/ZtlsRxStubTest.cc#L78)
- `SignatureWatch` retains its originating link and connection through
  readiness and the Rx post. The source shows an outstanding lifetime
  obligation. Retiring via a raw backpointer would require a guarantee from
  the link owner that queued readiness and resume work has drained. No
  reference cycle was established.
  [Registration](../../../ztls/src/Ztls.hh#L1206),
  [resume and retirement](../../../ztls/src/Ztls.hh#L1229),
  [stop barrier](../../../ztls/src/Ztls.hh#L2129)
- The stream header and tag carry, fixture pipe descriptor pairs, raw
  handshake's five epoch offsets, and constant-time crypto tables have
  protocol, API, or algorithm bounds. Preserve those invariants when
  addressing capacity and lookup findings. Benchmark hot-path changes
  where the audit identifies avoidable work.
  [Record carry](../../../ztls/src/ZtlsCxn.hh#L79),
  [pipe fixture](../../../ztls/itest/ztlsrxpackettest.cc#L162),
  [epoch offsets](../../../ztls/src/ZtlsEngine.hh#L1369),
  [Fusion masks](../../ztls/src/engine/fusion.cc#L357)
