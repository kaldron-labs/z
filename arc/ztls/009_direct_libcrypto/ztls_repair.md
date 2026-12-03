# Ztls audit repair plan

**Author** hrogers-kaldron  
**Status** Ready for implementation  
**Date** 2026-11-20

## Overview

This plan covers the 16 red and five amber findings in the [Ztls audit](ztls_findings.md). The audit examined 85 C++ files in the working tree at `92423e40a`, including local engine and test changes. The [implementation-readiness report](ztls_implementation_readiness_report.md) records the review decisions. Finding numbers in the steps below refer to the original audit. Audit finding 3 is closed. The shutdown registry still drains in one Rx turn.

## The Problem

Connections share the TLS receive thread (Rx). Waiting for signature registration on another thread delays unrelated connections. Native signature retirement can repeatedly resume a paused job on Rx. The audit traced these paths in source. Verify repeated pauses and retirement with a native provider job.

Callers can also lose the reason an operation failed. A TLS error may be formatted on a thread with a different OpenSSL error queue. A vault event can outlive the D-Bus reply containing its error name. Separately, fixed arrays can silently drop protocol offers or certificates, changing what negotiation and verification callbacks receive.

## Goals

- Let unrelated Rx work proceed during signing. A late completion must apply only to its originating connection generation. Server stop must wait for outstanding retirement work.
- Preserve the originating TLS, provider, OS, or D-Bus error through delivery. A consumer must be able to inspect the event after the producing thread or reply frame has released its data. Preserve the vault's existing missing-entry results.
- Deliver complete offer and certificate lists across the inline-to-heap transition. Preserve server ALPN preference and tie suite-table and fixture capacities to their documented inputs.
- Reduce repeated lookup, traversal, and copying while preserving age stanza parsing, vault validation and duplicate-key behavior, and example output.
- Make allocation and counter ownership explicit, preserving alignment and secret clearing, and defining telemetry in application payload bytes. Use OpenSSL libcrypto for cryptography and the embedded Ztls engine for TLS.
- Cover the remaining declaration, credential access, fixture, formatting, and byte-span findings with file-specific changes and verification criteria. Track each outcome back to the original finding.

## Non-Goals

Cipher redesign, changes to the TLS wire format, and a repository-wide style audit are outside this repair. Existing protocol and algorithm bounds, including handshake epoch offsets and constant-time lookup tables, remain part of the engine contract.

## Technical Plan

### Inline storage and growth for certificates and offers

In [ZtlsEngine.hh](../../../ztls/src/ZtlsEngine.hh), keep separate `#define`s for the initial certificate-chain, ALPN and certificate-compression capacities. Set each to 16 and name it for inline capacity. For each list, use `ZuDerive(T, (ZtBuiltin<ZtArray<E, ZtArrayHeapID<...>>, N>));` where `T` is the array type being defined, `E` is its element type, and `N` is the builtin size in elements. Supply the corresponding capacity macro for `N` and a descriptive heap ID for growth. Append every entry. The first N elements fit in the object, and the array grows on its named heap for longer inputs. Existing protocol, file-size and parsing rules govern acceptance. [Framework container](../../../zt/src/ZtBuiltin.hh)

| List | Element and ownership | Growth verification |
| --- | --- | --- |
| Peer certificate chain | Views into the received certificate message, valid through the verifier callback. | With N and N+1 entries, the verifier sees every certificate in wire order. |
| Local PEM chain | Owned DER certificates in the existing `CertificateChain` type. Use the same chain-capacity macro as peer input. | Load complete files at N and N+1. A subsequent malformed certificate that the parser rejects must leave the installed chain intact. |
| Peer ALPN offers | Length-bearing views into the ClientHello. | Place the server's preferred protocol last at N and N+1 and verify it is selected in both cases. |
| Peer compression algorithms | Decoded 16-bit IDs, including unfamiliar values, in wire order. | Put the only supported ID last at N and N+1 and verify it is considered in both cases. |

In [tls13.cc](../../ztls/src/engine/tls13.cc), obtain data and length after appending finishes so a growth allocation cannot invalidate a published view. Preserve normal construction, reset and destruction of the decoded ClientHello, including ECH re-decoding. In [the PEM loader](../../../ztls/src/ZtlsCredentials.cc), check the file size before allocating the input buffer. Reject empty files and files larger than `INT_MAX` bytes. For files within that bound, scan to the end and publish the temporary chain only on success.

### Receive-thread progress and shutdown

In [Ztls.hh](../../../ztls/src/Ztls.hh), suspend only the handshake waiting for signature registration. Rx queues registration and returns without waiting for a result. The event-loop task calls `addHandle` and processes any failure asynchronously through the fatal error path. Any completion posted to Rx carries the originating connection and generation. Keep that connection alive through registration, readiness, queued callbacks and retirement. A completion for a retired generation may finish its cleanup but cannot resume a replacement connection. Registration requires a started event loop. Treat an attempt before startup as a fatal application programming error. Failure to add a handle to a running event loop is fatal on both Windows and Linux. Preserve the originating diagnostic, including any native error code. Include outstanding registrations and retired jobs in the server stop barrier.

```text
Rx queues registration → event loop installs handler and primes it
provider readiness → originating Rx → resume active job or finish retired job
                                    → on another pause, await readiness again
```

In [openssl.cc](../../ztls/src/engine/openssl.cc), have retirement report another provider pause through the existing readiness mechanism. Resume on the owning Rx thread once readiness arrives. Verify repeated pauses with a native OpenSSL async job, including retirement during registration. The packet fixture's custom retirement callback covers a different path.

After the listener-close barrier, the server uses one Rx turn to walk the registry, retain the links it can acquire, release the iterator and call `down()` on each retained link. Accepted-connection and signature completion are tracked separately from that walk.

### Errors and credentials

Capture the operation, TLS result and associated OpenSSL detail on the thread where the operation fails. Pass the owned event through the common Tx retirement and Rx notification path in [Ztls.hh](../../../ztls/src/Ztls.hh). Remove the exported `format_error` API and its `strerror_` wrapper. Follow the [framework error convention](../../docs/FRAMEWORK.md#errors-and-events): return a `ZeException` through the existing result or error callback, or log the structured event with `ZiLOG` and return failure at a boundary that owns reporting. Render diagnostic text from values captured in the event. Check that an unrelated error on the receiving thread cannot replace the original result.

In [the Linux vault](../../../ztls/src/ZtlsVaultLinux.cc), retain the local D-Bus failure code for calls and prompt match registration, and copy the remote error name while the reply owns its bytes. Capture file and Windows credential errors at the failing call while preserving missing-entry semantics. Use the same `FileData` reader for load and save. Its `AsMap` mappings populate the `Accounts` and `Values` trees. Delete `FilePick` and look up the account and credential with `find()` on their respective trees. Cover duplicate keys and malformed unrelated entries. [File vault](../../../ztls/src/ZtlsVault.cc) · [Windows vault](../../../ztls/src/ZtlsVaultWindows.cc)

### Selection, storage and ownership

Index configured ALPN names when server configuration is established, retaining the earliest configured rank for duplicate names. Scan accepted peer offers once and select the lowest matching rank. In [ZtlsAge.cc](../../../ztls/src/ZtlsAge.cc), classify each stanza once with `ZuMatcher` and keep its argument and body checks in the corresponding parser.

Use a shared, heap-identified array type for the embedded OpenSSL suite catalog and selected suite lists. Let each engine context own its selection and pass read-only, length-bearing views to consumers. Build the lists during initialization, preserving suite order and Fusion substitution. Derive packet signing fixture checks from the declared fields. Give the concrete engine allocations identified in audit finding 8 type-specific `ZmNHeap` identities after checking allocation/free pairing, pointer recovery, alignment and secret clearing. Apply first-base named heaps to the concrete example and fixture links in finding 9. Preserve descriptor-sized allocation for runtime-sized objects.

Keep all four application telemetry counters as plain `uint64_t` members. Rx increments `m_rxInCount` and `m_rxInBytes` when it queues a nonempty plaintext buffer for the application. Tx increments `m_txInCount` and `m_txInBytes` when it packetizes an application buffer. Count one buffer and its plaintext length on the owning thread. TLS control traffic and record overhead contribute zero. Concurrent reads of each counter and of count/byte pairs may be approximate.

### API and maintenance changes

Remove the pre-1.1 shim, BoringSSL paths and dead code, including the obsolete AEAD wrappers. Follow the [repository naming guidelines](../../docs/STYLE.md) throughout the affected code. Update declarations and their users together. Move exposed fields ahead of behavior, move the item-independent property entry outside its template, and expose a narrow move accessor for client credentials. Keep object layout requirements visible when moving members.

Use length-bearing spans throughout Ztls name setters and migrate their consumers. Consolidate packet-fixture certificate setup and teardown while preserving each fixture's failure handling. In the HTTP client example, write through checked framework file operations and append request components directly. Apply the audit's loop-bound and repeated-byte-read fixes in the age, key and interop paths. Verify the original command-line diagnostics, output files and interoperability behavior.

## Alternatives Considered

The author superseded the earlier proposal to reject the seventeenth entry. A named inline capacity keeps common lists inside their owning object while allowing longer valid inputs to reach the consumer in full. Reserving the full wire maximum up front would enlarge every instance. Silently truncating a list could change verification, negotiation or the installed credentials.

## Detailed Implementation Plan

Paths below are relative to the repository root. Red finding numbers follow the audit. A1–A5 identify the amber findings in source order.

1. **Register and retire signature jobs asynchronously (1–2).** In `ztls/src/Ztls.hh`, remove the synchronous boolean result and `ZmBlock<bool>` from `asyncAddHandle`. Rx queues the operation and continues. Handle any `addHandle` failure asynchronously in the posted operation. Install the watch and account for the job on Rx before posting registration. The event loop’s synchronous priming callback consumes the first notification. Only actual readiness removes the handle and posts a resume to Rx. Use the retained connection and generation to choose active resume or retirement if disconnect occurred in the meantime. A fresh pause arms the new handle with fresh priming state under the same outstanding job. Balance the outstanding-operation count once, after all registration and job callbacks for that operation finish. Preserve event-loop ownership of descriptor removal.

   In `ztls/src/ZtlsCxn.hh` and `ztls/src/engine/tls13.cc`, revise the retirement callback and its caller together so a fresh pause retains the callback and job state. In `ztls/src/engine/openssl.cc`, separate final resource release from advancing a paused job. On readiness, advance once, obtain the current descriptor on a fresh pause, and release resources on completion.

   Enforce the started-loop precondition at the registration boundary and report a violation through the fatal application error path. Route every handle-registration failure on Windows and Linux through fatal error handling. When the event loop has already reported the failure, preserve that diagnostic and avoid reporting it twice. If a configured fatal handler returns, retain the paused job and its connection through fatal teardown. Release provider-owned resources only upon confirmed completion or cancellation.
2. **Verify shutdown with a pending signature (1–2).** In `ztls/itest/ztlsrxpackettest.cc`, update the existing mocked retirement callback in the same change as the engine callback contract and have it report completion when it releases its job. Extend that Linux integration target with a test OpenSSL signer whose native job pauses twice, using independently signalled readiness events. Exercise the production signing and retirement callbacks. Request disconnect and stop while paused. After the first signal, verify the second pause retains the job and an unrelated Rx callback runs. After the second signal, require exactly one release and stop completion. Use event notifications for ordering. Audit finding 3 is closed. Both proposed changes, budgeting application callbacks and batching the shutdown registry walk, were withdrawn during readiness review.
3. **Preserve error identity (4–5, 15, A5).** In `ztls/src/ZtlsLib.cc` and `ztls/src/ZtlsLib.hh`, remove the formatter declaration and implementation, the thread-local `StrError` buffer and its wrapper. In `ztls/src/ZtlsPK.hh`, delete the unused bignum read and write error macros and their formatting helpers. Preserve call-site locations for errors reported by live callers. In the receive, Tx handoff and Tx failure paths, construct events at the producer with the operation and original code. Include OpenSSL detail only when attributable to that operation. Keep existing error callbacks responsible for reporting.

   In `ztls/src/Ztls.hh`, use one internal `txError(gen, ZeException, origin)` path. Preserve the rejected-send origin decision and pass true for engine failure on the active connection. On Tx, mark a matching Tx connection closing and retain it for physical close only when origin is true. On Rx, close the retained connection, deliver the event to the configured callback, then disconnect the link only if origin is true and the failed generation is still current with a connection present. Verify that a stale send for A reports an error and replacement B can still send, and that a failure on current B reports an error and disconnects B.

   In `ztls/src/ZtlsVaultLinux.cc`, preserve the D-Bus error code on calls and prompt registration and own the remote name. In `ztls/src/ZtlsVault.cc` and `ztls/src/ZtlsVaultWindows.cc`, capture native errors immediately on failed operations and retain each backend's existing missing-entry result.

   Exercise event rendering after the producer’s error queue has changed in `ztls/test/ZtlsCryptoFailTest.cc`, cross-thread notification in `ztls/itest/ztlstxpackettest.cc`, and deferred remote-error rendering in `ztls/itest/ztlsvaultdbustest.cc`. Use `ztls/test/ZtlsVaultTest.cc` for file errors and platform-specific credential results.
4. **Use growable inline arrays for chains and offers (6).** Declare the three inline-capacity macros and update the owned certificate-chain type in `ztls/src/ZtlsEngine.hh`. Remove the parser’s `num_certs` local and the ClientHello fields `alpn.count` and `cert_compression_algos.count`. Append with `push()` and pass one typed span through each consuming interface. Change the callback declaration, every implementation and every caller together, including exported Ztls headers.

   Migrate ClientHello parameters, client handshake properties, certificate verification and emission, compression algorithm selection, signing algorithm lists, and both OpenSSL suite catalogs. Update the transport and OpenSSL callbacks in `ztls/src/Ztls.hh`, `ztls/src/ZtlsEngineOpenSSL.hh` and `ztls/src/engine/openssl.cc`, and the certificate builders in `ztls/src/engine/certificate_compression.h` and `ztls/src/engine/certificate_compression.cc`. Propagate the signatures through Zquic, tests, fixtures and examples. Extract pointer and count only at a third-party API that requires them. Verify by searching declarations and callers for residual list/count pairs, sentinel walks and compatibility overloads on these paths. Remove other locals that only mirror the converted arrays’ length or capacity.

   Use the derived arrays for peer input in `ztls/src/engine/tls13.cc` and remove the local count cutoff in `ztls/src/ZtlsCredentials.cc`. In `ztls/test/ZtlsRawHandshakeTest.cc` and `ztls/test/ZtlsPKTest.cc`, derive the N and N+1 cases from the macros and verify the consumer receives the final entry. After installing an N+1 PEM chain, attempt replacement first with a malformed trailing certificate and then with an oversized file. Use a sparse file of `INT_MAX + 1` bytes for the size check. Each load must return failure and leave the installed chain intact.
5. **Simplify lookups and capacity handling (7, A1–A3).** In `ztls/src/Ztls.hh`, build the server preference index from the owned configuration, tie its lifetime to that configuration, and replace the hub’s fixed suite table with the same `ZuDerive`d `ZtBuiltin<ZtArray<...>, N>` pattern for suite pointers, with a dedicated heap ID and a separate suite inline-capacity macro. Declare the shared type in `ztls/src/ZtlsEngine.hh` and use it for the default catalog in `ztls/src/ZtlsEngineOpenSSL.hh` and `ztls/src/engine/openssl.cc`. Make `context_t::cipher_suites` own the selected array directly. Populate it with `push()` during initialization. Remove the redundant hub table and the running `n` counters in the Ztls and Zquic suite builders. Use length-bearing `ZuSpan` views for read-only helpers. In `ztls/src/engine/tls13.cc`, update lookup, negotiation, key scheduling, and every configured-suite traversal to use the list length, including empty-list handling. Store only suite entries. Preserve preference order, optional suites and Fusion substitutions.

   In `zquic/src/ZquicCrypto.hh` and `zquic/src/ZquicCrypto.cc`, populate the context array with suites passing the existing QUIC filter and update reset handling. Migrate suite-list setup and iteration in `ztls/test/ZtlsBufferTest.cc`, `ztls/test/ZtlsRawHandshakeTest.cc`, `ztls/test/ZtlsRxPacketTest.cc` and `ztls/test/ZtlsRxStubTest.cc`. Rebuild consumers of the exported catalog because its representation changes.

   In `ztls/src/ZtlsAge.cc`, dispatch the stanza type once, preserving unknown stanza bodies and malformed argument handling. Extend `ztls/test/ZtlsAgeTest.cc` for those cases.

   In `ztls/src/ZtlsVault.cc`, delete `FilePick`, its `ZfJSON_Fmt` declaration, and the now-unused `FileView` mapping. Make the shared reader take `FileData &` directly. Load the validated aggregate into its existing `Accounts` and `Values` maps, then use `data.accounts.find(m_account)` and `account->val().find(key)`. Preserve the missing-credential result for either miss and keep the backing storage alive through the callback. Map loading determines duplicate-key behavior. Check duplicate keys and malformed unrelated accounts in `ztls/test/ZtlsVaultTest.cc`.

   In `ztls/itest/ztlsrxpackettest.cc`, make the paused signing fixture own copies of the input bytes and algorithm span in heap-identified builtin arrays. Use the engine’s existing CertificateVerify signing-input bound from `ztls/src/engine/tls13.cc` and `Ztls_MAX_SIGNATURE_ALGORITHMS` as their respective builtin sizes. Share the signing-input bound in `ztls/src/ZtlsEngine.hh` under a repository-style name. Copy the full spans on entry and derive the views passed on resume from the owned arrays. Remove the private 256/64 limits and duplicate length/count members.
6. **Correct heap use and counter placement (8–10).** Pair allocation and release for the schedule and HMAC in `ztls/src/engine/tls13.cc`, the X9.62 and EVP contexts in `ztls/src/engine/openssl.cc`, and both GCM storage types in `ztls/src/engine/fusion.cc`. Check concrete pointer recovery, alignment, construction, teardown and clearing for each pair.

   Add named first-base link heaps in `ztls/example/ztlsclient.cc`, `ztls/example/ztlsserver.cc`, `ztls/itest/ztlsrxpackettest.cc`, `ztls/itest/ztlstxpackettest.cc`, `ztls/test/ZtlsAsyncTest.cc` and `ztls/test/ZtlsBufferTest.cc`. Reorder existing heap bases in `ztls/test/ZtlsRxStubTest.cc`.

   In `ztls/src/Ztls.hh`, group counters by actual writer. Remove the byte increment from `finalizeTxBuf`. In the application-only callback that increments `m_txInCount`, add the input plaintext length to `m_txInBytes` once per application buffer. This excludes handshake traffic, alerts, KeyUpdate and record overhead, including a KeyUpdate sent alongside application data. Keep both Rx counters in the Rx member group and both Tx counters in the Tx member group. Use plain `uint64_t` for all four. Approximate telemetry requires no locks, atomics or synchronized snapshots. Check payload-only accounting in a quiescent fixture.
7. **Reconcile compatibility and names (11–12).** Keep the configured OpenSSL `libcrypto >= 3.5` baseline. Delete the pre-1.1 shim and BoringSSL branches from `ztls/src/engine/openssl.cc` and `ztls/src/ZtlsEngineOpenSSL.hh`. Remove dead declarations and definitions, including `aead_encrypt_init`, `aead_encrypt_update` and `aead_encrypt_final` from `ztls/src/ZtlsEngine.hh`. Verify that Ztls builds using libcrypto alone for OpenSSL functionality and that the resulting library has no libssl dependency.

   Rename owned long declarations and numbered variadic macros together with their references in `ztls/src/ZtlsEngine.hh`, `ztls/src/ZtlsEngineOpenSSL.hh`, `ztls/src/engine/openssl.cc`, `ztls/src/engine/tls13.cc` and `ztls/src/engine/hpke.cc`. Inventory exact symbol uses before editing, including `zquic/src/ZquicCrypto.cc` and dependent tests. Apply the repository naming rules to Z-owned declarations and all callers. Address unpaired helper suffixes in `ztls/src/Ztls.hh`, `ztls/src/ZtlsAge.cc` and `ztls/src/ZtlsVault.cc` with matching declarations. Update the test macro declarations and invocations in `ztls/test/ZtlsBufferTest.cc` and `ztls/test/ZtlsPKTest.cc`.
8. **Clarify state and internal interfaces (13–14, 16).** Move exposed fields ahead of methods and alias complex member types in `ztls/src/ZtlsCxn.hh`, the signature watch in `ztls/src/Ztls.hh`, and the link in `ztls/example/ztlsclient.cc`. Check field initialization order and aligned ownership groups. Lift the item-independent entry out of the template in `ztls/src/ZtlsVaultSS.hh`. Add the key move accessor to the parameter owner in `ztls/src/Ztls.hh` and use it in client initialization. Carry length-bearing names from the transport and ECH parser through the internal assignment boundary in `ztls/src/Ztls.hh` and `ztls/src/engine/tls13.cc`; change the exported name setter declarations in `ztls/src/ZtlsEngine.hh` and migrate their callers.
9. **Consolidate fixture setup and finish local repairs (15, A4).** Create `ztls/itest/ZtlsPacketCert.hh` for the two packet integration fixtures' certificate setup and cleanup. Include it from `ztls/itest/ztlsrxpackettest.cc` and `ztls/itest/ztlstxpackettest.cc` and list it in `ztls/itest/Makefile.am` for distribution. Preserve independent temporary paths and cleanup after partial setup. In `ztls/src/ZtlsAge.cc` and `ztls/src/ZtlsPKOps.cc`, cache invariant bounds and repeated indexed reads identified by the audit. Read each candidate trailing byte once when trimming a line in `ztls/interop/ztlsageinterop.cc`. In `ztls/example/ztlsclient.cc`, append request components directly and check open and write results through framework I/O. Compare request bytes, output files and command-line diagnostics.
10. **Verify the repair series.** Start from the configured working tree and record its revision and local changes, including the raw-handshake fixture. Build with top-level `make -j8` before running `make -C ztls/test test`, `make -C ztls/itest test`, `make -C ztls/interop test` and `make -C zquic/test test`.

   Build the optional age interop program with `make -C ztls/interop ztlsageinterop` and check round trips in both directions against the reference CLI, comparing the recovered bytes as described in the [interop instructions](../../../ztls/test/README.md#L57). Run platform-specific vault paths on their supported platforms and exercise Fusion on a supported CPU. Verify the native repeated-pause path independently of the mocked retirement hook. Check ALPN server preference after array growth and verify that only application payload contributes to the Rx and Tx counters. Record unsupported or unavailable verification separately from passing results. Follow the repository's [build instructions](../../docs/BUILD.md) when switching configurations.

*Drafted with EGM.*
