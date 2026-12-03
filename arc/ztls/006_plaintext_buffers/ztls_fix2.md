# Ztls incremental receive decryption

Status: implementation plan. This is a separate Rx migration following [ztls_fix.md](ztls_fix.md); it does not describe the current implementation.

## Required behavior

Receive ciphertext in packet-sized `RxTCP` buffers and decrypt successive input spans serially into one contiguous, record-sized `RxTLS` plaintext buffer. Deliver a completed, authenticated application record through the existing `ZiRxStream`. Do not gather a whole ciphertext record, copy it into the plaintext buffer, then decrypt it in place.

The normal flow is:

```text
ZiMultiplex / TCP backend
  -> RxTCP ciphertext buffer
  -> incremental TLS header / IV / ciphertext / tag processing
  -> RxTLS plaintext record buffer
  -> authentication succeeds
  -> ZiRxStream
  -> application process()
```

Keep Zi and Ztcp frozen. Consume their existing allocator, receive-context, dispatch and teardown APIs. The Tx packet-output implementation from ztls_fix.md remains in use, including handshake/control output.

Ztls must work identically with or without a ZiMultiplex plugin and must not test for plugin presence or identify its packet-I/O backend. RxTCP allocation and receive-context provisioning encapsulate builtin buffers versus stubs with special backing. Once received bytes are available, Ztls consumes the IOBuf's readable span and retains/releases its existing reference through the same path. It neither requires builtin packet storage nor accesses registration/UMEM details. RxTLS plaintext remains ordinary builtin/heap storage on both backends. This mirrors the TxTLS plaintext / TxTCP packet-storage separation in ztls_fix.md.

## Buffer roles and geometry

| Role | Allocation and lifetime |
| --- | --- |
| Ciphertext input | `RxTCP`, with packet-sized capacity. Kernel TCP uses `IOBufBuiltin` backing; a plugin may supply a backingless context stub and attach registered received backing. Retain the original buffer only until its bytes have been consumed by serial decryption or an owner handoff. |
| Application plaintext | `RxTLS`, ordinary unregistered `IOBufBuiltin` storage with 16 KiB application-record capacity plus the deterministic internal allowance needed by supported TLS formats. Hold privately during decryption, then transfer its existing reference to `ZiRxStream` after authentication. |
| TLS parser state | Small, bounded header, explicit-IV and tag carry storage, counters and serial AEAD state. No record-sized ciphertext scratch. |
| Handshake messages | Reuse the TLS state machine's existing handshake/transcript storage where messages span records. This is distinct from gathering encrypted record input. |

Treat “MSS-sized input” as receive-buffer geometry, not a requirement that kernel TCP preserve Ethernet packet boundaries. A read may contain part of a record, several records or bytes crossing any TLS boundary. For a packet backend, received TCP payload spans naturally arrive from packet backing. Both feed the same incremental parser.

Choose the RxTCP builtin size from the intended local packet-payload geometry and configure/register it before start. Do not use a peer's advertised MSS, or the connection's outbound `mps`, as a negotiated receive limit. Preserve the actual capacity returned by the allocator; a smaller read chunk remains valid input. Plugin physical backing is sized by its local network interface.

Change the default RxTLS geometry to accommodate a complete supported record without growth. Sixteen KiB is the application plaintext capacity, not necessarily the complete private decryption extent: TLS 1.3 also decrypts its inner content type and padding. Derive the additional allowance from the dependency's supported record bounds and negotiated format, and name/document the constants. Headers, explicit IVs and tags are parsed separately and do not become application plaintext. Reserve enough builtin storage before decryption begins; never grow or relocate a destination while the AEAD retains its pointer. Validate custom RxTLS geometry during initialization and fail an insufficient configuration with an actionable error.

## Incremental receive state machine

Maintain one record operation per TLS connection, entirely on the Ztls Rx owner:

1. Accumulate the five-byte TLS header in fixed parser storage. Parse its declared length and apply the existing integrity and supported-record bounds before allocating or writing output.
2. Collect any explicit IV. Determine ciphertext and tag extents from the record header and negotiated protection. Initialize the record nonce, AAD and serial decrypt state once.
3. Acquire one RxTLS record buffer and retain it privately. Decrypt successive ciphertext spans directly into its unused contiguous output extent. Input and output backing are distinct. Preserve the cipher stream and authentication state across calls; packet boundaries cause no cipher restart, padding or record-sequence change.
4. Collect the authentication tag, including when it crosses input buffers, and finalize verification once. Bytes written before successful verification are provisional: no application callback, stream publication, content-type dispatch or handshake side effect may consume them.
5. After successful authentication, apply the existing TLS version's record interpretation. For TLS 1.3, remove padding and the inner content type, then dispatch the authenticated content. Application data becomes the buffer's readable span and is pushed into `m_rxStream`; handshake/control data goes to the existing TLS state machine. Reject output exceeding the supported application-record limit before publication.
6. Retire record state and advance the receive sequence according to the existing TLS rules. Continue with any unconsumed bytes in the same input buffer. Release input backing as soon as its bytes are no longer needed.

A zero-length application record does not require an application callback. Preserve existing handling of alerts, close-notify, compatibility CCS, early data and KeyUpdate, including the current ownership of receive keys and detached Tx keys. Authentication must precede interpreting encrypted control content. Key changes take effect at record boundaries even when the next record is already present in the same input buffer.

Authentication, parser or backend failure discards the current provisional record and terminates the originating connection through the existing error path. Do not retry that record on the same cipher state. Apply existing secret-clearing conventions to failed provisional plaintext and serial crypto state before reuse. EOF in a partial record follows the existing TLS truncation policy. Teardown releases the current input/output references and invalidates queued work through the existing generation guards.

## zpicotls API and backend changes

The current `ptls_recv_chunks` API is a Tx-output sink adapter around ordinary `ptls_receive`; its name does not imply incremental decryption. Add an explicitly incremental receive API in the dependency, with the following contract:

- Accept a ciphertext span and report exactly how many input bytes were consumed.
- Retain bounded record-parser and serial AEAD state across calls.
- Obtain a contiguous private destination through a synchronous plaintext sink. The sink reserves record output, exposes its pointer/capacity and receives authenticated completion or discard. Ztls owns the actual IOBuf and keeps that pointer valid until completion/discard.
- Permit returning at each completed record boundary, so Ztls can process authenticated output and observe teardown before continuing through coalesced input. Distinguish record completion, incomplete input, asynchronous handshake work and terminal errors without treating ordinary fragmentation as failure.
- Reuse existing handshake and post-handshake processing, properties, key transitions and transcript logic. Outbound records generated on Rx use the serial Tx record sink from ztls_fix.md.
- Do not invoke application `process()` from inside an unfinished crypto/state-machine operation. Ztls delivers completed plaintext after that operation returns.

Settle the exported names and signatures in the dependency header before migrating callers. An appropriate surface is a stream-receive entry point plus a small plaintext reservation/completion/discard sink; it must not expose Zi types or require an independently allocated operation object. Preserve existing contiguous APIs for their current Zquic and other callers. Share record interpretation and state transitions rather than introducing a second TLS protocol implementation. The new path must bypass whole-record ciphertext accumulation in `parse_record`.

Add optional checked serial decryption callbacks alongside the serial encryption callbacks in `ptls_aead_context_t`:

- Begin with the record sequence/nonce and AAD.
- Consume a ciphertext span into the supplied output span, reporting bytes written.
- Finish with the received tag and return authentication success or failure.

For supported AEADs, account for actual output capacity and bounded backend carry; do not assume arbitrary provider buffering is harmless. Validate selected backends' support before accepting traffic. Translate backend failures to the dependency's existing error codes in release builds as well as debug builds. C++ sink callbacks must translate exceptions before returning through the C API.

OpenSSL uses checked `EVP_DecryptInit_ex`, successive `EVP_DecryptUpdate` calls and final tag verification with `EVP_DecryptFinal_ex`. Keep the nonce/AAD continuous across chunks. Plaintext emitted by update remains private until final verification.

Fusion reuses the expanded keys, accelerated AES/CTR and GHASH facilities. Authenticate incoming ciphertext in order, preserve counter/keystream and GHASH carry across spans, process final authentication lengths once and compare the tag using the existing constant-time facility. Retain accelerated full-block processing for supported variants, with bounded carry for partial/unaligned spans. Do not flatten ciphertext to use the existing one-shot decryptor. Clear serial state on disposal and terminal failure.

Cover both currently supported TLS versions and all selected AES-GCM/ChaCha20-Poly1305 backends. Unsupported selected serial backends fail configuration; they must not silently restore ciphertext gathering.

## Ztls and Zi receive integration

Replace Ztls's ciphertext `ZiRx<parseHdr, recvRecord>` framing with a transport-chunk callback using the existing Zi receive context. That callback hands the original RxTCP buffer and valid range to the TLS Rx owner, then supplies the next RxTCP receive buffer or stub. Do not grow network input buffers to the declared TLS record length and do not replace them with App framing allocations. Zi's generic framing implementation remains unchanged.

`ZiRxContext::buf->length` is the available input; there is no separate latest receive-count field. Initialization may have no input backing. Process only the readable view, preserve allocator headroom, and re-read context state after callbacks. Rearm/replace contexts through the existing Zi receive API so its current recv notification contract reaches the selected backend. Do not branch on plugin presence, require allocated backing before reception, or assume builtin packet storage.

When multiplexer Rx and TLS Rx differ, transfer the original buffer reference and range through the established owner-directed dispatch. Carry the originating physical connection and generation needed to reject stale work. Do not touch TLS parser/key state on mux Rx or inspect receive contexts from TLS Rx. Input can be released after decryption consumes its span, even while the plaintext record remains incomplete. Keep the existing asynchronous owner-drain barriers; add no buffer-level reference back to the owning link.

Do not introduce an unbounded ciphertext queue or eagerly retain a whole flight merely to cross shards. Use the existing receive admission/lifecycle mechanisms and bounded scheduler servicing. Resume incomplete record processing when more input arrives. Async handshake suspension retains only the input/state required by that existing operation and resumes on its proper owner; test the resulting queueing and teardown explicitly.

Preserve application-facing `process(RxStream &)` behavior. Authenticated plaintext records remain separate buffers in the stream; application message framing may span those records. Remove the complete-ciphertext `rcvd_` copy, its in-place decrypt helper and the App ciphertext framing allocator after all callers are migrated. Preserve application framing allocators unrelated to TLS ciphertext and keep all Tx allocator roles unchanged.

## Implementation sequence and file inventory

1. **Dependency support and isolated verification.** Modify `../zpicotls/include/zpicotls.h`, `lib/picotls.c`, `lib/openssl.c`, `lib/fusion.c` and `include/zpicotls/fusion.h` for the new receive/parser and serial decrypt contracts. Extend `t/vector-tx.c`, `t/openssl.c` and `t/fusion.c`, or add a focused receive-stream test target in its existing CMake build. Preserve current contiguous and serial-Tx behavior.
2. **Atomic Ztls/caller migration.** Modify `ztls/src/Ztls.hh` for packet input, record-sized RxTLS defaults, private plaintext ownership and stream delivery. Keep any backend-facing declarations in `ztls/src/ZtlsBackend.hh`. Add a compile/link capability check in `configure.ac` and update `docs/DEPENDENCIES.md`. Remove obsolete TLS ciphertext framing configuration/accessors and migrate `zhttp/src/ZhttpConfig.hh`, `ZhttpNative.hh`, `ZhttpH2Hub.hh`, relevant client/server forwarding, examples, tests, integration and interoperability fixtures in the same buildable phase. Enumerate actual callers with `rg` before removal. Do not remove framing used by other transports.
3. **Ztls verification and documentation.** Add `ztls/test/ZtlsRxPacketTest.cc` for isolated packet/span input, destination geometry, lifetime and authentication gating. Add `ztls/itest/ztlsrxpackettest.cc` for a working kernel TCP pair. Register the targets in their existing Makefiles and update module/test/integration READMEs. Adapt `ZtlsBufHookTest.cc`, `ZtlsAsyncTest.cc` and the packet Tx integration fixture as required; their Tx guarantees remain regression requirements.
4. **Reconcile transport planning.** Update `design_draft.md`'s Ztls receive prerequisite to this direct incremental path. Retain generic registered-Rx-to-heap growth as an available Zi facility for other consumers; this migration's packet input does not use it to assemble TLS records. Record verification evidence without rewriting historical reviews as if they covered the new Rx implementation.

## Rebuild and retest procedure

Adopt [REBUILD.md](REBUILD.md) as the authoritative rebuild and retest procedure, including its phase order, dependency gates, interoperability/downstream stages, debugging and cleanup requirements. Use Clang debug only, reuse existing builds, avoid unnecessary clean builds and batch rebuilds. Build the updated zpicotls dependency before its Ztls/Zquic/Zhttp consumers, then follow the prescribed phases. Use subagents as REBUILD.md directs, sharing one make jobserver with eight jobs across all agents.

Zi and Ztcp remain frozen; preserve completed lower-phase baselines. Record any defect in a frozen dependency for the author rather than expanding this migration into lower-layer repairs. The verification cases below supplement REBUILD.md; they do not replace its rebuild/retest gates. This document specifies future execution and does not claim that those gates have run.

## Verification and completion gates

- Feed identical wire records through contiguous and incremental receivers; compare authenticated plaintext, control effects, sequence/key transitions and consumed input. Exercise TLS 1.2/1.3 and selected OpenSSL/Fusion variants.
- Split input at every header, explicit-IV, cipher-block and tag boundary, including one-byte chunks, empty calls, coalesced records and a complete 16 KiB application record. Cover TLS 1.3 inner content type/padding and consecutive records with changing keys.
- Verify direct decryption from disjoint input backing into one stable RxTLS record allocation. Check fixed receive capacity, allocator headroom/tailroom sentinels, permitted unaligned input and no whole-record ciphertext allocation/copy.
- Corrupt the tag, header or ciphertext and truncate each record region. Assert no provisional plaintext reaches `ZiRxStream` or application/handshake dispatch. Verify the failure path releases input/output and clears private state.
- Exercise partial/async handshakes, authenticated control records, tickets, KeyUpdate and close-notify. Use the existing Tx packet sink for resulting output and test reservation failure there.
- Exercise mux Rx equal to and different from TLS Rx; close/reconnect/restart while input or a provisional record is pending. Reject stale generations and verify exactly-once release without locks or owner reference cycles.
- Run a kernel TCP pair with deliberately small RxTCP buffers and arbitrary write segmentation/coalescing. Validate RxTCP input and RxTLS output allocator identities, payload integrity, record lifetime and application framing across records. Later run the same TLS application through Zutcp's packet backend; no AF_XDP knowledge belongs in Ztls.
- Run the same Rx processing against builtin RxTCP buffers and stub-backed packet buffers, including backing absent before reception, allocator headroom and retained-buffer release. Assert identical plaintext, authentication gating and lifecycle behavior without backend-specific branches in Ztls.
- Keep all ztls_fix.md Tx tests passing. A green working pair alone does not prove authentication gating or absence of ciphertext gathering; the isolated sink/backend tests must establish those invariants.

Completion requires serial decryption from received packet/chunk backing directly into the private record buffer, publication only after authentication, and unchanged application stream semantics, with no whole-record ciphertext gathering or intermediate copy on this receive path.
