# Zfix implementation plan

Prepared 2026-10-26 from [zfix.md](zfix.md). This document prescribes the
implementation sequence; `zfix.md` records the design rationale, source
references and stable decisions Q001–Q018. Apply those decisions throughout.
No Zfix implementation stage is complete yet. The separate Zpb missing-field
correction is complete and must not be reopened as part of this work.

## Execution rules

Implement the stages below in order. Complete each stage's acceptance gate
before treating it as a dependency for subsequent stages. Maintain a checklist
of completed deliverables and recorded test results in the module documentation.
Resolve ordinary API details from the cited precedents and repository guidelines;
append any genuinely unresolved design question to `zfix.md` without renumbering
Q001–Q018. Do not silently change a resolved decision during implementation.

Read [GUIDELINES.md](GUIDELINES.md) and [TESTING.md](TESTING.md) before editing
code. Use GNU C++2b, `.hh`/`.cc`, Z metadata and containers, CRTP/ADL/SFINAE,
identified heaps, owner-shard callbacks and the prescribed header/indentation
conventions. Use ZuTest/ZuTestUtil for repository-owned TAP tests. Build with
`make -j8`; rebuild library dependencies before dependents and build `all`
before invoking a directory's `make test` target.

Use the FIX specifications and `zfix.md` for session behavior and hook
responsibilities. Use ZfJSON,
ZfURI, ZfTOML/ZfTreeLoad, Zfb and Zpb for adapter implementation patterns.
Use **Zfb** for missing-field assignment semantics. Use Zrest for typed API
shape, Ztcp/Ztls for connections, and ZmPQTx/ZmPQRx for sequence queues.
Do not add a parallel metadata engine, mixed-shard locks or runtime schema
customization machinery.

## 1. Establish module boundaries and contracts

Deliver `zfix/src`, `test`, `util`, `example`, `itest`, `interop` and `bench`
with their build registration and role-specific documentation. Add populated
targets in dependency order as later stages supply their contents.

| Library / files | Required responsibility |
| --- | --- |
| `libZfixFmt`: `ZfixFmtLib.hh/.cc` | Codec exports/version, independent of the session library. |
| `ZfixFmt.hh/.cc` | FIX facet, properties, handler dispatch, scalar conversion and scoped tag indexes. |
| `ZfixFrame.hh/.cc` | Standalone header/trailer types, envelope parser and writer. |
| `libZfix`: `ZfixLib.hh/.cc` | Session library exports/version and codec/transport linkage. |
| `ZfixMsgs.hh/.cc` | Seven built-in session messages using the common codec. |
| `Zfix.hh/.cc`, `ZfixHooks.hh` | Typed catalogs, context, send/reply interfaces and application hooks. |
| `ZfixSession.hh/.cc` | Session identity, transitions, recovery, sequencing and timers. |
| `ZfixClient.hh`, `ZfixServer.hh` | Thin CRTP initiator/acceptor endpoints over shared session machinery. |

Keep `libZfixFmt` dependent only on the foundation through `zf`. Put pooled
buffer and Ztcp/Ztls integration in `libZfix`; standalone codec input views
and output sinks must not require a networking hub or session engine.
Use the prefix/namespace `Zfix`, lower-layer namespace `Zfix::Fmt`, and
`Zfix_Fmt(T *)` ADL dispatch. Factor shared non-template work into `.cc` files.

Write the following contracts before implementing the state machine:

- An event/guard/action transition table for each managed mode, including
  sequence effects, timer effects, emitted messages and callbacks.
- A hook table specifying arguments, ownership, lifetime, ordering, refusal,
  failure and asynchronous continuation behavior.
- A limits table with named defaults, hub overrides and enforcement scope
  (message, session or hub). Standalone codec callers use the same defaults
  or supply limits directly.
- A conformance matrix pinning FIX specification editions and mapping each
  session mode to transition tests. Keep application dictionaries explicit.

**Gate:** build/install the library skeleton and compile standalone codec and
session consumers. Compile minimal scalar, alternate-facet, nested-group,
union and typed-catalog declarations. No session dependency may enter the
standalone codec consumer.

## 2. Implement FIX metadata and typed conversion

Declare `ZuStructFacet(FIX)` and `ZuFieldProp::FIX`. Implement `FIX::ID<N>`
for scalar tags and group counts, `FIX::Len<N>` for paired binary lengths,
and field-specific number/time formatting. Reuse generic properties,
property detectors, field accessors and standard filters. Provide compile-time
facet configuration through `Zfix_Config(Facet *)` and custom scalar dispatch
through `Zfix_StringFmt(T *)`.

Implement `Handler<O, Facet>` construction, placement `new_`, `alloc`, `load`,
`update` and static `save<Filter>`, with checked parse/error results. Select
facets at the facade and dispatch UDTs through the established `AsObject`
(default), `AsArray`, `AsUnion` and `AsString` patterns and field type codes.
Use object allocation/identified heaps as existing handlers do; do not invent
an allocator parameter or a parallel runtime schema system.

Implement the following semantics:

1. Flatten object components into the containing tag scope. Require IDs on
   wire-bearing fields, not on flattened component containers. Reject ID
   collisions within an effective scope, including collisions after flattening.
2. Encode array UDTs as a derived count followed by entries. Infer the receive
   delimiter from the first recognized group field and use its recurrence to
   start the next entry. Use facet order on output and ensure
   every entry emits its first field consistently. Do not require `FIX::Delim`.
3. Enforce group count and nesting boundaries. Explicit zero counts clear
   destination vectors; saving an empty vector emits count zero even when
   optional. Keep absence information for requiredness and diagnostics.
4. Resolve unions through explicit application/catalog discrimination and
   bounded retained parse views. Do not guess alternatives by trial decoding.
   Reject unresolved saves unless an explicit handler supplies a valid wire
   representation. Do not introduce a FIX union wrapper.
5. Use ordinary value conversion for `tag=<SOH>`: the value is `""`, not
   absence or a special reset command. For missing fields, supply constructor
   arguments in `Ctor` order and assign defaults to every selected writable
   `Init`, `Load` or `Upd` field, following Zfb. `Upd` selects mutable and
   primary-key fields. Leave unselected/read-only fields untouched. Validate
   required presence separately from assignment.
6. Permit partial destination modification on failure. Report the failure and
   clean up resources; never dispatch failed decoding as a successful message.
   Do not implement rollback, snapshots or transactional object staging.

Build one static `ZmLHash<..., ZmLHashStatic<...>>` from each scoped schema's
integer tag metadata and map received tags to field-indexed positions. Do not
rebuild lookup maps per message or linearly scan field IDs on the hot path.
Use bounded spans and compact offsets, with scratch storage sized from metadata.

Use `ZuBox`, `ZuFixed`, `ZuDecimal`, enum/flags properties and the built-in
`ZuDateTimeScan::FIX` / `ZuDateTimeFmt::FIXDeflt` / `FIX<NDP, Null>` facilities.
Implement FIX booleans, single characters and MultipleValue formatting as
format policies. Do not encode primitive arrays as arbitrary repeated tags.
Reject known malformed values, overflow, trailing garbage and recognized
duplicates in a scope. Skip unknown tags without semantic validation; reject
ordering only when it violates the protocol.

**Gate:** golden-wire and negative fixtures cover constructor/setter/filter
paths, missing defaults on reused objects, explicit empty values, zero/nested
groups, scoped duplicate IDs, union resolution and input lifetime, high private
tag IDs, precision overrides, legal alternate ordering and configured bounds.
Include compile-fail schema tests. No Zfb/Zpb changes are part of this gate.

## 3. Implement framing, binary fields and complete-frame output

Implement one incremental envelope parser returning incomplete, complete with
consumed length, or error. Enforce leading `8`, `9`, `35` and checksum tag `10`
at the BodyLength-derived boundary. Compute BodyLength and checksum over the
specified original bytes; never search binary data for a trailer marker.
Handle fragmented and coalesced messages with bounded arithmetic and retention.

Use the same length-aware field scanner for body, header and discriminator
inspection. Treat a length/data pair as metadata over one byte value; derive
length on output and consume exactly that many bytes on input, including SOH,
NUL and `=`. Keep known pair metadata available even when a field is not loaded.
Do not infer unknown binary-pair semantics or claim to recover boundaries
without sufficient metadata.

Provide separate body and complete-message APIs. Managed sessions own header
values; standalone callers and raw session managers provide typed headers.
The framer always computes BodyLength and CheckSum. Prevent body tags from
overriding envelope fields.

Write directly to destination storage with envelope headroom or measured
sizes. Compare these approaches for digit-width changes and copies before
choosing. In transport integration, hold pooled frame buffers until encoding
and admission succeed, then publish in order; a live auto-flushing Tx stream
must not expose an unfinished frame. Surface sink errors and explicit flush
failures. Do not claim atomic delivery after publication to TCP.

**Gate:** test every byte split of representative frames, concatenated frames,
binary delimiters, corrupt lengths/checksums, truncation, size limits and
output failure before publication. Fuzz framing and schema-aware decoding with
retention/allocation bounds. Round trips alone do not satisfy this gate.

## 4. Implement control messages and the session engine

Declare the built-in Logon, Heartbeat, TestRequest, ResendRequest, Reject,
SequenceReset and Logout with the field sets recorded in `zfix.md`. Keep
TestReqID opaque and echo it exactly. BusinessMessageReject and other business
messages remain application declarations.

Configure declared version independently from `raw`, `4`, `4.4A` and `T1.1`.
Use version only for header population/matching, including FIXT BeginString
and application-version fields where applicable.
Use mode for session behavior, including the alternate synchronization rules.
Do not select business schemas or gate tags from BeginString. In raw mode,
delegate control traffic, sequence values, recovery and admission to the
external manager while retaining conversion/framing and byte transport.

Implement session identity independently of connection lifetime, check
Sender/Target orientation and admit the initial Logon through application
callbacks. Reject duplicate active attachment by default. Implement explicit
connection/logon/established/logout/closing states, independent receive-gap and
outbound-replay state, heartbeat/test timers, timeouts and failure reporting.

Integrate **ZmPQTx and ZmPQRx** from `ZmPQueue.hh`. Use their queue, gap,
archive/retrieval and scheduling facilities rather than parallel sequence
containers. Bound read-ahead and replay work. Replay original content and
sequence with OrigSendingTime, PossDup, current SendingTime and recomputed
framing. Preserve independent new-send and replay progress. Handle overlapping
gaps, stale gap fills, open-ended resend ranges and unavailable history with
protocol-valid gap fills.

Implement the hooks `enqueue`, `dequeue`, `load`, `reload`, `unload`, `sent`,
`ackd`, `reject`, `stateChange`, `reset` and `session`. Provide owner-shard
operations for restoring received/processed and outbound
loaded/sent/acknowledged progress, recovery ranges and pending resend state.
Support selective restoration that distinguishes omitted members from supplied
values, with consistent session/epoch state restored before activity resumes.
Applications own storage, retention, commit policy and archive availability. Do not add a database dependency or mandatory persistence barrier.

**Gate:** run the transition table against fake clock, transport and application
hooks. Assert state, sequence progress, output, callbacks and timer effects for
each transition and error exit. Vary declared versions independently of mode;
test raw bypass separately. Test retained, archived, retrieved and unavailable
replay data and opaque heartbeat IDs. Do not infer acknowledgement from an
arbitrary numeric-looking peer TestReqID or socket send completion.

## 5. Enforce transmission assignment, recovery and reset ordering

Keep application queue identity separate from wire MsgSeqNum. Follow this send
sequence for managed sessions:

1. Accept or refuse business work under application policy and limits. Queue
   accepted work without reserving a FIX sequence number.
2. On Tx, select work in transmission order, accounting for intervening control
   traffic and session readiness. Perform fallible body conversion before
   committing the wire association where possible.
3. Assign from the shared new-message sequence space and call `load` with the
   specific business-message identity, sequence and session/epoch context.
   A refused load must not advance committed progress or create a wire gap.
4. Complete the application's association before publishing the frame. If its
   mapping belongs to another shard, use a continuation and resume on Tx;
   do not block Tx or mutate the other owner's state directly. Later new
   messages must not overtake an already committed sequence.
5. Build the header from the current Tx-owned session snapshot, complete the
   frame and publish it. Preserve the assigned number through partial writes
   and retransmission. Retain/unload accepted unsent messages through the
   specified hooks; never silently drop their sequence association.
6. Deliver sequence-keyed reject notifications with sufficient reference
   context for the application to reject the corresponding business request.
   Route association and reject notifications consistently to its owner.

Apply gap-fill/reset-specific header rules separately from ordinary new
control-message allocation. Keep recovery/control traffic operational while
regular application transmission is paused.

On same-ID reconnect without a reset flag, restore the existing session and
complete required resend/recovery in both directions before resuming regular
traffic with the continuing sequence numbers. Do not reset on disconnect or
local calendar boundaries by default.

For the standard reset path, establish a drain boundary, finish admitted
old-epoch traffic and recovery, then disconnect and reconnect with reset.
Also support coordinated reset while connected after draining both directions.
Hold or refuse subsequent submissions during draining; unsequenced queued work
may be retained for the new epoch by application policy. Emptying the local Tx
queue alone does not prove both directions are drained. Guard delayed work
against stale connections/epochs.

Let applications supply schedules, trading calendars and counterparty reset
policy through hooks. Check sequence limits, notify with configurable control
headroom, and stop new application sends before exhaustion. Never silently wrap.
The exchange review in `zfix.md` informs these mechanisms; complete venue
adapters and venue certification are not first-release deliverables.

**Gate:** test interleaved application/control traffic, delayed and refused
loads, immediate sequence-keyed rejects, partial writes, retained pre-reconnect
submissions, recovery in both directions, both drain/reset paths, stale
continuations, sequence reuse across epochs and limit exhaustion. Verify that
reset does not silently discard unresolved recovery or invent business results.

## 6. Integrate client/server transports and lifecycle

Compose Ztcp initiator and acceptor links, then Ztls. Reuse the same codec and
session implementation in both roles. Delegate ports/listeners to Ztcp and
certificates, peer verification and mTLS to Ztls. Expose outbound Logon preparation
and inbound admission/authentication callbacks; permit no FIX-layer auth.

Enforce ownership throughout:

| Owner | State and work |
| --- | --- |
| Rx | Framing/views, all ZmPQRx state, session transitions, receive/liveness timers and typed dispatch. |
| Tx | All ZmPQTx state, sequence assignment, encoding, send/replay/archive operations and send-idle/throttle timers. |
| Application owner | Correlation, business policy and optional storage; communicate through ordered hooks/continuations. |

Use thin `rxInvoke`/`txInvoke` dispatchers and trailing-underscore owner-shard
implementations. Transfer fixed snapshots and retained handles; do not read
another shard's live state or capture large variable data directly. Do not
freeze wire sequence/header values at business submission.

Retain borrowed receive backing once in the enclosing context/token. Standalone
codec callers retain their own input/parse storage. Off-shard submissions must
own their data through Tx consumption. Apply hub limits to posted ingress,
frames, groups, incomplete input, read-ahead, queued output and replay batches;
reserve bounded administrative capacity and retain transport pool tuning.

Use ZmEngine lifecycle and owner-shard timers. Stop ingress/reconnect/timers,
drain Rx then Tx and outstanding hook continuations, and release owners only
after dependent work is drained or cancelled. Keep raw owner back-pointers
where the transport precedent uses them. Test failed startup cleanup and restart
without imposing rollback. Add protocol/queue counters and bounded opt-in wire
traces with authentication redaction.

**Gate:** loopback TCP/TLS tests cover multiple sessions/listeners, optional
auth admission/refusal, duplicate attachment, reconnect/failover, delayed
storage recovery, overload, partial sends and stop with pending work. Restore
sequence state from an application-owned test store across restart. Use the
ports specified by `TESTING.md`; assert no stale callbacks or unintended
within-epoch sequence reuse.

## 7. Deliver the typed application API and examples

Implement compile-time catalogs carrying object type, facet, MsgType and
optional secondary discriminator/response declarations. Reject ambiguous
registrations at compile time. Expose typed send, receive and reply on both
client and server; connection establishment is the distinction between roles.

Carry session/epoch, sequence, replay/duplicate and version context to the
application. Keep local admission, local send completion, session progress and
business completion distinct. Retain explicit borrowed/owning lifetime contracts
following Zrest. Optional call/completion conveniences must be driven by
application hooks, not a library-owned pending-call registry, correlation
scheme, single-response rule or automatic reconnect completion policy.

Provide small examples for request/reply, repeating groups, unsolicited events
and sequence-keyed rejection. Demonstrate application-owned correlation,
multi-response completion, recovery hooks and optional authentication.

**Gate:** test typed dispatch and lifetime/admission errors. Test immediate,
reordered and multiple replies, duplicate/unknown business keys and replay
under the example's explicit policy. No library path may manufacture a new
business request solely because a FIX message is replayed.

## 8. Deliver independent interoperability and load tools

Build `zfix` and `zfixd` in `util` and QuickFIX/C++ fixture applications
`quickfix` and `quickfixd` in `interop`. Keep utility support independently
usable by examples, integration tests and benchmarks. Pin QuickFIX's version
and dictionaries; it is a fixture dependency only. Share workload definitions,
not wire parsers or session implementations.

Implement NewOrderSingle/ExecutionReport workloads with explicit order and
execution IDs, acknowledgement/fill progression, counts and terminal outcomes.
Provide named optional cancel/replace and group-heavy scenarios. Expose warmup,
count/duration, target rate/saturation, in-flight limit, session count, message
shape and seed. Add readiness synchronization, bounded deadlines, shutdown and
machine-readable result collection.

Run correctness scenarios and benchmarks for every pairing:

| Initiator | Acceptor |
| --- | --- |
| `zfix` | `zfixd` |
| `zfix` | `quickfixd` |
| `quickfix` | `zfixd` |
| `quickfix` | `quickfixd` |

Default all four to declared FIX 4.4, managed mode `4`, **TCP+TLS**, and the
canonical 4.4 dictionary. Supply explicit custom-tag/group fixture dictionaries
where needed. Keep other versions/modes and plain TCP selectable separately;
test raw mode with an external manager, not a canonical managed-session peer.

Test logon/logout, heartbeat/test timeout, reconnect, decimal/time/binary data,
nested/zero groups, gaps/resends, duplicates, gap fills, original timestamps,
reset and restart recovery. Use a deterministic fault fixture for fragmentation
and corruption. Require Zfix receivers to skip unknown tags; record QuickFIX's
own directional expectations without globally disabling validation.

**Gate:** all four pairings pass valid order/execution scenarios; both mixed
roles pass protocol interoperability. Record exact configurations, sanitized
transcripts, versions, dictionaries and negative-test expectations. Run installed
consumer tests. A skipped independent peer is not a passing gate.

## 9. Benchmark, verify portability and complete delivery

Benchmark the four pairings with identical workloads and comparable validation,
logging and application-selected archive policies. Record necessary peer
differences. Support separate local processes and configurable remote hosts.
Measure offered/admitted/completed orders, reports, wire throughput, in-flight
work, errors, unfinished orders and timeouts.

Report order-to-ack and order-to-terminal latency p50/p95/p99/p99.9/max using a
client-local monotonic clock. Include intended-submit scheduling delay for
paced runs, CPU/RSS, allocations/copies, retained bytes, code size and codec
latency. Cover scalar, group-heavy, binary, fragmentation, replay and overload
workloads. Disable per-message tracing for timing runs; retain separate
diagnostic runs. Publish reproducible metadata and derive performance budgets
from measurements rather than asserting unmeasured throughput.

Run current GCC and Clang builds and the prescribed clean configured release
build. Exercise Linux x64/ARM and Windows MSYS2/MinGW where available; identify
untested platforms explicitly. Run Clang ASan/LSan and Valgrind checks through
`libtool exec` where applicable. Run Valgrind outside the sandbox with full
system/network access. Record tool/environment limitations rather than reporting
blocked checks as passes.

Finish installed headers/libraries, configure/Makefile registration, dependency
documentation and the `test`, `itest`, `interop`, `bench`, `util` and `example`
README files. Document default limits, hooks, ownership, failure behavior,
recovery/reset operation and all test/benchmark entry points.

**Final gate:** all prior gates have recorded evidence; the independent
interop matrix and benchmark report are reproducible; memory checks pass;
platform gaps are disclosed; standalone conversion and client/server examples
build against installed artifacts. Keep application-owned durability, auth,
business correlation and replay availability outside the library's policy.
