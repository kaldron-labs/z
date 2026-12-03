# Zquic packet transmission through ZiTx

Status: combined implementation plan for the Zquic Tx migration and the ZiRx repair appended below. No implementation or rebuild is implied by this document.

## Combined execution order

Implement both repairs before running dependent tests. Focused owner-level regression tests may run while each repair is developed; defer dependent, working-pair, integration, QIR and downstream testing until both implementations are in place. Then use [REBUILD.md](REBUILD.md) for batched rebuilding and the applicable verification gates, rebuilding Zi before Zquic and other consumers, and libraries before their dependent targets. Both repairs and all their verification requirements remain in scope.

## Objective and scope

Replace Zquic's private completed-datagram queue and completion pump with the existing `ZiTx` mechanism. Preserve QUIC framing, encryption, pacing, congestion control, loss recovery, retransmission references and endpoint-generation ownership above that boundary.

The resulting Tx path is:

```text
application -> retained plaintext stream/control buffers
            -> QUIC packetization and packet protection
            -> TxUDP packet buffer
            -> endpoint ZiTx queue -> ZiMultiplex
```

Keep RxUDP receive processing unchanged. Packet storage remains selected through the mx allocator factory; Zquic must not add plugin-presence checks or require builtin backing. Packet encryption writes directly into allocator-provided writable storage, preserving headroom/tailroom. No ciphertext staging or payload copy is introduced.

Zi remains a frozen dependency for the Zquic Tx migration, except for the separately scoped ZiRx repair appended below. Use current `ZiTx`, its exposed intrusive queue, `sending(io)` and `sent(buf, ok)` hooks, and current ZiConnection dispatch/context APIs. Do not extend generic Zi lifecycle or admission APIs.

## Existing implementation and reasons to change

`zquic/src/Zquic_.hh` currently defines EndpointTxData/EndpointTxQueue and separately allocates a queue node holding each packet reference, address and ECN mark. EndpointCxn owns both that queue and its own active-send fields and completion callbacks.

The advertised EndpointTxQueueLimit is not enforced: enqueueTx_ increments a backpressure counter when the threshold is reached and still appends the packet. Replace this with actual bounded admission. Reuse ZiTx's intrusive packet queue and lifetime/completion machinery instead of maintaining a second implementation.

The migration does not make QUIC and TLS identical. QUIC protects independent UDP packets, can gather several streams into one packet and retains plaintext ranges for recovery. TLS protects a record which may occupy several TCP output buffers.

## Packet metadata and allocator roles

Introduce a Tx-only packet node derived from `ZiTxBuf`, carrying destination `ZiSockAddr` and `EcnMark::T`. Keep data members exposed at the top of the struct and use the existing buffer constructor contract. The node's queue links and IOBuf metadata are intrinsic to the packet object; no separately allocated EndpointTxData wrapper is required.

Change pktTxAllocator to request `TxUDP` storage with this node type. Preserve requested geometry, heap identity, alignment, count, registered backing and allocator-provided skip. Keep RxUDP packet nodes and plaintext stream/CRYPTO allocation types separate; do not enlarge every plaintext/Rx object merely to add Tx destination metadata.

Initialize address/ECN before admission and leave them immutable while queued. `ZiTx::send` uses IOBuf::owner for its implementation pointer; audit existing uses of that field and transfer it to EndpointCxn only at final endpoint admission. Cross-shard submission can retain its current endpoint owner until that handoff. Do not add a packet reference back to the endpoint or link; existing owner-drain and physical-connection lifetime rules remain responsible for callback safety.

No assumption of `IOBufBuiltin` is permitted at the packet boundary. Verify both ordinary builtin packets and stub-backed packets with nonzero headroom/tailroom. The generic Zi allocator continues to construct the configured packet metadata type.

## Endpoint ZiTx integration

Make EndpointCxn use `ZiTx<EndpointCxn<...>>`, with ordinary queue ownership on mx Tx. Bind each prepared packet to the exact physical EndpointCxn selected by the existing endpoint/generation checks. Qualify ZiConnection::send and ZiTx::send where their names otherwise conflict.

Implement the existing hooks:

- `sending(ZiTxContext &io)` installs the selected packet's destination address and ECN/TOS in the context for every packet, including after queue advancement. Do not inherit the previous packet's address or mark.
- `sent(buf, true)` records one completed datagram and its full byte count through the existing endpoint diagnostics. No QUIC ACK, recovery retirement or stream completion is inferred from local socket completion.
- `sent(buf, false)` reports the existing endpoint I/O failure without attributing it to a replacement endpoint. Preserve the existing physical socket error/teardown policy. Queue-cap rejection is handled explicitly before admission, so it is distinguishable from an I/O failure.
- `maxQueueLen()` exposes the endpoint's bounded packet capacity. Retain 4096 as the initial named endpoint limit, now counting all ZiTx queued buffers including the active head. Document this unit rather than retaining the old unenforced pending-only threshold.

Remove EndpointTxData, EndpointTxQueue, TxNode allocations and the old enqueue/dequeue and sendPkt_0/sendPkt_1/scheduleTx_ machinery once all users are migrated. Remove duplicate m_txBuf/m_txAddr/m_txECN/m_txActive/m_sendDone state that ZiTx and ZiTxContext now own. Derive diagnostics from the real queue/context rather than retaining shadow state.

## Admission, priority and queue limits

Admission executes on mx Tx after the current closing/generation checks. Reject a packet when the queue has reached its configured total capacity; increment backpressure/drop diagnostics, release that submission's reference and return failure on direct calls. Count submitted bytes only after admission succeeds. ZiTx's own queue bound remains a final common enforcement point; do not create an unbounded overflow queue or block an I/O shard.

Preserve the distinction between direct and asynchronously posted submissions. An off-owner call may acknowledge posting before final admission; a later rejection is a local packet drop recorded on the original endpoint. Keep QUIC's existing recovery ownership and rejection handling; do not invent synchronous return values from asynchronous dispatch, a retry subscription or a policy that closes every QUIC connection sharing a UDP endpoint on queue pressure. Inspect protected-packet accounting at each caller so a direct rejection unwinds its existing packet record and asynchronous rejection follows the existing local-loss/recovery behavior without leaking retained data.

Preserve the current priority semantics. Retry/control callers can request priority, and the existing code places a new priority packet ahead of other pending packets, while the active packet remains untouched.

For a nonempty ZiTx queue, the active packet is its head. After the same capacity check, insert a priority packet immediately after that head using the public intrusive-list iterator insertion facility. Successive priority packets consequently retain the current pending-priority order. Never unshift ahead of the active head: ZiTx's completion callback removes the head as the completed packet. For an empty queue, submit through ordinary ZiTx so its context is installed normally. Ordinary packets use ZiTx's normal FIFO send path.

Keep priority insertion in one endpoint admission helper, with all queue access on mx Tx. Do not duplicate ZiTx's completion loop, manipulate private list links or create another pending packet queue. Verify that admission cannot interleave with completion on the same owner and that no packet enters two intrusive queues simultaneously.

## Completion, scheduler servicing and teardown

Use the normal ZiTxContext send result and retained offset handling. EAGAIN retains the same packet and metadata; no packet is re-encrypted to retry socket output. UDP backends must report the entire datagram or an error. A positive short result violates that backend contract; it does not require a ZiTx repair or a second datagram writer. Establish the all-or-error contract in tests, and attribute any injected positive-short completion to a broken backend.

The old endpoint pump posts a scheduler continuation for each queued successor. ZiTx normally advances its FIFO through the common I/O completion path. This is a deliberate servicing change, not an assertion that ZiTx preserves the old per-packet scheduling hop. Keep QUIC pacing and producer scheduling above the completed-packet queue. Verify another scheduled Tx task and other endpoints continue to make progress under a continuously writable, full queue. Assess the maximum bounded drain turn and latency under the configured queue limit using the existing profiling workflow. Do not add per-packet scheduling allocations or new Zi scheduling APIs merely to reproduce the old implementation; document an observed fairness failure before proposing any further change.

Closing first prevents new endpoint submissions, then drains/cancels owner work and retires active context/backing through existing ZiConnection cleanup. Clean queued references only after no active callback can reference their queue head. Retain kernel-held backing until kernel retirement, even if application data completion or endpoint replacement has occurred. No extra lifetime counter is added.

On rebind, queued packets stay with the old EndpointCxn; do not send them through a new endpoint just because m_cxn changed. A late completion updates only its original endpoint's accounting and cannot resume a retired generation. Preserve the existing Rx-then-Tx asynchronous teardown and once-only endpoint notifications.

For telemetry, retain the meaning of pending versus queued: pending denotes an installed active send, while queued excludes that active head. Derive these values from the owner queue/context and report zero safely after retirement. Do not assume queue count minus one is valid when no active context is installed.

## Implementation sequence and inventory

1. **Verify contracts and add focused regression coverage.** Inspect current ZiTx/ZiConnection UDP completion and retained-backing cleanup. Extend the endpoint fixtures before removing their existing synthetic completion tests. Record the working source baseline; do not modify Zi to prepare the migration.
2. **Atomically migrate packet metadata, allocation and endpoint queueing.**
   - `zquic/src/ZquicBuf.hh`: add the intrinsic Tx packet node, select it in pktTxAllocator and preserve separate Rx/plaintext roles.
   - `zquic/src/Zquic_.hh`: integrate EndpointCxn with ZiTx; implement metadata/completion hooks, bounded/priority admission, diagnostics and lifecycle cleanup; remove obsolete queue nodes and pump state.
   - `zquic/src/Zquic.hh`, `ZquicLink.hh`, `ZquicSrvLink.hh`: update affected packet allocation/submission types and inspect direct/asynchronous failure accounting, including priority Retry output. Preserve packet protection and protocol scheduling.
   - `zquic/GUIDELINES.md`, `zquic/README.md`: document the intrinsic TxUDP packet node, ZiTx queue, actual capacity, priority ordering and completion/ownership contract.
3. **Complete isolated and working-pair verification.**
   - `zquic/test/ZquicSockTest.cc`: migrate existing real-endpoint synthetic I/O fixtures to exercise ZiTx hooks and actual queue behavior. Preserve unrelated socket/coexistence tests and diagnostics.
   - `zquic/test/ZquicBufTest.cc`, if present, or the existing allocator test target: assert packet node roles and builtin/stub geometry. Add a dedicated self-test only if existing targets cannot cover the behavior.
   - `zquic/test/Makefile.am`: register any required new isolated target.
   - Existing `zquic/itest` pair fixtures: cover sustained packet output, queue pressure, loss/recovery, endpoint rebind and stop. Inspect current targets before choosing the exact integration file; do not move networking fixtures into `test` or duplicate existing working-pair infrastructure.
   - Relevant test/integration READMEs: document reproducible entry points and cleanup.

The Zquic Tx migration requires no Zi, Ztcp, Ztls or zpicotls production changes. The appended ZiRx repair separately authorizes its narrow Zi changes and corollary dependent repairs. Keep unrelated working-tree edits intact.

## Verification gates

- Queue multiple datagrams with different addresses/ECN marks; verify every send uses its own metadata and completes exactly once. Cover direct and posted submission.
- Hold an active datagram, enqueue FIFO and priority followers, and verify the active head is unchanged and pending order matches the previous implementation. Exercise wrap/repeated priority and queue-limit rejection.
- Fill the endpoint to its configured total limit. Prove bounded retained packet count, no extra wrapper allocation, correct drop/backpressure/submission accounting and proper release of the rejected buffer.
- Exercise socket readiness, EAGAIN and send failure using the existing endpoint fixtures. Verify original backing and metadata survive until completion/retirement, with no duplicate UDP datagram or protocol-producer wake caused merely by socket progress.
- Verify close/rebind/restart with active/queued output, stale posted sends and late completion. Check exactly-once buffer release and no packet migration to a replacement physical endpoint.
- Use builtin and stub-backed packet providers with nonzero headroom/tailroom, preserving the original encrypted packet bytes and allocator identity through the queue.
- Run a working QUIC pair and the existing QIR interoperability stage. Cover stream retransmission/recovery and control priority without changing their plaintext retention model.
- Verify mixed scheduled work and multiple endpoints under sustained output; record the servicing change and profiling evidence rather than assuming fairness from a green functional test.

## Rebuild and retest

Adopt [REBUILD.md](REBUILD.md) for execution: Clang debug, reuse and batch existing builds, use its required subagents and a shared eight-job make jobserver, and rebuild libraries before their dependent targets. Preserve frozen completed lower phases, except for the narrow ZiRx repair and its direct dependents explicitly reopened below. Defer dependent testing until both repairs are in place, then follow REBUILD.md's Zquic, Zhttp/QIR and downstream verification, debugging and cleanup requirements. This plan adds the queue/metadata/fairness checks above to those gates and does not claim they have run.

Completion means completed QUIC packets use the common ZiTx queue and lifetime machinery, priority and endpoint isolation remain correct, the configured queue bound is enforced, and the private wrapper queue/completion pump has been removed without changes to QUIC cryptography or recovery.


---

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
| `zdb/src/Zdb.cc`, `Zdb.hh` | Keep m_rxAllocator as RxTCP passed to listen/connect and m_frameAllocator as App returned by Cxn_::rxAllocator(). Correct comments if needed; no extra network allocator/accessor or new Cxn queue is required. Verify msgRead/RxFrame receive views still retain original backing and dispatch on existing owners. |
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

Use [REBUILD.md](REBUILD.md) for eventual rebuild/retest: Clang debug, reuse existing builds, batch affected rebuilds, shared eight-job make jobserver and its required subagent workflow. This repair intentionally reopens the ZiRx owner and its direct dependents; rebuild Zi before their tests/examples and before Zdb/Ztls/Zquic/Zhttp consumers. Preserve unrelated frozen lower-module code. After both this ZiRx repair and the Zquic Tx migration above are implemented, run the applicable dependent, integration, QIR and downstream gates and follow the prescribed debugging/cleanup process. Do not run dependent testing between the two repairs.

Review the actual diff against [docs/AUDIT.md](../../zfix/000_session_repair/audit.md). Require one network-buffer source, one callback-local framing reference and no replacement of the established application/lifecycle model. No new scheduler, allocator hierarchy, public connection API or protocol implementation is part of this repair.
