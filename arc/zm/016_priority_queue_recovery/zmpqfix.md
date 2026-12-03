# ZmPQueue repair and recovery refactor plan

## Objective and scope

Implement the findings recorded in `zfix/STATUS.md` under “ZmPQueue pressure
audit”. Keep demonstrated queue fixes, repair false idle notifications, and
remove shared recovery APIs whose work belongs in the Zfix adapter. This plan
does not authorize unrelated networking, receive-budget, persistence-backend or
wire-protocol changes. `zi` must remain unchanged.

Use the repository's owner-shard model, existing Z containers/heaps, GNU C++2b
and `docs/GUIDELINES.md`. No compatibility forwarders, fake payloads, new locks or
per-message recovery flags. The repair and Zfix migration gate is complete;
recorded checkpoints below preserve its evidence. Current stages 7–8 and the
Stage9 compiler, installed, fresh-measurement and published-package checks also
pass. Final evidence and scope are recorded in `zfix_plan.md`.

**Current user scope:** further builds, tests and installed-consumer work are
confined to `zfix`. Reuse existing dependency artifacts; do not rebuild, retest
or install other modules. This supersedes broader build/retest instructions in
this document and repository guidelines. Dependency-order builds and protocol
regressions recorded below were completed before this correction; they are
historical evidence, not jobs to repeat. Preserve required dependency ABI and
instrumentation settings and report them with each Zfix result. An optimized
module using debug/ASan dependencies is not an uninstrumented framework release.
The user subsequently restricted delivery/validation to **Linux x64**. ARM and
Windows are out of scope, not unfinished gates; no cross-platform work is due.

### Engineering rules for implementation

Apply `docs/GUIDELINES.md` within the user's scope above. Use its repair procedure for every changed
line: identify the observed failure or required recovery invariant and its owner,
then make the smallest demonstrated repair. A flag, hypothetical failure or green
test does not justify expanding scope. Inspect declarations and callers across
`src`, `test`, `util`, `itest`, `example`, `bench` and `interop` where present;
change only affected implementations and their direct dependents.

- Keep ordering, storage and dequeue mechanics in the existing framework. The
  Zfix adapter below adds only recovery metadata and application gap policy; it
  must not duplicate skip-list insertion, clipping, gap traversal or processing.
- Use CRTP, compile-time dispatch, SFINAE/`ZuIfT` and side-effect-safe defaults.
  No concepts/`requires`, new virtual dispatch, anonymous `.cc` namespaces,
  blanket lambda captures or pure forwarding wrappers to base methods. Hoist
  unchanged inherited operations with `using` where needed, and hide inherited
  operations that would violate the adapter's metadata contract.
- Preserve existing Z allocation IDs, intrusive nodes, pooled I/O buffers and
  tuning. The new adapter is a member value, not a separately allocated object
  or allocator base. Add no containers, owner references, atomics or locks to
  represent recovery metadata; use scalar/span sentinels rather than additional
  “has state” booleans. Allocation failures remain with `ZmHeapFail`.
- All new mutable recovery state belongs to Rx; Tx state stays on Tx. Existing
  generic queue lock policies remain intact, but a lock never authorizes access
  from the wrong shard. Off-shard calls use existing thin dispatchers and fixed
  snapshots/handles. Use raw owner back-pointers and explicit drain, not added
  `ZmRef` captures, to extend callback lifetime.
- Match nearby layout: hard tabs, tab stop 8, logical indent 2 and source lines
  at most 98 columns. Names are camelCase and at most 28 bytes; internal types
  and owner-only operations use trailing underscores. Classes keep private
  `m_` data at the bottom; structs keep public data first without `m_`. Preserve
  member alignment with concise local aliases. Include direct dependencies;
  retain existing header modelines, license/guards and dependency direction.
- Preserve unrelated tests, diagnostics, standard streams and useful commented
  diagnostic probes. Do not rename existing files merely to repair a style flag.
  New files must follow the module/directory naming conventions.

## Intended shared API after the repairs

| Component | Decision |
| --- | --- |
| `ZmPQueue::shift(key)` | Keep the actual-node-end boundary check. |
| `ZmPQTx::start()` / `start(key)` | Revert unsupported post-stop failure-flag changes; preserve ordered stop completion; assess idle notifications separately. |
| `ZmPQRx::stalled()` | Retain the generic empty-queue gap-detection bug fix; remove only the added forced-recovery parameter. |
| `ZmPQueue::extendTail()` | Remove after migrating callers. |
| `ZmPQRx::rxRestore()` | Remove after migrating Zfix restoration. |
| `ZmPQRx::recoverGap()` | Remove; no public forced-stall replacement. |
| `ZmPQRx::rxGap()` | Remove when the refactor below eliminates its only production caller. |
| `ZmPQTx::txRestore()` | Narrow to stopped, empty-queue, independent send/ack restoration. |
| `ZmPQTx::txGap()` | Remove; the resend request and existing completion callbacks supply the range/progress. |
| `ZmPQueue::rewindTail()` | Remove. Queue cancellation leaves a sequence gap; assigned numbers are not made reusable. |

## 1. Preserve and strengthen the demonstrated fixes

Keep `shift_<true>(key)` checking the candidate node's exclusive end before
unlinking it. Leave a node crossing the boundary intact; do not clip it. A
preceding gap does not permit removal beyond the bound. Keep the unbounded
specialization free of a runtime bound comparison.

Remove the changes that unconditionally schedule SendFailed/ResendFailed work
regardless of the prior Running flag and explicitly reinstate Sending/Resending
in those branches. Preserve the original retry decisions when extracting the
common start implementation. Repeated start calls must not create duplicate jobs.

The earlier regression cleared the low-level queue flags inline inside a send/
resend callback and then returned false. That allowed failure bookkeeping to set
an active flag after the fixture had already treated stop as complete. It did not
model the required asynchronous stop/drain contract and does not justify changing
generic restart behavior.

The required sequence is: callback requests stop and returns false; the sender
records failure and its retry cursor; the queued stop completion drains work and
clears Running/Sending/Resending; only then may queued start execute. With the
original start logic, cleared active flags allow the ordinary tail/gap checks to
schedule remaining work. Audit experiments for both start overloads pass for
send and resend under this ordering, without the proposed failure-flag changes.
Distinguish quiescing an owner from declaring its stop complete. If a production
adapter violates this ordering, establish that failure in its actual owner/drain
path and repair the owning component; do not broaden the shared queue contract
to accommodate the inline-stop fixture.

Retain the generic Rx gap-detection **bug fix**: remove the `count_()==0` early
return in `ZmPQRx::stalled()`. An empty payload-node queue can still contain a
logical sequence gap. For example, from head=tail=5, receiving an existing
zero-length heartbeat at key 10 advances tail to 10 without retaining a node.
`gap()` correctly returns `[5,10)`, but the old node-count check suppresses its
notification and, under Fill policy, its retry scheduling. Let `gap()` determine
whether a missing range exists.

This is a plain bug fix to pre-existing generic behavior, independent of FIX,
restoration APIs or the adapter refactor. Do not revert it when deleting
`rxRestore()`, `recoverGap()` or the forced `stalled()` parameter. An ordinary
FIX Heartbeat consumes one sequence number and is not this zero-length item.
Add a standalone `ZmPQRxTest` regression using only existing receive operations;
it must pass with the fix and fail when the node-count early return is restored.

Promote the audit controls into normal regression tests: boundary before a node,
boundary inside a node, boundary exactly at its end, gaps between nodes, and both
start overloads after a failed send/resend followed by queued stop completion.
Replace the inline-stop test with that owner-ordered fixture. Use `txReset(1)`
to initialize it; it must not depend on the restore API. Also cover retry while
still Running, without stop, preserving the existing failure-retry contract.

## 2. Correct start-time idle notifications

In both `ZmPQTx::start` overloads, distinguish “no new job scheduled” from “the
phase is idle”. Calculate notification decisions while holding the existing lock,
then invoke callbacks after unlocking, as today.

Factor their common flag, scheduling and idle decisions into one private
compile-time helper, for example `start_<FromKey>(key)`. Only the keyed
specialization assigns send/ack cursors; the no-argument entry preserves them.
Keep both existing public entry points, with no runtime discriminator or new
allocation. This removes the duplicated blocks in the affected code rather than
maintaining two independently patched scheduling algorithms. Do not refactor
unrelated send/archive/replay paths.

After the current scheduling and failure-flag updates, capture:

```cpp
sendIdle = !scheduleSend && !(m_flags & Sending);
resendIdle = !scheduleResend && !(m_flags & Resending) && !m_gap.length();
```

Assign these local results on every path before use; do not default-initialize
them merely to overwrite them inside the guard.

Call `scheduleSend()` when selected; otherwise call `idleSend()` only when
`sendIdle` is true. Apply the corresponding rule to resend. An already scheduled
phase receives neither another schedule notification nor a false idle notice.
Preserve the existing completion paths that issue idle notifications when actual
work finishes; do not add a new global “in-flight callback” model.

Add tests for both start overloads with already scheduled send work, already
scheduled replay work, genuine idle, failed work, and repeated starts. Verify
callback counts as well as eventual message delivery. A callback-driven stop
request must complete through the owner continuation after failure bookkeeping;
start is ordered behind that completion. Test a scheduling callback that observes
the active flags. Keep this lifecycle test separate from the idle-notification
reproducer; the latter is not evidence for changing post-stop failure flags.

After this fix, remove the `txGap().length()` workaround from
`Zfix::SeqTx::idleResend()`. Remove the getter's snapshot caller as described in
section 4.2, then delete the shared getter. Run deferred-retrieval/writability tests
to establish that an unrelated start no longer clears replay intent.

## 3. Fully specified Rx restoration and gap-policy refactor

### 3.1 Chosen design

Use the existing `ZmPQRxGapObserve<>` policy for `Zfix::SeqRx`. The generic receiver
continues ordering/dequeuing real messages and reporting changes in missing
ranges. Zfix owns recovery advertisement and retry timers on its existing Rx
owner. The generic Fill policy remains available and unchanged for other users.

Do not copy the audit's zero-length heartbeat experiment into the FIX data path:
`RxInput::length()` and the sequence unit-test item both always return one. Do not
change that accessor, add a marker discriminator, allocate a dummy message, or
scan/reinsert retained history to restore metadata. The generic heartbeat path
proves that `extendTail()` duplicates a capability; it is not a drop-in FIX item.

Instead, keep the restored receive watermark in a small Zfix-only queue adapter.
Keep the last advertised/saved request span in `SeqRx`. Neither state belongs in
shared `ZmPQueue` internals.

### 3.2 Queue adapter

Add `template <typename Queue> class SeqRxQueue_` in `ZfixSeq.hh`. It publicly
inherits `Queue` and preserves the same Node, Fn, Key, Span, allocator, overlap
and ownership types. It adds one private `Key m_received`, initialized to zero.
Zero is its initial watermark sentinel. It adds no separate allocation and does
not change the real queue's node operations. Keep this dependent type at namespace
scope; do not nest template-independent declarations in `SeqRx`.

Implement these metadata operations:

1. `reset(key)`: call `Queue::reset(key)` and set `m_received=key`.
2. `restore_(received)`: assign the already validated exclusive restored
   watermark. Only `SeqRx::restore_()` calls this, while held and empty.
3. `tail() const`: read `Queue::tail()` once and return the larger of that value
   and `m_received` using the existing Key comparison conventions.
4. `gap() const`: first obtain `Queue::gap()`. Return it when nonempty. Otherwise
   let `begin=Queue::tail()` and return `[begin,m_received)` when
   `begin<m_received`; return an empty span otherwise.

The inherited physical tail remains the end of data actually seen by the queue;
its head and tail still advance through the original operations. The adapter's
extra tail represents knowledge of missing restored input, not a payload node.
`Queue::tail()` is at least its head, including after a forward skip, so advancing
past the watermark naturally removes the additional gap. No per-node length
branch, additional queue traversal or watermark update is needed on insertion.

Keep `m_received` encapsulated; `SeqRx` must use the adapter's narrow operations,
not access its `m_` member through friendship. Hide inherited `skip()` with an
access-changing `using`: its physical-tail semantics do not retire a restored
logical range. Zfix uses `advance_()` for an explicit forward skip. Preserve
inherited ordering operations used by `ZmPQRx`; do not add forwarding wrappers
for them. The adapter remains private state of `SeqRx`, not another public
application configuration surface.

Bind the generic receiver to this concrete adapter, not to the original Queue:

```cpp
using RxQueue = SeqRxQueue_<Queue>;
using Base = ZmPQRx<SeqRx<Impl, Queue>, RxQueue, ZmPQRxGapObserve<>>;
```

Update the inheritance declaration consistently. Store `RxQueue m_queue` and
return `RxQueue *` from `rxQueue()`, so the base sees the adapter's gap. Preserve
all node types and the existing public `SeqRx<Impl, Queue>` template interface.

### 3.3 Request state and snapshots

Add `Span m_requested{}` to `SeqRx`. It is the last application-visible request
range, or the saved range supplied by restoration before the next advertisement.
The base's private cached gap remains an Observe notification cache only.

The first `queue.gap()` is the receive-recovery authority. No second outstanding
receive gap or protocol requirement for inspecting a private cached request is
introduced. The saved/application-visible span below is notification metadata;
it cannot select another repair range or justify retaining `rxGap()`.

Keep `expected_()` as `m_queue.head()` and use the adapter's `tail()` and `gap()`
for `received_()` and `gap_()`. Implement `requested_()` as the intersection of
`m_requested` with the current first gap. Return empty when either span is empty.
Keep the stored request unmodified by this read-only snapshot operation.

Preserve the existing concrete contract: restoring received=10, processed=5,
saved gap=[7,9) reports exactly that requested range while held. It does not claim
that a request has been sent on a new connection. On resume, advertise the actual
first gap [5,10), with [7,9) passed as the previous range to `requestRx_`.

### 3.4 `SeqRx::restore_()` transaction

Use the existing owner/state preconditions and validate recovery-record values
before mutation. Check untrusted record bounds at this restoration boundary;
do not add the same validation to ordinary queue operations or every message:

- Require held and no retained nodes. Zero retained bytes is the corresponding
  internal accounting invariant; use the established assertion policy for a
  violation rather than treating corrupt internal state as another bad record.
  Old posted work is drained or invalidated under the existing owner/ticket
  contract. Do not add a second activity counter or a container scan to prove
  this caller responsibility.
- `processed!=0`, `processed<=received`, and `received-1<=sequenceLimit`.
- Compute saved-gap end with `Queue::endOf`. A nonempty saved gap lies entirely
  within `[processed,received)`. An empty gap must have its canonical zero key.

On failure, return false without changing cursors, requests, timers or tickets.
Use `ZuAssert` for compile-time constraints and the guideline's `ZmAssert_`,
`ZmAssert` or `ZiAssert` forms according to severity and layer. Assertions must
not replace required record validation or add release-path revalidation of
invariants already established by types/ownership. Do not add exception handling
or `noexcept` contracts to this refactor.
On success:

1. Invalidate any posted dequeue ticket and clear `m_scheduled`.
2. Call existing `Base::rxReset(processed)`, then `Base::startQueuing()`.
3. Set the adapter watermark to received and set `m_requested` to the saved gap.
4. Cancel/invalidate the Zfix retry timer through `cancelReRequest()`.
5. Leave `m_held=true`, retained count/bytes zero, and issue no application hook.

The Observe policy does not call retry-timer hooks from `rxReset`; Zfix performs
the cancellation explicitly. Restore does not install a base cached gap or need
`extendTail()`.

### 3.5 Hold, reset, forward skip and resume

`hold_()` retains nodes, watermark and `m_requested`; it starts base queueing,
invalidates posted dequeue work and cancels/invalidate retries as today.

`reset_(next)` keeps its existing drain/sequence checks. Reset the adapter through
`Base::rxReset(next)`, clear `m_requested`, invalidate dequeue and retry tickets,
and restore base queueing when held. The adapter reset clears the old watermark.
An unresolved restored logical range still prevents negotiated reset until it is
processed or explicitly advanced past, matching the existing reset contract.

`advance_(next)` keeps its existing validation, prefix-byte release and
`m_queue.head(next)` behavior. Cancel/invalidate retries and schedule the existing
dequeue continuation when not held. Preserve later real nodes. Snapshots clip
the request against the new first gap; no private base cursor rewrite occurs.

Implement `resume_()` in this order:

1. While still held, if the real node count is zero, invalidate an old dequeue
   ticket and call existing `Base::dequeue()` to clear a stranded Dequeuing flag.
   The Zfix Observe callback must suppress application hooks while held.
2. Clear held, call `Base::stopQueuing(expected_())`, and schedule retained real
   work through the existing deduplicating `scheduleDequeue()` hook.
3. Reconcile the current first gap. With no gap, clear `m_requested` and cancel
   retries. When resuming a held receiver, advertise a nonempty current gap once
   using `requestRx_(previous,current)`, even when it equals the saved range.
   Do the same on an already-running resume only if no retry is armed.
4. Repeated resume with the same gap and an armed retry must neither emit another
   request nor create another timer. Dequeue scheduling remains deduplicated.

Do not consume retained nodes synchronously to refresh the base's cached gap.
Posting hooks retain their existing asynchronous, non-inline contract.

### 3.6 Observe notifications and retry ownership

Replace base Fill retry use with the following Zfix-only behavior:

- `request(prev,now)` from Observe ignores notifications while held. Otherwise
  reconcile `now` against `m_requested`; do not depend on `prev` being the saved
  application request. An actual range change cancels the old retry, updates
  `m_requested` before calling `requestRx_(old,now)`, and arms one retry afterward.
- An unchanged range with a live timer produces no duplicate notification. If it
  has no timer, rearm it without inventing a wire request, except for the explicit
  resume advertisement described above.
- An empty actual gap clears the request and cancels retries. The generic base
  does not emit an empty-gap callback. At successful empty completion, use the
  physical-empty and logical-tail equality checks below to clear that metadata
  without another gap query.
- `process(Msg *)` releases byte accounting and calls the existing process hook.
  Unless held, clear `m_requested` and cancel retry only when the physical
  queue is empty and `expected_()==received_()`. Do not query the gap here.
  A restored trailing gap does not meet that equality; generic `stalled()` owns
  the actual gap query and Observe notification after successful processing.
  This preserves one query per ordered input/final successful drain, rather
  than re-querying the same gap from `process`.
- `drain_(ticket)` retains its current stale-ticket checks. Compare expected
  before and after `Base::dequeue()`. If no progress occurred, reconcile the
  current gap, including when the base suppressed an unchanged Observe event.
  Successful nonempty processing follows the existing asynchronous drain chain.
  Do not add a full gap scan after every successfully processed queued message.
- Keep `idleDequeue()` harmless. It must not introduce another processing loop.

`retry_(ticket)` no longer calls `Base::reRequest()`:

1. Reject a stale ticket, a held receiver or a non-armed retry without effects.
2. Retire the current arm through the existing cancellation/invalidation path.
3. Recompute the actual first gap. If empty, clear the request and finish. If it
   differs from `m_requested`, issue a normal range-change notification rather
   than retransmitting the obsolete range.
4. Otherwise call `impl()->reRequestRx_(current)` and arm the next retry once.

For every external request hook, capture the retry generation after cancellation,
update request state before the hook, then recheck generation, held state,
`m_requested`, and whether another arm exists before arming. A hook may hold,
reset, advance, restore or reenter scheduling. Those operations must invalidate
the captured generation. Never overwrite an arm created by a nested callback.
The timer firing path recomputes the actual gap before any retry, so it cannot
retransmit a range merely because it was cached before progress.

Keep scheduler deadlines absolute on the existing clock, with one existing
`ZmScheduler::Timer` member per timeout. Sequence tickets suppress stale work
while the owner remains alive; they do not make dangling callbacks safe. Owner
teardown must prevent new ingress/retry work, call scheduler `del`, post a drain
continuation on the timer's Rx owner, then complete the existing Rx-to-Tx teardown
before releasing the link. Do not block an I/O owner or add a parallel teardown
protocol. Add a deterministic held-callback test proving destruction cannot
precede that drain. Clearing a flag or changing a generation is not sufficient.

Retain the existing distinction between `requestRx_` and `reRequestRx_`:
`ZfixRx::requestGap` uses the latter to force a retry past Logon-gap suppression.
Do not globally turn resume advertisements into forced retries.

### 3.7 Remove the shared Rx additions

After the new adapter passes its tests, delete `rxRestore()`, `recoverGap()` and
`rxGap()` from `ZmPQRx`; remove the `force` parameter and conditional from
`stalled()`. Leave normal cached-gap deduplication and empty-queue gap detection.
Delete `extendTail()` from `ZmPQueue` after updating its tests and all callers.
Test generic logical-tail behavior with the existing zero-length heartbeat path.
Remove no other generic Fill/Observe/Ignore policy behavior.

### 3.8 Footprint, complexity and lifetime checks

Account for the added state explicitly: one Key in `SeqRxQueue_` and one Span in
`SeqRx`, plus any measured alignment padding. The request span represents the
application-visible/saved request; the base's gap is its notification cache.
These are distinct invariants. Do not add another validity flag or copy of either
value, and remove obsolete recovery members/call paths after migration.

Restoration must allocate no nodes or buffers, copy no payload, traverse no
retained nodes, and add no owner-reference operations. A normal real-message
enqueue/dequeue keeps the original allocator, node layout and queue algorithm.
The gap adapter may perform one existing `Queue::gap()` traversal at a gap-query
site and constant scalar work afterward; it must not perform a second traversal
or materialize spans in a temporary container. Cache invariant scalar reads
within the operation where appropriate, without retaining stale queue state.

Keep one-message dequeue continuations and existing configured batches. Reconcile
at the event boundaries specified above; do not loop until application callbacks
stop changing state, scan for garbage collection, or process an unbounded queue
on a mixed-workload I/O owner. Use the current sequence fixtures to count gap
queries and posts for contiguous traffic, large read-ahead and restored gaps.
Compare object/node sizes and allocation counts before/after. Use a focused
existing workload to investigate any extra scans, posts or allocations before
accepting the refactor; this is not a new benchmark subsystem.

## 4. Narrow Tx restore without losing independent progress

Replace the current ordered-only overload with:

```cpp
bool txRestore(Key send, Key ackd);
```

Keep the existing SFINAE participation for ordered senders. Require stopped,
empty queue and `ackd<=send`. The caller must already have drained scheduled work.
Failure is mutation-free. On success set send=send, ack=archive=ackd, clear the
resend gap and clear flags. Do not reset/repopulate the queue or emit callbacks.
Keep these checks in the cold restore entry point; do not add validation branches
to ordinary send/ack operations. Preserve generic locking and its policy type;
the locks do not relieve a sharded caller of Tx ownership or prior task drain.

Change `Zfix::SeqTx::restore_()` to pass `(published,ackd)`. Its existing empty
queue and scalar validation remains; its subsequent `m_queue.reset(loaded)`
establishes the physical loaded boundary. Saved replay remains in Zfix's existing
`m_pending`, not in another generic restore parameter. Preserve retrieval of
associated-but-unpublished work and keep all three Zfix progress values distinct.

Rewrite the generic restore test to restore before adding retained history and
future work. Reject restoration with retained nodes rather than testing an
unused retention-preserving contract. Test publication ahead of acknowledgment,
normal subsequent archival/replay, rejection while running, invalid cursor order
and mutation-free rejection. Keep single-cursor `txReset(key)` unchanged.

### 4.1 Remove assignment rewind and application-policy inference

Canceling queued business messages does not release their assigned sequence
numbers for reuse. Delete `rewindTail()` and the `SeqTx::cancelTail_()` behavior
that decrements `m_next`. Existing queue deletion/abort semantics deliberately
leave the logical range and its gaps intact. Use them without resetting or
reconstructing the queue, disturbing earlier history or reducing assignment
progress within the continuing epoch.

For example, after assigning 101 and 102, the exclusive assigned boundary remains
103 even if the application cancels both queued messages. The sender handles
the missing range through its existing retrieval/gap callbacks. If the application
chooses to skip it, a gap fill covers that range; another message does not acquire
101 or 102 merely because their queue nodes were removed.

The reason content is missing is an application concern. Do not add canceled
assignment sets, tombstones, cancellation-versus-unavailable-history categories,
new persistence records or another approval callback. The application owns its
business cancellation, history and gap-fill decisions through the established
callback contract. Zfix supplies sequencing and GapFill encoding/transmission
mechanisms. Do not infer a different policy from an absent node or from whether
the missing sequence had previously reached transport admission.

Remove the automatic reverse unwind that exists to recycle unpublished sequence
assignments. Update the affected `lastUnsent_`, `unwind_`, `unloadTx_`, completion
notifications and coordinator calls as necessary; preserve any independently
needed pre-assignment load rejection and asynchronous callback drain. In
particular, `ZfixCtl::pump()` must not automatically unwind assigned business
work on reconnect merely because `next_()!=published_()`. Reconnection itself
does not decide that the application has canceled its queued work.

Replace `SeqTx::sendGap_()`'s blanket refusal of missing unpublished content with
the existing retrieval/gap callback flow. Do not require a cancellation reason
inside the sequencer before the application can choose gap filling. Retain
ordinary handling of pending retrieval, callback refusal and invalid records.
Advance send progress only after the corresponding message or gap fill is
accepted; do not treat a gap fill as peer acknowledgment or silently renumber
another body. Keep normal session startup/Logon ordering; this repair does not
authorize sending recovery frames before Logon to accommodate old cursor logic.

Release removed payload's local queue/byte charge once, while leaving its
assigned range intact. Revisit the Zfix restore invariant that currently equates
`loaded>published` with nonzero queued payload bytes: a missing assigned range
can exist without retained payload. Validate actual independent cursor and byte
bounds, without classifying why payload is absent. Only an explicit agreed
session reset/epoch transition may reset sequence numbering; queue cancellation
is not such a transition.

### 4.2 Remove Tx gap introspection

Delete `ZmPQTx::txGap()` after migrating its two Zfix uses: the false-idle
workaround and `SeqTx::replayRange_()`. Rx already uses the current first
`queue.gap()` after the refactor; delete its shared `rxGap()` getter as specified
above. Neither getter is a FIX requirement.

On Tx, keep the meaning of the queues distinct: the peer requests replay of its
first receive gap. That requested interval is already known from the resend
command. The sender's local history queue may contain the entire interval, so
its own `queue.gap()` may be empty. Do not substitute a local missing-history
query for the peer's resend request, and do not infer another protocol gap from
batching the request.

Preserve replay snapshots using the operation metadata and existing callbacks:

1. When `feedReplay()` submits a bounded chunk to `Base::resend(chunk)`, retain
   that chunk's uncompleted interval in the existing Zfix operation context.
   Reuse suitable existing storage; otherwise add one fixed-size Span beside
   `m_pending`, not a container or per-message field. `m_pending` continues to
   describe chunks not yet submitted. This is one replay operation's batching
   state, not a collection of independent receive gaps.
2. Advance the active interval only after successful `resend_(msg, more)` or
   `resendGap_(span, more)` completion, by the actual accepted message/range.
   Refusal or deferred retrieval leaves the uncompleted part intact. If a gap
   succeeds before a message refuses, preserve that partial progress.
3. On a genuine `idleResend()` completion, clear the active interval, complete
   the current phase and feed the next pending chunk. The corrected start logic
   must not send this notification merely because replay was already scheduled.
4. Build `replayRange_()` from the active uncompleted interval plus pending work,
   using the same covering-range semantics as its current snapshot. No base
   private-state read is needed. Restore saved replay through the existing Zfix
   pending-operation path; do not reintroduce a generic gap-restore parameter.

Keep the existing owner tickets, failure/drain behavior and bounded replay
turns. Add no locks, allocations or callbacks to support inspection. Distinguish
an operation's active phase from its remaining interval only where the existing
completion contract requires it; do not add redundant validity flags.

### 4.3 Bound missing new-send scans and preserve Logon-first startup

Execution exposed an existing generic constraint: `ZmPQTx::send()` scans missing
keys until a retained/retrieved node or the queue tail. Previously Zfix refused a
missing unpublished assignment before that scan. Allowing ordinary gap filling
therefore makes an empty restored range potentially unbounded in one Tx turn;
a pending lookup found midway through that scan also cannot stop it immediately.
The demonstrated repair belongs in Zfix, with no additional generic queue API.

Add a Zfix-only dependent `SeqTxQueue_<Queue>` member value deriving the original
queue and bind `ZmPQTx` to it. Keep the same real nodes, allocator and all inherited
storage operations. One fixed Key holds a transient exclusive send bound; its
zero sentinel means unrestricted. `tail()` returns the smaller of the physical
tail and a live bound. Set the bound to at most `published + replayBatch` for each
`Base::send()` invocation, clear it afterward, and leave the physical tail,
assignment boundary and real nodes unchanged. Establish arithmetic bounds from
the existing sequence limit. Do not introduce payload markers or reimplement
lookup/dequeue logic. If accepted work remains after the bounded invocation,
post the existing deduplicated send continuation. Deferred/refused work retains
the generic retry cursor and resumes only through the established continuation.

New-send and replay can encounter disjoint unavailable history while independently
paused. Give new-send lookup continuation metadata one fixed unavailable Span,
separate from the existing replay unavailable prefix. Route lookup result caching,
completion and successful gap retirement by the existing operation kind. Add no
per-message flag, collection or cancellation category. These spans record lookup
progress only; they never determine why a body is absent or override application
retrieval/gap policy.

Retaining assigned unpublished work also means reconnect cannot wait to fill its
older range before Logon. Assign the new Logon at the unchanged next sequence and
admit it before normal catch-up/replay. Use the retained `TxOutput`'s existing
connection and original SendingTime to recognize that admission when the normal
send cursor later catches up; do not transmit the same Logon twice. Old
non-replayable connection controls use the existing GapFill mechanism. Retained
business keeps its original sequence and application association. Do not add a
Logon node flag, rewind a cursor, infer peer acknowledgement or emit recovery
frames before successful Logon admission. A refused/deferred Logon keeps the
existing publication barrier closed.

An immediate peer ResendRequest after this high Logon can precede restored
history completion. The contiguous `published_()` cursor still points at that
older work, so rejecting the request solely against this cursor loses a valid
recovery request. With FIX4.4A, the equivalent Logon replay action is rejected
by the coordinator and becomes an output fault. Preserve that accepted recovery
intent without replaying an unpublished body or broadening the bound to every
assigned sequence.

Add one Tx-owned exclusive actual-admission Key to `SeqTx`, initialized to one
and restored to the contiguous published cursor. This is distinct from next
assignment, contiguous new-send progress and acknowledgement. Ordinary successful
message/GapFill publication raises it monotonically. A protected owner-only
`admitted_(end)` records a successfully admitted priority Logon after its hook
returns; capture the epoch so a hook's reset cannot relabel old admission as new
epoch progress. Do not hold a callback-created newer connection after a refused
old attempt. A hook's hold/detach remains authoritative.

Validate replay requests against actual admission, and snapshot open-ended end
at that bound. Keep accepted future work in the existing `m_pending` Span.
`feedReplay()` waits when its beginning is at/above contiguous publication and
caps submitted chunks at that cursor and replayBatch. Successful normal send or
gap progress wakes it. `replaying_()` remains true while such pending work exists,
preventing premature recovery completion. No new flag, queue, callback, synthetic
acknowledgement or cancellation category is needed.

Saved pending replay can end above the contiguous published cursor and at most
at loaded. Update both sequence and SessionState restore validation accordingly;
preserve the request across restart without persisting this cold high-water Key
or assuming that all assigned work had been admitted. Normal publication must
still precede replay of the restored future prefix.

Remove reverse-unwind operations, pending/unwound flags and completion notices
through their actual dependents. Keep unload only for a load accepted after its
attempted context became stale before sequence commit, with its existing
asynchronous application-owner rollback/drain. Explicit application `abort_`
deletes an unpublished payload while held and releases its byte charge once;
it leaves the assigned range for ordinary retrieval or GapFill.

Verify a huge empty restored range yields after at most replayBatch lookup steps,
a pending lookup at a later step stays bounded, send and replay unavailable
prefixes can be disjoint, and partial accepted progress preserves subsequent
retry state. Cover continuing reconnect with retained/aborted/missing work,
Logon-first backpressure/refusal/retry, catch-up without duplicate Logon, and
stale pre-commit unload without assignment reuse. Hold application history
completion until a real peer's ResendRequest is observed on Tx; verify accepted
pending recovery across this window, including FIX4.4A Logon replay, bounded and
open-ended requests, restored future pending ranges, and no early readiness.
This extension is implemented and verified by the SeqTx/Tx/Ctl/Managed
regressions recorded in `zfix/STATUS.md`, including bounded restored lookup,
Logon-first retry and real-peer deferred-history recovery. The current post-Link
unit/schema run also passes30 programs/309 scopes (`link-unit-test.log`).
Remaining native, installed-consumer, example and measurement gates belong to
overall Zfix delivery; they do not leave this queue extension unimplemented.

## 5. Required tests and negative controls

Add permanent TAP regressions under `zm/test` and `zfix/test`, extending existing
fixtures instead of retaining temporary absolute-path includes from the audit.
Use `ZuTestUtil::parse`, `ZuTest`/`ZuTestUtil` scopes and `log` diagnostics, and
include the tests in the appropriate existing `make test` target. Live network,
shutdown and timer-owner drain tests belong under `itest`; external-peer cases
remain in `interop`. `util` stays independently buildable.

Use the existing fake scheduler/clock for deterministic sequence/timer tests.
For live concurrency, use continuations and `ZmBlock` or `ZmSemaphore` to establish
the tested ordering; only main may block. No sleep, elapsed-time race or polling
loop may serve as the completion condition. A bounded wait may diagnose fixture
failure; it must not establish the ordering being asserted. Finish iterator
scopes before callbacks, mutation or cross-owner posts.

Rx acceptance cases must include:

- Restore `(received,processed,gap)=(10,5,[7,9))`: exact held snapshot, no nodes
  or retained bytes, no timer/hook before resume, one fresh `[5,10)` request with
  previous `[7,9)`, then one retry arm.
- The same restoration with no saved request; received=processed; a saved proper
  subset; invalid empty-span key, overflow, out-of-range gap and invalid cursors.
  Every rejected restore preserves the entire previous snapshot and tickets.
- Real packets arrive at 5..9, in reverse order, duplicated and interleaved with
  holds. Drain once each, preserve watermark 10, and finish with no request/timer.
- Only packet 5 arrives after restoring through 10: processing it leaves the
  metadata-only `[6,10)` gap visible and repair continues despite zero nodes.
- Real input beyond the restored watermark creates separate earlier and trailing
  gaps. The first gap is always repaired first; later nodes are preserved.
- Hold/restart with retained contiguous input followed by a gap; callbacks that
  hold during processing; forward skip through part/all of a restored gap; reset
  refusal before unresolved progress is retired and success afterward.
- Repeated resume; canceled dequeue tickets with an empty queue; zero read-ahead
  count with ordinary in-order input; stale retry/dequeue callbacks after restore,
  reset and forward skip; request hooks that synchronously hold/advance/reset.
- Fresh resume uses `requestRx_`; a timer uses `reRequestRx_`. Logon-gap suppression
  and subsequent retry still work in the managed session fixtures.
- No message allocation, new payload-node type or change to `RxInput::length()`
  for metadata restoration. Confirm live input uses the same pooled node type.

Replace `rewindTail` tests with cancellation/gap tests using existing queue
operations. Verify that assigned 101/102 remain skipped rather than reusable,
the assigned boundary stays 103, earlier history is preserved, and the application
callback can select retrieval or gap filling. Cover the same missing-range flow
without supplying any cancellation classification. Test a missing assigned range
with zero retained payload bytes across snapshot/restore, deferred callbacks,
stop/restart and reconnect, preserving Logon ordering. Verify one byte-charge
release and no invented peer acknowledgment. Keep Tx replay snapshot tests using
the request/callback-owned progress, with no `txGap()` dependency. Include a fully
populated sender queue whose `queue.gap()` is empty while a peer-requested replay
is active; partial success followed by failure; deferred lookup and resume;
multiple bounded chunks of the same request; and snapshot/restore of remaining
work. No private Rx/Tx gap getter may be needed for these cases.
Add
generic Ignore/Observe/Fill checks to show that removing forced recovery does not
change their normal notifications. Preserve the existing sequence permutations,
snapshot/restore, failed-publication, deferred retrieval, continuing reconnect,
restart, Logon recovery and drain/reset tests.

Negative controls must fail when selectively restoring the old bounded shift,
empty-queue early return, or false idle notifications. The original start failure
branches must pass the correctly ordered asynchronous stop/restart fixture;
their behavior is a preservation check, not an expected-failure control. A
lifecycle control that lets start execute before stop completion must fail the
fixture's ordering assertion, rather than define a supported queue use case.
Rx controls must fail when the watermark is ignored, saved request is discarded,
or a stale timer is allowed to act. Record each control's specific failing
assertion; expected failure is evidence, not a passing suite.

## 6. Implementation order and verification

1. Add regressions for bounded shift, empty-queue gap detection and false idle
   notifications, plus correctly ordered asynchronous stop/restart tests.
   Establish current failures for false idle notifications before repair.
2. Revert the unsupported start failure-flag changes. Repair idle notifications
   in both overloads and remove the Zfix idle workaround. Verify send,
   replay and deferred-retrieval behavior before changing Rx policy. Share the
   affected decision logic through the compile-time helper specified above.
3. Add the Zfix-only queue adapter, Observe binding, request metadata and retry
   reconciliation. Migrate restore/resume/reset/advance and snapshots together.
4. Remove the shared Rx/tail additions, then run generic and Zfix sequence tests.
5. Narrow Tx restore, remove Tx gap introspection through the request/callback
   refactor, and update all callers/tests without compatibility overloads.
6. Remove tail rewind and assignment recycling; migrate the Tx/coordinator and
   callback lifecycle to existing deletion/retrieval/gap semantics. Test this
   separately from Rx restoration and preserve application ownership of policy.
7. Update `zfix/CONTRACTS.md`, endpoint/test documentation and `zfix/STATUS.md` to
   describe actual ownership and remove superseded API claims. Keep historical
   checkpoints clearly superseded. Preserve unrelated user edits and design files.

The repair's dependency-ordered builds and generic/dependent checks have already
passed as recorded below. Further work uses `make -j8` only within `zfix`:
refresh `zfix/src` before its consumers and build default `all` before tests.
Do not edit sources being compiled or install libraries while their consumers
are running/linking. Use `src`, `test`, `util`, `itest`, then other Zfix consumers
in dependency order. Builds must be warning-free; resolve demonstrated false
positives without globally weakening diagnostic flags.

Configure through `z.config` where applicable. When changing Zfix compiler/build
flags, clean/build only `zfix` and reuse existing ABI-compatible dependencies.
The user expressly excludes further top-level/dependency rebuilds and retests.
Retain dependency-required settings such as `ZDEBUG` and sanitizer linkage;
record module and dependency flags separately. Do not describe this as a clean
whole-framework or uninstrumented release. Isolated current-Zfix scratch
consumers may reuse a verified normal foundation subset for Valgrind, without
rebuilding/testing the dependencies or importing incompatible old transports.

The completed prerequisite includes the three generic queue programs and
representative protocol regressions. Remaining affected Zfix checks include its
unit/compile-failure suites, TCP/TLS restore/reconnect/reset/admission, process
cases and scoped ASan/LSan/Valgrind evidence. Preserve previously completed
unaffected checks instead of repeating them. Use `libtool exec` for source-tree
debugger/memory-tool runs and normal
libtool executable wrappers for tests; never run `.libs` binaries directly.
Record compiler/configuration, terminal exit
statuses, warnings and failed negative controls. Dependency DSOs not instrumented
by focused sanitizer builds must be identified. No further dependent-module
regression run is required under the user's current scope.

Verify current GCC and Clang on Linux x64, with the required Clang ASan/LSan and
Valgrind memory checks. ARM and Windows are outside the user's current scope;
do not leave them as pending build/runtime requirements or infer a pass from
historical source/toolchain inspection. Extend
existing build/dependency mechanisms only when a demonstrated change requires it.

The work is complete only when no production reference remains to `extendTail`,
`rxRestore`, `recoverGap`, `rxGap`, `txGap`, `rewindTail`, assignment-recycling
`cancelTail_`, forced `stalled` or the old Tx restore signature; all
required current checks pass; false idle probes pass; no new restore allocation
or hot-path marker branch exists; `zi` remains unchanged; and the resulting shared
diff contains only the approved fixes and narrow Tx restore.
Gap/cancellation policy remains application-owned. No commit,
installation or platform pass is implied unless
actually performed and recorded.

Before delivery, review the actual patch against the repair, framework-fit,
storage, control-flow, lifetime and sharding flags in `docs/GUIDELINES.md`, including
all affected declarations and consumers. Record the requirement, owner, chosen
repair and validation for each remaining shared-library hunk. Do not add source
changes merely to make this checklist appear complete; report an unproven concern
as unproven and preserve unrelated work.

## Execution evidence: generic queue repairs

The current generic patch retains actual-node-end bounded shift, empty-node
logical-gap detection, corrected idle notifications and two-cursor stopped/empty
Tx restoration. Original already-Running failure retry decisions are preserved.
The common compile-time start helper changes no owner/drain contract.

On Linux x64 with Clang 21.1.8, dependency-ordered `make -C zm/src -j8` and default
`make -C zm/test -j8` completed without warnings. The three normal queue programs
passed 72 top-level TAP results (Queue 13, Rx 16, Tx 43). All three also passed
Valgrind with zero errors and zero definite/indirect/possible lost bytes; 31,904
bytes per process remained reachable in framework globals. Separate focused
ASan/LSan+UBSan executables passed the same results without diagnostics. Their
configured Zm/Zu DSOs were uninstrumented; this is not a sanitized framework build.
Logs are under `/tmp/zfix-pq-repair/` in this workspace.

Temporary controls restored each old behavior independently. The bounded-shift
control exited 1 at `!q.shift(2)` and node-preservation assertions. The node-count
early-return control exited 2 at Observe/Fill request/retry assertions for an empty
logical gap. The false-idle control exited 2 at pending send/resend notification
counts for both starts, while both correctly ordered stop/restart scopes passed.
A separate premature-start control exited 2 at restart readiness before queued
stop completion for both overloads. All control builds were warning-free. These
are expected failures, not passing production suites. Zfix and final dependency,
protocol, integration and memory evidence is recorded in the completed gate below.


## Completed repair gate — 2026-10-28

The prescribed repairs and demonstrated bounded-send/priority-Logon extensions
are implemented. Shared production changes are restricted to bounded shift,
empty-node gap detection, correct idle notifications with original start retry
semantics, and narrow two-cursor Tx restore. Removed APIs and assignment-recycling
callers have no production references. The Zfix adapter owns restoration,
notifications, retries, pending replay and actual-admission bookkeeping; business
cancellation/history policy remains application-owned. `zi` has no changes.

At this completed repair checkpoint, Clang 21.1.8 debug checks passed: generic queue 3 programs / 72 results;
Zfix unit 27 / 280 plus compile-failure fixtures; native integration 12 / 222;
utility 3 / 17 and all 18 process cases. The complete top-level `make -j8` exits
zero without warnings. Dependent QUIC/HTTP/TCP/TLS regressions pass 38 / 318.
Focused GCC 15.2 debug checks passed 9 / 186 with Clang-built dependency DSOs.
These were not full GCC framework/release checks. Later compiler verification is
Zfix-only under the scope correction above; no full framework rebuild is due.

Focused sanitizer and Valgrind checks cover 84 Rx/Tx/owner results; native
ASan/LSan covers 120 results. Valgrind Session TCP covers 55, including the
real queued timer cancellation/destruction barrier, with zero errors and zero
definite/indirect/possible lost blocks. Focused sanitizer DSOs are uninstrumented;
no fully sanitized framework build is claimed. All listed old-behavior controls
fail at their intended assertions, including early replay acceptance and
premature replay scheduling; unchanged controls pass. Object/node/allocation
measurements and exact logs are in `zfix/STATUS.md` and `/tmp/zfix-pq-repair/`.

The actual patch has been reviewed against the framework, lifetime, sharding,
storage and control-flow guidelines. Unrelated user changes, including the
existing TODO removals, are preserved. No install, commit or new platform pass
was performed by this repair. Resume stages 8 and 9 of `zfix_plan.md`; completing
this prerequisite does not complete the overall Zfix objective.

### Follow-up from the configured sanitizer build

The clean configured Clang ASan/LSan checks found redundant Zfix gap queries:
64 ordered receives made128 queries, and the last queued drain made2. The
asserted one-query budget was retained. `SeqRx::process` now clears/cancels its
saved request directly only when the physical queue is empty and expected
matches the logical received tail; the generic receiver performs the gap query.
Restored trailing gaps retain the normal observation/request path. No generic
queue API, transport change or extra state was introduced.

Scratch counters prove64 ordered queries and one final-drain query; all17
sequence scopes and the complete27-program/280-scope unit suite pass with
configured ASan/LSan dependencies. Generic queue checks pass3/75. Current native
integration passes12/222; utility29 scopes+18 process cases, lifecycle24,
canonical independent76 and measurement-interface48 process cases pass without
sanitizer diagnostics. These checks supersede the earlier focused-only
instrumentation limitation for the Z libraries and patched SDK; system crypto
and other external libraries remain uninstrumented. The unrelated remainder of
that top-level build was later stopped under the user's explicit Zfix-only scope;
it is not a passing whole-repository build. Subsequent scoped compiler,
measurement/install checks are separate Stage9 evidence, not new queue repair work.

### Current delivery verification checkpoint

The post-Link GCC15 and Clang21 scoped chains pass current unit/schema30/309,
native14/225 and four-pair smoke8. The current installed15 boundary passes42 TAP
programs/524 scopes, with18 nested native process and42 policy cases; standalone
source/installed TCP/TLS examples also pass. No dependency module was rebuilt.
The later codec benchmark timestamp fix is isolated to its input fixture and is
verified by both compilers. Its fresh complete288-case/18-codec-row baseline
passes independent strict verification of155 source, six executable and36 DSO
hashes. Memory evidence retains the separate compatible format/sequence-only
Valgrind71 scope and instrumented network/SDK scope; no current normal networking
Valgrind claim is made. Exact records are in the646-artifact
`publication-index.json` and `zfix/STATUS.md`. The
[report](zfix/bench/RESULTS.md) and [archive](zfix/bench/results/2026-10-28.tar.xz)
are published and verified:6790 regular files/6789 checksums, no private keys or
ELF binaries, and a passing unpacked strict288-case/18-row/155-source audit.
Archive SHA256:
`bb066944cf075af408fed5210c7199182b306e42bf7152adfb23092e9b4a8587`.
The derived verifier's archive log-scope correction preserves all audit
invariants and the original failure evidence; raw measurements remain unchanged.
No queue repair, build/test or publication gate remains open.
