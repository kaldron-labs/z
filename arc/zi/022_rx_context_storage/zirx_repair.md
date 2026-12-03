# ZiRx receive-context and message-storage separation

Status: narrow repair plan. No implementation or rebuild is implied.

## Required invariant

ZiRx must provision a connection's `rxContext` only with buffers from that connection's network receive allocator. For TCP this is `ZiCxnInfo::rxAllocator` with role RxTCP; the existing UDP example uses RxUDP under the same rule. App-allocated framing buffers must never be installed in `io.buf` for subsequent transport reception.

Use App allocation only when framing requires writable storage to copy/coalesce message bytes. A complete message already present in one received buffer may be delivered by retaining that original backing. The packet buffer and an accumulated message are different objects with independent lifetimes.

The resulting flow is:

```text
connection RxTCP allocator -> rxContext -> received packet/chunk
                                       -> complete message: retain received backing
                                       -> fragmented/split message: App framing storage
                                       -> existing Body callback
```

This repair explicitly changes ZiRx in Zi. It is separate from the earlier frozen-Zi scope of the TLS and QUIC migration plans; it does not authorize unrelated Zi changes.

## Current defect

Both `recv` and `recvSync` in `zi/src/ZiRx.hh` use `impl()->rxAllocator()` to initialize an empty context. That hook also supplies framing allocations. Their processing loops leave incomplete message storage in `io.buf`, grow it there, and install trailing-message storage back into the same context.

Zdb and the Zi examples currently return an App allocator from that hook. As a result, the correctly supplied network allocator in ZiCxnInfo is bypassed when ZiRx provisions reception. Merely changing initial allocation is insufficient: subsequent incomplete/trailing-message paths would still put App storage into the context.

The existing plugin allocator contract makes the distinction observable. RxTCP/RxUDP allocation returns a metadata-only stub until the backend receives a packet; nonzero initial length is rejected. App framing allocations can request an initial length and use normal heap growth. ZiRx must consume these contracts without checking plugin presence.

## Narrow implementation

### Allocator responsibilities

- Obtain receive buffers directly from `io.cxn->info().rxAllocator`, using `allocBuf(impl, 0)`. Preserve the provider's initial skip, size and backing. Do not derive a receive limit from outbound connection mps or pass an initial message length to the network allocator.
- Retain the existing CRTP `impl()->rxAllocator()` hook as the App framing allocator for this repair. Document its framing-only meaning rather than renaming every dependent or introducing a third allocator interface. Its configuration must select App storage.
- Keep `recvMem` and `recvMemSync` using that App hook. They frame explicitly supplied memory and do not populate a connection receive context.
- Include the existing ZiConnection definition where needed to access its information; preserve the header dependency direction and do not add ZiMultiplex APIs.

### Framing storage outside rxContext

Give each armed receive callback one separate `ZmRef<ZiIOBuf>` for an unfinished or trailing message. Capture it as mutable state in the existing ZiRxFn closure, so completing/replacing the callback releases that state through existing callback lifetime. Do not add a separately allocated framing operation, queue, global map, lock or connection back-reference.

The callback must tolerate an empty receive buffer or a backingless stub before reception. It must not run Hdr or access payload until a readable span exists. Never grow, replace backing on, or install an App buffer as the network receive target.

For `recv`:

1. Detach available input from `io.buf` into a local reference. Arrange the next receive buffer from the connection's network allocator, preserving any explicit receive rearm performed by a callback.
2. If there is no pending message, inspect the received readable span with the existing Hdr callback and existing maximum-message checks.
3. If the span is exactly one complete message, transfer its original reference to Body without an App allocation or payload copy.
4. If a complete leading message has trailing bytes, preserve the existing contiguous Body contract: retain the leading message's original backing, copy the trailing bytes into separate App framing storage and truncate only the delivered view. Keep that App storage outside the receive context. Process complete trailing messages before waiting for further input.
5. If a message is incomplete, copy its received prefix into the separate App accumulator. When a total length is known, reserve its required capacity there under MaxBufSize; otherwise accumulate the bounded prefix needed by Hdr. Append subsequent input to this accumulator, never to a receive target. Once complete, transfer it to Body and retain any remainder separately.
6. After consuming available input and pending complete messages, leave the callback armed with an empty network receive buffer/stub and return to transport servicing. No accumulation buffer is used for the next kernel/backend receive.

Copying trailing bytes preserves the existing algorithm and callback interface. Do not introduce slice wrappers, scatter/gather framing or a second message queue merely to eliminate this existing copy. Avoid copying the same accumulated prefix on every packet; retain and grow only the App accumulator as required.

For `recvSync`, use the same network/framing separation and shared header/bounds logic. Body continues to borrow the current message buffer and may return a positive consumed length no greater than the framed length. Preserve and process remaining bytes according to that return value. A complete received message can be borrowed directly; data needing retention/coalescing uses the App accumulator. Do not restore the old behavior of gathering an incomplete message by appending further network reads into its buffer.

### Callback and lifecycle behavior

Preserve Hdr's positive/INT_MAX/error results, Body's success/drop/error behavior and synchronous partial-consumption semantics. Body returning zero drops the pending remainder as currently documented; negative results disconnect. Keep MaxBufSize enforcement and existing malformed-input handling.

Prepare pending state before calling Body. Body may complete, disconnect or replace/rearm the receive callback; do not subsequently overwrite its context or access state in a closure it has retired. Move needed state into local references before invoking external callbacks and use only those locals afterward. A completed/disconnected context must not receive a fresh buffer merely because framing had more input.

Use the existing owner-directed receive/rearm path so plugins receive current-context notifications. No plugin test or special backing access belongs in ZiRx. An empty stub is not an allocation failure; a null network allocation follows the current receive failure/disconnect contract. App allocation follows the existing heap-failure mechanism.

Keep framing and receive-context access on mx Rx, as with current ZiRx. Cross-shard Body dispatch retains the original message reference; it does not make the originating context or accumulator cross-shard mutable. Callback completion/replacement and existing teardown must release all partial input and framing storage without a new timer or lifetime counter.

## Corollary dependent repairs

The current source search finds connection-mode users in Zdb and three Zi examples, plus the in-memory test harness. Repeat the repository-wide search for `ZiRx<`, `recv`, `recvSync`, `recvMem` and `recvMemSync` at implementation time, since the working tree is changing.

| Files | Required change |
| --- | --- |
| `zi/src/ZiRx.hh` | Separate network provisioning from callback-local App accumulation in both connection receive modes. Document the framing-only CRTP allocator hook. Preserve memory-only entry points. |
| `zi/test/ZiRxTest.cc` | Retain existing memory-only tests. Add connection/context tests with distinct allocator identities and real callback lifetime/rearm behavior; current tests do not cover the defective connection receive modes. |
| `zi/example/zimxclient.cc` | Keep RxTCP in ZiCxnInfo and App as the existing framing hook. Verify packet contexts no longer use the App allocator, including split HTTP headers and completion/close. |
| `zi/example/zimxserver.cc` | Keep the same allocator split and parser behavior. Verify completion of a framed request does not overwrite `io.complete()` or the application's transition to sending. |
| `zi/example/zimxudpclient.cc` | Keep RxUDP context provisioning and App framing allocation distinct. Preserve per-datagram source/TOS metadata and the example's receive/rearm behavior; do not impose TCP allocation on this user. |
| `zdb/src/Zdb.cc`, `Zdb.hh` | Keep m_rxAllocator as RxTCP passed to listen/connect and m_frameAllocator as App returned by Cxn_::rxAllocator(). Correct comments if needed; no extra network allocator/accessor or new Cxn queue is required. Verify msgRead/RxBuf receive views still retain original backing and dispatch on existing owners. |
| `zdb/test/ZdbFBTest.cc` and existing replication integration fixtures | Preserve buffer-view tests and add coverage where needed for messages split/coalesced across receive buffers, App accumulation, retained original frames and forwarding. Networking cases belong in itest. |
| `zi/README.md`, relevant example/test docs | Document that ZiRx network buffers come from the connection and that its implementation allocator hook supplies App message storage. |

Ztcp currently receives raw chunks directly into RxTCP buffers and pushes them into ZiRxStream; it is not a ZiRx framing dependent and needs no production change. Current Ztls has a raw-input/incremental receive path and likewise no longer inherits ZiRx. Verify both remain unaffected; do not reintroduce generic ciphertext framing or change TLS allocator roles. Remove a stale ZiRx include only if demonstrated unused. Zquic's packet receive path is also outside this repair.

App framing allocation is legitimate and remains configured in Zdb and the examples. Do not remove m_frameAllocator or convert it into another RxTCP provider. Conversely, do not change ZiIOBufPluginAllocator to accept nonzero-length registered receive allocations merely to accommodate the old framing algorithm.

## Verification

- Assert the allocator identity/type of every buffer installed for network reception: RxTCP for TCP, RxUDP for UDP, never App. Include initial arm, refill, incomplete headers/bodies, trailing data, zero-return/drop and explicit rearm paths.
- Run the same tests with builtin input and fake plugin-style stubs that have no backing until a packet is attached. Assert no pre-receive payload access and no backend-specific branch in ZiRx.
- Deliver an exact one-buffer message and prove Body receives the original backing without an App allocation/copy.
- Split headers and bodies at every relevant boundary, including packets smaller than the header, a message larger than packet capacity and multiple complete messages plus a partial tail in one input. Assert copies/growth use only App storage, buffers retire once and bytes are neither duplicated nor lost.
- Preserve existing parser expectations that Hdr sees a cumulative contiguous prefix. Test bounded unknown-length headers, MaxBufSize failures and synchronous partial-consumption behavior.
- Have Body complete, disconnect and replace/rearm reception. Verify callback-local accumulation cannot outlive its owner, the new callback/context is preserved and retired closure state is not accessed.
- Cover network allocation rejection, off-owner final release and teardown with a partial accumulated message or an application-retained received buffer. App heap failures remain handled by the existing heap mechanism.
- Exercise the UDP example's original datagram metadata and framing contract without adding a new cross-datagram protocol. Test TCP working pairs with builtin and stub-backed input through the existing multiplexer/plugin fixture facilities.
- Run Zdb replication with fragmented/coalesced messages, table/shard dispatch, persistence and onward forwarding. Keep Ztls incremental Rx and Ztcp raw Rx regression tests passing.

## Execution and scope control

Use [REBUILD.md](REBUILD.md) for eventual rebuild/retest: Clang debug, reuse existing builds, batch affected rebuilds, shared eight-job make jobserver and its required subagent workflow. This repair intentionally reopens the ZiRx owner and its direct dependents; rebuild Zi before their tests/examples and before Zdb/Ztls/Zquic/Zhttp consumers. Preserve unrelated frozen lower-module code. Run the applicable dependent, integration and downstream gates and follow the prescribed debugging/cleanup process.

Review the actual diff against [docs/AUDIT.md](../../zfix/000_session_repair/audit.md). Require one network-buffer source, one callback-local framing reference and no replacement of the established application/lifecycle model. No new scheduler, allocator hierarchy, public connection API or protocol implementation is part of this repair.
