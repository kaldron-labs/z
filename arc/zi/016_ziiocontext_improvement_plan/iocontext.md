# ZiIOContext improvement plan

## Implementation status — 2026-11-04

The source migration is implemented in the existing header and its consumers:
ZiMultiplex, ZiRx/ZiTx, examples and tests, TCP/TLS/QUIC, HTTP/FIX, Zdb and MCP.
The old concrete context and callback alias are removed. Named callback heaps,
erased callback storage, native receive flags and packed transmit state remain.
HTTP/FIX producer changes clear only `TxDataDone`. Focused tests cover moves,
last-reference release, receive accumulation, empty datagrams, packed-state
transitions, independent retained ranges and callbacks without backing.

The user subsequently authorized rebuilding. Fresh main, native, BENCH and
BENCH+DEBUG default graphs share one eight-slot jobserver. Whole-graph acceptance
remains pending; the original main graph failed while two required recovery-test
sources were absent. Those sources were restored with explicit authorization,
and the main recovery-test default now passes. A final coherent default refresh
is still required after the current graphs finish.

Fresh context/Zi functional verification passes 54 C++ programs / 28,909 checks
across epoll and io_uring, using rebuilt products and matching providers. The
production TCP examples pass all four cases on each backend after fixing their
callback completion and per-connection notification accounting. Existing repeated
low-level disconnect notifications remain unchanged. Final targeted Zi memory
verification passes 22 programs / 4,329 checks and 24 complete XML reports,
including two authenticated same-product fork children. No invalid accesses,
lost allocations or fatal signals were accepted; reachable allocations remain
reported separately. The independent audit is
`/tmp/uring-context-rebuild-20261104/ZI-CURRENT-MEMORY22-INDEPENDENT-AUDIT/ACCEPTANCE.json`.
Full dependent and performance acceptance is still pending. Sanitizer, Windows, GCC, ARM and
remote-NIC execution remain outside the authorized verification scope.

Current evidence is under `/tmp/uring-context-rebuild-20261104`, including
`ZI-FIRST-CONTEXT-FUNCTIONAL-INDEPENDENT-AUDIT.json`,
`EXAMPLE-GUARD-PRODUCTION-INDEPENDENT-AUDIT.json` and
`context-zi/v4/reconciled-main10-r1/ACCEPTANCE.json`. Results predating this public
layout change are retained as historical evidence and do not validate its ABI.

All 46 final syntax-only translation-unit/profile checks passed without
diagnostics: 22 core/test/example checks and 24 dependent-consumer checks, split
equally between epoll and io_uring. The dependent checks include concrete FIX,
QUIC, Zdb, HTTP and MCP translation units plus a TCP/TLS/HTTP header probe.
The initial MCP probe lacked the configured `zi/test` include path; it passed
after that path was supplied, without source changes. Source inventory found
no obsolete type uses outside retained header includes, and `git diff --check`
passed. Syntax-only results and exact commands are in
`/tmp/iocontext-20261104/syntax/`; they are not lifecycle test results.

## Goal and constraints

Replace `ZiIOContext` with smaller `ZiRxContext` and `ZiTxContext` types in
**the existing `zi/src/ZiIOContext.hh`**, with `ZiRxFn` and `ZiTxFn` aliases.
No new headers or relocation of `ZiTOS`.

The objective is reduced stored state and footprint, not just different names.
Common members are fine where both directions need them. Preserve intentional
`ZmAnyFn` storage: define each concrete callback alias after its context, then
invoke it through `fn.as<...>()`. Preserve packed bits; do not replace them
with booleans. Add no allocations, locks, owner references, or indirect metadata
storage to make the contexts appear smaller.

## Design scope

Use two concrete structs; common members do not require a third public type,
hierarchy, traits, or direction policy. Factor any substantial identical method
logic with small storage-free helpers in the same header, as required by the
repository's DRY guidance. Do not introduce an abstraction solely to share
member declarations or trivial accessors.

A useful split must exclude Tx-only fields from `ZiRxContext`, reassess redundant
result storage, pack control state, and minimize padding. The important Tx
distinction remains data completion versus safe buffer retirement. Storage
reduction must preserve that distinction and the existing buffer ownership model.

## Measured footprint

The initial standalone field-layout probe using Linux x86-64 Clang 21
measured these baseline components and proposed targets. The implementation
now meets both context targets, as measured below.

| Type or member | Bytes |
| --- | ---: |
| Baseline `ZiIOContext` | 88 |
| Connection pointer | 8 |
| `ZmAnyFn` | 16 |
| Buffer reference | 8 |
| `ZiSockAddr` | 32 |
| `ZiTOS` | 2 |
| Proposed Rx layout | 72 |
| Proposed Tx layout | 80 |

The connection pointer, callback, backing reference, and address already total
64 bytes in each direction. Both directions need these common members: consumers
use the physical connection, callbacks own captures, backing survives handoffs,
and UDP requires operation-specific addresses.

The targets save 16 bytes per Rx context and 8 per Tx context: 24 bytes across
the pair, before enclosing-object alignment. Tx savings also apply to saved
contexts in outstanding native operations. Measure `ZiConnection` and
`Zi::URingOp` separately; their padding may absorb savings. Do not promise a
larger reduction without identifying a further removable requirement.

Final syntax-only measurements against saved pre-change headers and current
headers, using Clang 21 on Linux x86-64:

| Type / profile | Before bytes | After bytes | Alignment |
| --- | ---: | ---: | ---: |
| Rx context, epoll and native | 88 | 72 | 8 |
| Tx context, epoll and native | 88 | 80 | 8 |
| `ZiConnection`, epoll | 576 | 512 | 64 |
| `ZiConnection`, native | 1088 | 1024 | 64 |
| `Zi::URingOp_`, native | 400 | 392 | 8 |
| `Zi::URingOp`, native | 424 | 416 | 8 |

The contexts save 24 bytes per pair. Cache-line rounding makes the actual
connection reduction 64 bytes in these configurations; operation-node padding
does not absorb its 8-byte saving. These are configuration-specific measurements,
not portable ABI guarantees. Commands, diagnostics and AST-derived sizes are in
`/tmp/iocontext-20261104/layout/`; all final layout probes exited successfully
without diagnostics. No probe linked or ran against the old libraries.

## Field selection and layout

Use natural alignment: pointer-sized members, address, 32-bit members, then
small metadata. Do not introduce packed structs or unaligned accesses.
Keep exposed data first, with unprefixed, aligned member names, following
`docs/STYLE.md`. Use the repository's enum/flag conventions from `docs/CPP.md`;
the control storage is `uint8_t`, irrespective of the constants' integer type.
Use direct dependencies and the existing header guard; no tail inclusion.

| Member | Rx | Tx |
| --- | --- | --- |
| `cxn`, `fn`, `buf`, `addr`, `tos` | Retain | Retain |
| `length` | Remove; consume available bytes from backing | Retain latest result |
| Native receive `flags` | Retain as `unsigned` | Remove |
| Internal packed control | One byte | One byte |
| `txOffset`, `txRemaining` | Absent | Retain as `unsigned` |
| Separate `disconnect_`, `txRange_` booleans | Absent | Absent |

### Rx context

Keep `cxn`, `fn`, `buf`, `addr`, native receive `flags`, `tos`, and one byte of
internal control bits. Only disconnect state currently needs an internal bit.
Keep that byte separate from native flags; do not assume an unused OS flag bit
across Linux and Windows. It fits the proposed 72-byte layout.
Call this byte `state`; keep `flags` for native receive message flags.

Remove `length`. The callback consumes available input described by
`buf->length`. Currently the backend stores the latest receive count separately
and adds it to `buf->length`; these values differ when input accumulates.
Consequently this is an explicit API change, not an assertion that those values
are always identical. Expose available input, without another stored count of
the latest syscall. Preserve accumulation and buffer replenishment.

Preserve each backend's actual behavior: epoll/IOCP can append to a retained
context buffer, whereas native multishot receive delivers selected buffers and
drops unclaimed context backing after delivery. Cross-delivery framing for
native receive belongs in the existing `ZiRxStream`, not new context storage.
Read available length while holding the buffer, before moving or clearing it.
`connected()` and initialization do not themselves guarantee a populated buffer.

Current `errorRecv()` closes/reports errors without delivering a negative
receive-context result. Remove receive-side `length < 0` branches where this
guarantee applies; check synthetic callers separately. Update UDP examples to
read the datagram size before moving its buffer. Native receive counts remain
in backend locals, connection telemetry, and existing benchmark events.

### Tx context

Keep `cxn`, `fn`, `buf`, `addr`, `length`, `txOffset`, `txRemaining`, `tos`, and
one byte of packed flags. Use compact masks for `TxDataDone`, disconnect, and
retained-range mode. Remove the receive flags word and standalone
`disconnect_`/`txRange_` booleans. Update users of the former high-bit constant.
Do not turn any packed state into separate boolean members.
Keep the byte named `flags`, so producer status accesses remain explicit.

Retain `length`: it carries the error or latest data result, including during
native next-output selection. The loop tests use its positive value to observe
partial writes. Removing these four bytes does not reduce the naturally aligned
candidate below 80 bytes, so replacing that result contract adds migration work
without a size benefit.

Keep both cursor values. A retained range need not end at the backing's
published end, and different contexts can send independent ranges of the same
backing. Neither value is generally derivable from the shared descriptor. Do
not narrow them using the configurable default maximum buffer size. Preserve
`UINT_MAX` as the existing unselected-range sentinel.

## Duplication audit against Zi::IOBuf

`zi/src/ZiIOBuf.hh` declares `size`, `owner`, `data__`, `length`, and `skip`.
`data__` packs the storage pointer with `Jumbo`, `URing`, and `Failed` bits;
reference counting comes from `ZmPolymorph`. Distinguish allocation/descriptor
state from the state of an individual operation using that allocation.

| Context state | Buffer counterpart | Assessment |
| --- | --- | --- |
| Rx `length` | `length` | Available input is already represented; remove the latest-receive-count API as described above |
| Tx `txOffset` | `skip` | Duplicates the ordinary exclusive-buffer cursor, but not retained-range progress |
| Tx `txRemaining` | `length` | Duplicates ordinary remaining bytes after selection, but not a retained subrange's remaining bytes |
| Tx `length` result | `length`, `Failed` | Neither is the last socket result; retain |
| `cxn` | `owner` | Different identities and lifetimes; retain |
| `buf` reference | Buffer's own reference count | The reference identifies and retains this operation's backing; not duplicate storage |
| `fn` | None | No callback in the base buffer |
| `addr`, `tos`, Rx message flags | None | No equivalent metadata in the base buffer |
| Disconnect, range mode, `TxDataDone` | Storage/status bits in `data__` | Different meanings and ownership; keep context-local packed bits |

### Cursor duplication is conditional

For ordinary output, `txSelect()` copies `buf->skip` and `buf->length`, then
`txAdvance()` advances both representations. This is real duplication on that
path. It does not make either context member removable from the general Tx
contract: `txRange()` accepts a backing-relative offset and a length independent
of the descriptor's published span.

`testIndependentTransmitRanges` in `zi/test/ZiIOContextTest.cc` demonstrates
the requirement: two contexts select offset 7, length 7 on the same backing.
After the first advances three bytes, its cursor is (10, 4), the second remains
(7, 7), and the buffer descriptor is unchanged. Neither the buffer's `skip`
nor its `length` can supply both operations' progress. A range may end before
the published end, so remaining length cannot be derived from offset alone.

Do not replace the local cursors with buffer mutations, allocate slice
descriptors merely to relocate those cursors, or create extra context variants.
Reading the buffer cursor for ordinary sends could avoid duplicate updates,
but would still require both stored cursor members for retained ranges and add
mode-dependent access. It offers no context-size reduction; leave that separate
runtime tradeoff out of this footprint change.

Range mode itself is independent state. An explicitly retained range can start
with exactly the same offset/length as the buffer's full span while still
requiring an unchanged descriptor. Neither cursor equality nor reference count
proves permission to mutate it; kernel and application holds affect the count.

### Results and ownership are not interchangeable

After an exclusive send succeeds in full, `buf->length` is zero while the
context's `length` reports the final transfer count. On failure, the buffer can
still contain unsent bytes while the context reports `-1`. With retained ranges,
the descriptor's length does not change at all. Native next-output callbacks
also receive the preceding result with no buffer installed. Retain Tx result
state independently of the backing.

`IOBuf::Failed` is set by output-building operations such as `ensure()` and
`append()` on size overflow or inability to satisfy growth, and is cleared by
`clear()`. It does not report socket failure. Using it for send results would
conflate construction with transport and couple independent sends of shared
backing. Likewise `URing` denotes storage provenance, not completion or safe
retirement of a particular kernel operation.

`ZiRx` sets `buf->owner` to its implementation object, and `ZiTxBufOps` uses it
to recover the producer. That object need not be the physical `ZiConnection`.
Callbacks also use `io.cxn` when `io.buf` is absent. Keep the connection pointer;
do not repurpose `owner` or make the context depend on a particular subclass.

The UDP echo example's `Packet` subclass does carry address/TOS, copied into
the Tx context by `sending()`. This is a queued-packet metadata handoff, not a
base-`IOBuf` guarantee. The general context must also support ordinary backing
without that subclass. Adding those fields to every buffer would relocate and
potentially multiply storage rather than remove it.

This audit supports removing Rx result storage under the revised contract and
packing existing control bits. It does not justify further field removal from
Tx or a smaller size target by reusing buffer state with different semantics.

## Methods and packed-state transitions

Retain `init`, `complete`, `disconnect`, `initialized`, `completed`, and the Tx
range helpers with direction-specific behavior. Remove duplicate private
`init_()`: its only current call is `recv_()`, and it initializes identically
to public `init(fn)` with an empty buffer. Call that method directly and remove
the friendship if no remaining access requires it.

Preserve initialization overloads where used; the outgoing address/TOS overload
belongs to Tx. Keep intentional erased callback assignment and initialization.
Do not add callback-enforcement machinery.

Packing requires precise masks rather than indiscriminate flag resets:

- Default construction leaves `fn` and `buf` empty, clears control bits, and
  gives Tx the unselected-range sentinel. Do not add a separate initialized,
  completed, or buffer-present bit: the existing members already encode these.
- `init()` establishes fresh state and clears the applicable control bits;
  Rx also clears native message flags. Preserve the existing metadata contract:
  reset TOS, retain `cxn`, and leave `addr` alone unless the UDP initializer
  supplies it. Tx resets `length` to zero and range selection to `UINT_MAX`.
- Tx `operator()` resets range selection and clears range mode, preserving
  data-reported and disconnect status through callback invocation.
- `complete()` clears callback/backing, resets Tx range selection, and clears
  range mode, preserving the other status that currently survives completion.
  It does not reset Tx
  result, address/TOS, Rx native flags, or the connection pointer.
- `disconnect()` completes the context and sets its disconnect bit.
- HTTP/FIX currently assign `io.flags = 0` when changing producers. Replace
  those assignments with clearing `TxDataDone` only; the current field has no
  other Tx flag. Preserve range mode and a pending disconnect, particularly
  where FIX calls `txRange()` immediately before resetting the old flags.
- `txRange()` sets range mode and the supplied cursor without clearing other
  control bits. `txSelect()` and `txAdvance()` preserve control state.
- Preserve ordinary memberwise move semantics. `ZmAnyFn` and the buffer
  reference transfer ownership; scalar metadata is copied. A moved-from
  context's empty callback makes it completed, without requiring all its
  scalar fields to become zero. Native selection already resets its source
  explicitly before installing the next callback.

Correct the callback-return documentation: in `while (!context())`, `true`
ends immediate callback processing; `complete()` separately disarms the context.
In `send_(fn)`, the submitted callback's return instead decides whether to pump
sending. Preserve the behavior of both call sites.

## Migration

1. Recheck the working tree and applicable module guidance. Inventory uses in
   source, examples, tests, integration, utilities, benchmarks, and interop.
   Preserve unrelated changes.
2. Define both concrete types and callback aliases in `ZiIOContext.hh`, keeping
   `ZiTOS` there. Remove the old concrete type and alias. The retained header
   contains the implementation and is not a compatibility shim.
3. Use `connected(ZiRxContext &)`, `recv(ZiRxFn)`, and `recv_(ZiRxFn)`;
   use `send(ZiTxFn)` and `send_(ZiTxFn)` for Tx. Preserve owner-shard
   assertions, asynchronous dispatch, and cache-line alignment. Remove Rx
   result stores and migrate packed-state operations. Make the saved
   `URingOp_::context` a `ZiTxContext`; keep the existing operation structure.
4. Migrate `ZiRx`, `ZiTx`, all four `zimx` examples, TCP/TLS/QUIC, HTTP/FIX, Zdb,
   and every discovered dependent. Review saved parent callbacks and their
   `as<...>()` casts. Add no compatibility aliases or forwarding headers.
5. Update tests and active documentation, including `docs/IO.md` and the Tx
   buffer reference in `zquic/GUIDELINES.md`; preserve historical archives.
   Keep existing test/header filenames where appropriate. Search for obsolete
   type uses, direct control-boolean accesses, Rx result accesses, and whole-word
   Tx flag resets. Preserve named `ZmFn` heap identification for both aliases.

## Lifecycle requirements and verification

Preserve backend-specific Rx accumulation/replenishment, original backing
transfers, empty UDP datagrams, receive flags, and address/TOS. Receive errors
remain a backend and connection-lifecycle responsibility.

Preserve partial sends, independent retained ranges, exclusive-buffer
advancement, and callback reentry. With io_uring, selecting subsequent output
remains independent of retiring earlier backing. Move the full Tx state into
the outstanding operation and invoke its retirement callback only after kernel
holds retire. Preserve `TxDataDone`, cancellation, and disconnect ordering
across epoll, io_uring, and IOCP.

Adapt the existing context, Rx, Tx, buffer, and loop tests. Verify Rx
accumulation/framing after removing `length`, packed-state preservation across
completion and callback replacement, independent Tx ranges, delayed retirement, and
move/last-reference release. Keep the partial-write assertion using Tx `length`.
The existing context move tests mix UDP output with `MSG_PEEK`; separate Rx
native-flag preservation from Tx packed-status preservation instead of carrying
that artificial combination into the split types.
Retain coverage proving independent ranges leave the backing descriptor intact;
verify transport failure does not overwrite the buffer's construction status
or another operation's result. Exercise callbacks without a selected buffer so
connection/result state cannot accidentally become dependent on `buf`.
Add focused tests only where the changed contract lacks existing coverage.

Record final sizes and alignments for both contexts, the connection, and the
native operation. The 72-byte Rx and 80-byte Tx targets are measured x86-64
candidates, not portable ABI guarantees. Investigate regressions rather than
accepting a type-only split.

Follow `docs/BUILD.md`: rebuild enabled dependents with top-level `make -j8`,
build each test directory's default target before `make test`, and configure
variants through `z.config`. Clean-rebuild from the top level when changing build
type and for release verification; do not mix differently configured libraries.
Run affected suites and TCP/UDP smoke coverage; exercise epoll and io_uring and
verify Windows where available. Require warning-free builds; use clang address
and leak sanitizers and valgrind memcheck with leak checking, using `libtool exec`
for source-tree programs under valgrind. Report unavailable coverage. New tests
follow the existing ZuTest/TAP conventions and belong in `test` or `itest`
according to their actual dependencies; this change does not relocate suites.

Acceptance requires smaller actual contexts, no new headers or heap state,
intentional type erasure and packed flags preserved, and passing lifecycle
verification. Justify any change to the proposed field set using actual
consumers and measured layout.
