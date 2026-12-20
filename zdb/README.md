# Zdb: Typed, sharded, replicated database

Zdb is an in-process, typed database layer for stateful C++ services. It combines
row and replication-buffer caches, asynchronous backing stores, DB-wide sharding,
leader election and replication, and recoverable sagas. Tables and their indices
are defined in C++/FlatBuffers metadata before startup.

Zdb includes RAFT-like leader election and failover. Applications can delegate
their activation to Zdb. Zdb dynamically organizes cluster hosts into a
replication chain from the leader to the lowest-priority follower.
Replication is async.

Restart/recovery is from backing data store, then from the cluster
leader (if the local host itself is not elected leader).
Startup replays recovered incomplete sagas that are crash residue
from a previous run.

Principal features:
- Immutable compile-time schema (intentional design)
- Plug-in backing data stores:
  - Postgres, sqlite3, in-memory
- In-memory write-through row cache
  - Deferred async writes
  - In-memory write queue of I/O buffers
- Async replication independent of backing store
  (can be disabled for replicated backing stores)
- Unique primary key (0), potentially non-unique secondary keys (1+)
- Find, insert, update, delete operations (i.e. find and CRUD)
- Batched select and count queries (index-based, optionally grouped)
- Front-end shares threads with the application
- Optional data sharding for multi-threaded concurrency

Include `<zof/Zdb.hh>`. The complete runnable application example is
[zdbsaga.cc](example/zdbsaga.cc), with its schemas and build rules in
[example/](example/). Public implementation contracts are in
[Zdb.hh](src/Zdb.hh), [ZdbSaga.hh](src/ZdbSaga.hh), and
[ZdbStore.hh](src/ZdbStore.hh).

## Lifecycle: init, start, stop, final

The usual owner sequence is:

1. Configure and start a `ZiMultiplex`, including the DB, store, and optional
   shard worker threads.
2. Allocate the DB and call `init(ZdbCf{...}, &mx, handler, store)`.
3. Register every application table with `initTable<T>("tableID")`.
4. For a saga DB, populate its derived DB members and call `sagas(sagaDefs)` once.
5. Call `start()` and wait for application activation through `handler.upFn`.
6. Serve requests while active. Stop admitting work when deactivated.
7. Quiesce application producers and finish outstanding application callbacks;
   call `stop()` and wait for completion.
8. Release application table/row and retained network-buffer references, call
   the typed DB's `final()`, and release the DB/store.
9. Stop the multiplex after its remaining owners have stopped. It may remain
   running while an independently stopped DB is finalized or replaced.

`init()` and `final()` are synchronous and may throw `ZeException`. Register
tables and sagas after initialization and before startup. The table configuration
does not replace `initTable<T>()`; registration supplies the actual C++ type.

`start()` and `stop()` have blocking boolean-returning forms and asynchronous
forms taking a boolean completion callback, inherited from `ZmEngine`. Use the
asynchronous forms from worker callbacks; do not block a thread needed to finish
the operation. Successful engine startup and application activation are distinct:
a running host can be a follower. Gate application service on `upFn`, not merely
on a successful `start()` return.

```c++
ZdbHandler handler{
  .upFn = [](Zdb *db, ZdbHost *oldMaster) {
    // Application may activate here; saga recovery has completed.
  },
  .downFn = [](Zdb *db, bool failed) {
    // Stop accepting work, abandon outstanding work, and release retained rows.
  }
};
```

These handlers are function pointers. Recover application state through an owning
DB subclass or another established owner; they are not per-request closures.
Handlers run on the DB thread and must return promptly. Activation can recur
after failover. When `downFn` runs, stop accepting new application work,
abandon outstanding application work, and release all retained rows.
Fetch rows afresh when service resumes. The `failed` argument is true when
the DB has latched a failure. A store that detects failure stops executing
writes immediately, even if the DB thread has yet to invoke `downFn`.

`downFn` reports deactivation. Stop completion follows after Zdb drains its
pending work, closes tables, stops the store, and drains the resulting shard
callbacks. A step whose application retains its completion indefinitely can
hold up this drain. Keep the multiplex, DB, and tables alive until stop
completes. Successful stop clears the failure latches and allows restart
with the same DB, store, and table handles. After `final()`, initialize and
register the DB again before reuse. For a saga DB, call
`final()` through its `ZdbSagaDB` owner: that class
releases the saga definitions after base finalization.

### Configuration

This DB configuration uses two logical shards and two shard workers. The referenced
thread names must also exist in the multiplex configuration; the example supplies
a complete matching multiplex setup.

```text
zdb: {
  thread: zdb,
  shards: 2,
  threads: [shard0, shard1],
  store: {thread: store},
  hostID: self,
  hosts: {self: {standalone: true}},
  tables: {
    account: {cacheMode: All},
    transfer: {cacheMode: All}
  }
}
```

`shards` must be a power of two in `[1, 64]`. If supplied, `threads` must have a
power-of-two length no greater than the shard count. Without it, all shards use
the DB worker. DB and shard workers must not be the multiplex Rx or Tx thread.
Sharding belongs to the DB; table-level `shards` and `threads` are rejected.
`cacheMode: All` retains cached rows instead of normal LRU eviction; the default
is `Normal`. Cache policy does not replace backing storage or change ownership.

## Tables, rows, and shard ownership

Define a row with ordinary `ZfStruct` metadata and a `Zfb::AsTable` / `ZfbFmt` ADL declaration.
Zdb generates a temporary BFBS reflection buffer for each open or reopen.
The store can borrow it until it invokes the open callback, which releases
the buffer on success or failure. The memory, PostgreSQL and SQLite stores
cache wire field IDs, scalar defaults, required flags, float widths and
both field and buffer alignment in `Zdb_::XField`. Each store derives its own
`XField` from this shared descriptor.
Record reads and writes use this metadata directly. Field addresses still
come from each record's vtable.

Declare primary key fields with `Keys<0>`, secondary indices with other key IDs,
and updateable fields with `Mutable`. Use `Group<KeyID>` for grouped queries.
The primary key (key 0) is unique and immutable. Secondary keys (1+) may be
non-unique.
See the account/transfer types in the example and
[ZdbTest.hh](test/ZdbTest.hh) for composite keys and grouped indices.

The main application types are `ZdbTable<T>`, `ZdbTblRef<T>`, `ZdbRow<T>`, and
`ZdbRowRef<T>`. Declare `ZdbTableDerive(OrderTable, Order)` alongside the
model before using those types. This gives the table and row concrete names
in symbols, and `ZdbRow<Order>` refers to `OrderTable_Row`, the type stored in
the primary cache index. Configure row and buffer heaps through the ADL hooks
`ZdbHeapID(T *)`, `ZdbBufSize(T *)`, and `ZdbBufHeapID(T *)` as in the example.

The application chooses the logical shard for each row and must use that same
shard for subsequent operations, including lookups through secondary indices.
Keep that mapping consistent across hosts and restarts. A logical shard maps to
`threads[shard & (threads.length() - 1)]`; several shards may share a worker.

### Persistent schema evolution

The PostgreSQL and SQLite stores validate application schema at table scope,
not by requiring the complete set of registered application tables to match the
complete database schema. Each table registered with `initTable<T>()` is checked
independently against its stored columns and indices. Existing database tables
which the application does not register do not prevent startup.

If a registered table does not yet exist, the store creates the table and all
of its declared indices during open. If the table exists but a declared index
is missing, the store creates that index. These operations are idempotent across
normal stop/start and reopen cycles, so an application release may add entirely
new tables together with their declared indices without a separate schema
bootstrap step.

An existing registered table is not migrated in place. Incompatible columns or
an incompatible definition of an expected index cause that table's open to fail,
which fails DB startup. Apply any required data or type migration separately
before starting the new application schema.

Use `table->run(shard, fn)` or `db->shardRun(shard, fn)` to post row work.
`invoke`/`shardInvoke` may execute inline when already on the destination worker;
`run` posts work. `db->run(fn)` targets the DB control thread. Do not assume the
DB control thread also owns a row when dedicated shard workers are configured.

Perform row/cache access and mutations on the owning shard. A strong row reference
preserves lifetime, not permission to access it from another worker. Cross-shard
posts should carry identifiers, small value snapshots, or owned handles. Re-derive
cheap values on the destination thread and keep raw DB/table back-pointers valid
by draining their work before finalization.

### Ordinary operations

| Operation | Callback / purpose |
| --- | --- |
| `find<KeyID>(shard, key, fn)` | `fn(ZdbRowRef<T>)`; empty when no row is available; searches caches then backing store |
| `insert(row, fn)` | `fn(ZdbRow<T> *)`; construct the new payload and commit |
| `update<KeyIDs>(row, fn)` | Modify an existing row and commit; `KeyIDs` lists affected secondary indices |
| `findUpd<KeyID, KeyIDs>(shard, key, fn)` | Find and enter an update callback on the row's shard |
| `del(row, fn)` | Enter a delete callback and commit |
| `findDel<KeyID>(shard, key, fn)` | Find and enter a delete callback |

Ordinary mutation callbacks receive a nullable raw row pointer; check it before
use. These differ from the non-null saga-operation callbacks described below.

For a non-unique secondary key, `find`, `findUpd`, and `findDel` select one
unspecified matching row, consistent with the PostgreSQL store's `LIMIT 1`
lookup. Update/delete applies to that row, not every row sharing the key.
Use `selectKeys` or `selectRows` to retrieve multiple matches. Equal-key rows
have no defined relative order; exclusive continuation skips all rows equal to
the boundary key, while inclusive continuation can return them again. Include
a unique tie-breaker in a secondary key when paging must visit every row once.
`ZuFwdTuple(...)` is convenient for constructing typed key arguments.

```c++
accounts->run(shard, [accounts, shard, id, balance]() {
  ZdbRowRef<Account> row = new ZdbRow<Account>{accounts, shard};
  accounts->insert(ZuMv(row), [id, balance](ZdbRow<Account> *row) {
    if (!row) return; // Report failure through the application's own callback.
    new (row->ptr()) Account{id, balance};
    bool ok = bool(row->commit());
    // Report ok to the caller.
  });
});
```

Allocation reserves payload storage; insertion code must placement-construct the
payload. Within an update callback, change `row->data()`. Call `row->commit()`
inside the mutation callback to accept the mutation, or `row->abort()` to abandon
it. Returning or throwing before commit also aborts the update. Do not retain
the raw callback pointer or commit later. Finish any asynchronous preparation
before entering the callback.

An aborted update invalidates **all retained references to that row**, including
pinned references. This also applies when Zdb rejects a commit because another
write consumed the expected update number. The row enters
`ZdbRowState::Aborted` and rejects further mutations. Its payload may still
contain abandoned values. Do not read it or unpin it. Return from the callback
and discard the references.

Zdb evicts the row when the callback exits. Use `find<0>` with the original
primary key to obtain a new reference from a pending replication buffer or the
store. A successful commit keeps the row valid.

`commit()` returns a replication I/O buffer reference. Its boolean value indicates
local commit acceptance. Persistence and replication proceed asynchronously;
this return value is not a disk-flush acknowledgment or a replica quorum result.
Backend write failures are reported asynchronously and deactivate an active DB.
An insert is not an application-level “create only if absent” transaction:
backend primary-key collisions are handled idempotently. Design application
identity and duplicate-request handling explicitly.

## Queries and barriers

`count()` without arguments is the table's maintained count, not a backing-store
query. For an indexed count use `count<KeyID>(groupKey, fn)`, whose callback
receives `ZuUnion<void, uint64_t>`: a count on success, `void` on query error
(with diagnostics logged).

`selectKeys<KeyID>(groupKey, limit, fn)` returns key tuples;
`selectRows<KeyID>(groupKey, limit, fn)` returns complete row tuples. Continue
from a key using `nextKeys` or `nextRows` with `(key, inclusive, limit, fn)`.
The callback receives `(ZuUnion<void, Tuple>, unsigned count)`, with a typed
tuple for each result and a `void`/zero-count end marker. `count` is the number
of results emitted so far for that query. A select error also delivers the empty
marker after processing DB failure and logging diagnostics; that marker alone
does not distinguish successful exhaustion from failure.

These queries access the backing store, bypassing the row cache. They are ordered
on its work queue after writes already enqueued when the query is issued. This
provides an ordering point for observing those writes. It is not a snapshot across
concurrent application work: later mutations can run while results are in flight.
Use bounded pages and a continuation key for large scans. Treat returned tuples
as read-only results, not mutable `ZdbRow` objects. Process borrowed string/span
data during the callback or copy it into owned storage before retaining it.

Query callbacks arrive through the store callback path; do not assume they execute
on the row's shard or the DB thread. Post any resulting row work to its owner.

There is no public `Zdb::barrier()`/`flush()` method. Choose the completion point
that matches the work:

- For a shard operation, continue from its callback. A marker posted to a worker
  orders preceding queue work but does not wait for an earlier asynchronous lookup
  that has yielded and whose result has not yet arrived.
- For several independent operations, collect their completion callbacks on one
  owner thread and continue after all have arrived. This avoids sharing a mutable
  counter across shard threads.
- To observe writes through a backend query, issue that query only after every
  relevant producer has enqueued its writes. Merely posting to all shards does
  not establish a database-wide backend barrier.
- From an external orchestration thread, `ZmBlock` or a semaphore can wait for an
  explicit callback. Never wait on a worker whose progress is required to produce
  that callback. See `accountBalance()` in the example.

None of these queue barriers establishes synchronous replication durability.
The supported teardown boundary is completed `stop()` followed by `final()`.

## Sagas

A saga is an aggregate intent to complete several individual actions, typically
writes to dependent tables or databases. The saga and its actions have a 1:N
parent/child relationship, with a distinct action ID for each action. In Zdb,
the serialized application intent's payload determines a fixed
sequence of mutation effects. Each applicable forward step invocation describes
one table mutation; repeated phases expand to zero or more such invocations, and
skipped steps allow payload-selected branches and later convergence. If an
invocation fails, the runner compensates the previously completed operations in
reverse order. Sagas provide recovery and compensation across shards; they do
not isolate intermediate effects from other requests or provide an atomic
multi-row transaction.

### Definition and database

```c++
struct DB : public ZdbSagaDB {
  ZdbTable<Account> *accounts = nullptr;
  ZdbTable<Transfer> *transfers = nullptr;
};

struct BalanceTransfer : public ZmHeap<BalanceTransfer>,
    public ZdbSaga<BalanceTransfer, DB> {
friend inline ZuStringT<"Zdb.Example.BalanceTransfer"> ZmHeapID(BalanceTransfer *);
friend Zfb::AsTable<"zdbsaga.fbs.BalanceTransfer"> ZfbFmt(BalanceTransfer *);

  using Type = ZuStringT<"balanceTransfer">;
  static const ZdbSagaPhase phases[];
  // Serializable request fields and effect methods.
};

constexpr ZdbSagaPhase BalanceTransfer::phases[] = {
  ZdbSagaPhase(transfer, Insert, ZdbSagaBoth(openTransfer)),
  ZdbSagaPhase(account, Update, ZdbSagaBoth(debit)),
  ZdbSagaPhase(account, Update, ZdbSagaBoth(credit)),
  ZdbSagaPhase(transfer, Update, ZdbSagaFn(finish))
};
```

Each saga type supplies one ordered array of phase descriptors. Array positions
are zero-based phase IDs. A phase describes an operation. Each invocation is a
step with its own journal ordinal. A fixed phase produces one step and a
repeated phase produces as many steps as its payload count specifies. `BalanceTransfer::def()` provides the type string,
phase array and FlatBuffer decoder for registration. The decoder verifies the
saved buffer and constructs a fresh saga with
`Zfb::handler<BalanceTransfer>(saved).alloc()`. Serialize the request payload
with `ZfStruct` metadata.

To compile table operations separately, declare the phase methods and `def()`
on the private saga type. Define the phase array in the table implementation
and return `define<decoder>()` from `def()`. The decoder is an ordinary
function with signature `ZmRef<ZdbAnySaga>(ZuBSpan)`. Define it alongside the
payload metadata and live factory. This keeps construction, verification and
serialization in one translation unit. [Transfer codec](example/zdbsaga_transfer.cc)
and [table implementation](example/zdbsaga_tables.cc).

After table registration, populate the derived DB's members and call
`db->sagas({BalanceTransfer::def()})`. Live and recovered sagas access that
same database through their typed `db()` accessor. The saga stores only a raw
owner pointer; registration does not retain a separate context reference.
At startup each database resolves its phase table names to table pointers.
Recovery indexes those bindings by phase. A derived saga can pass an address
from its own static phase array to the protected `phaseTable()` accessor,
for example `phaseTable(&phases[0])`. The database lends the registered
table for use by that saga. Cast it to the registered table type and dispatch
mutations to the appropriate shard. Keep shared mutable database state
on its owning shard.

### Steps and operation callbacks

`ZdbSagaPhase(tableID, op, fwd, rev)` stores a pair of captureless callbacks.
Each takes a `ZdbAnySaga *` and a `CompleteFn` by value. On the common saga,
`db()` returns `Zdb *`. On a concrete `ZdbSaga<Impl, DB>`, it returns `DB *`.
Omit the reverse callback for the terminal phase. A member can supply
both directions with `ZdbSagaBoth(effect)`, which binds `effect<true>` and
`effect<false>`. Use `ZdbSagaFn(effect)` for a single member function.
Each operation is `Insert`, `Update` or `Delete`.

For a variable number of homogeneous row effects, use
`ZdbSagaRepeatPhase(tableID, op, countExpression, fwd, rev)`. The expression
receives the concrete saga as `const Self &saga`, for example
`saga.items.length()`. Derive the count solely from the immutable serialized
payload and set those fields before submission.

Zdb evaluates the count both during initial admission and while reconstructing
the expanded layout on replay. The same capture-pack must therefore produce the
same count and the same mapping from every persisted journal step ordinal to its
phase and iteration. A different count on replay can associate a persisted
effect with the wrong phase or payload element.

Each invocation uses `this->iteration()` to select its zero-based captured
payload element and performs one normal saga table operation. A zero count skips the phase. The last phase must be non-repeated: it retains the single commit
boundary.

Every expanded effect has a distinct `this->step()` journal ordinal and target UN.
The driver keeps the current phase and its range of step ordinals. Within a
phase, the iteration is the step ordinal minus the start of the range. On
rollback the cursor crosses the same phase boundaries in reverse. Recovery
uses a separate cursor while reading the ordered journal to preserve the
forward or rollback starting position. Keep each write in its own step so
execution yields through the existing continuations between effects.
The total expanded count must fit the journal's uint32 step-ID space; admission
rejects overflow before allocating locations or writing an intent. There is no
application-specific fixed batch limit.

The persisted type catalog includes each phase's `repeat` flag, but not the
instance-specific count; replay derives that count again from the saved
capture-pack. Changing a phase between fixed and repeated, or changing its
count/element semantics, requires a new type ID after outstanding intents are
drained. Existing PostgreSQL internal catalog schemas require the added boolean
field before opening with this schema.

In the [transfer example](example/zdbsaga_tables.cc), `openTransfer<Fwd>` posts to the
transfer's shard in both directions. The forward handler inserts the pending
transfer and the reverse handler deletes it.

Saga `insert`, `update`, `findUpd`, `del`, and `findDel` accept the completion
before the application lambda. The wrapper owns it and calls the lambda as
`fn(nonNullRow, ZuMv(complete))`. Use `auto &&complete` to bind it without another
move construction. Capture only `this` when that supplies the application data.
Outer asynchronous posts retain it with `[this, complete = ZuMv(complete)]`.
Do not capture it by reference across a post; explicitly move it into any work
that outlives the callback.

Call `this->skip(ZuMv(complete))` when a forward step is intentionally
inapplicable. It writes no step intent and completes successfully. Recovery
re-evaluates the phase and must reach the same `skip` call; `skip`
rejects recovery if that step has a persisted operation intent. Rollback uses
the missing intent location to bypass the reverse step automatically, so the
reverse path mirrors the earlier forward no-op without re-evaluating the
application condition.

### Branching workflows

Skipped steps turn the fixed step sequence into a branching workflow. Define
the union of all possible branch operations as ordinary numbered steps, then
skip every step outside the selected path. Branches can diverge across several
steps and converge at a later common step; optional work is a branch with one
empty path. Execution remains serialized in step order. Only operations on the
selected path write step intents, and rollback compensates only those operations.

Keep the branch discriminator in the serialized saga payload and set it before
submitting the saga. Mutating a definition field after admission does not update
the saved payload. Recovery starts again at step zero and re-evaluates each
definition, so every attempt must select the same path. A decision derived from
external state is suitable only when that state is durable and cannot change the
answer during the lifetime of the saga.

In ordinary procedural pseudo-code, the happy path (without compensating
reversals) might branch on `foo` like this:

```text
// branch on foo
{ A; if (foo) B; else C; }
```

Express the same workflow as saga steps by capturing `foo` in the serialized
saga payload:

```text
[foo] // saga capture-pack
step 0: { if (Fwd) A; else -A; }
step 1: { if (foo) { if (Fwd) B; else -B; } else skip; }
step 2: { if (!foo) { if (Fwd) C; else -C; } else skip; }
```

If `foo` is not captured, it could evaluate differently during replay, causing
inconsistent execution during recovery or abort. Branching--including which
steps are skipped--must be repeatable.

For example, a payment can use either an internal ledger path or an external
settlement path while sharing reservation and finalization steps:

```c++
struct Payment : public ZdbSaga<Payment, DB> {
  using Base = ZdbSaga<Payment, DB>;
  using Base::db;
  using Type = ZuStringT<"payment">;
  static const ZdbSagaPhase phases[];

  Route::T route;                 // serialized; fixed before submission
  uint64_t paymentID;

  template <bool Fwd> void reservePayment(CompleteFn complete) {
    // Common reservation and its compensation.
    reserve<Fwd>(ZuMv(complete));
  }

  template <bool Fwd> void debit(CompleteFn complete) {
    if (route != Route::Internal) {
      this->skip(ZuMv(complete));
      return;
    }
    debitLedger<Fwd>(ZuMv(complete));
  }

  template <bool Fwd> void credit(CompleteFn complete) {
    if (route != Route::Internal) {
      this->skip(ZuMv(complete));
      return;
    }
    creditLedger<Fwd>(ZuMv(complete));
  }

  template <bool Fwd> void settle(CompleteFn complete) {
    if (route != Route::External) {
      this->skip(ZuMv(complete));
      return;
    }
    settleExternally<Fwd>(ZuMv(complete));
  }

  void finish(CompleteFn complete) {
    finalize(ZuMv(complete));      // branch convergence
  }
};

constexpr ZdbSagaPhase Payment::phases[] = {
  ZdbSagaPhase(reservation, Insert, ZdbSagaBoth(reservePayment)),
  ZdbSagaPhase(ledger, Update, ZdbSagaBoth(debit)),
  ZdbSagaPhase(ledger, Update, ZdbSagaBoth(credit)),
  ZdbSagaPhase(settlement, Insert, ZdbSagaBoth(settle)),
  ZdbSagaPhase(payment, Update, ZdbSagaFn(finish))
};
```

For `Route::Internal`, step 3 has no intent and is absent from rollback. For
`Route::External`, steps 1 and 2 have no intents and are absent from rollback.
On recovery the serialized `route` selects the same lane, recorded operations
replay through their normal wrappers, and untaken operations call `skip` again.
Every declared phase belongs to the saga catalog, regardless of which
routes use it. Keep its phase number, table ID, and operation stable while
outstanding sagas may exist.

The wrapper suppresses the application lambda on null: null insert/update
callbacks complete false; null delete callbacks complete true, silently. This
includes absent deletes in either direction. Saved forward replay may also skip
the application mutation lambda entirely. Consequently, required external side
effects must not depend on that lambda executing on every recovery attempt.
Use ordinary table APIs only for work intentionally outside the saga journal.

There is a current distinction between a null table-operation callback and a
missing row detected earlier by forward saga preparation/replay: the latter
uses the framework's `OpResult::Missing` failure path and deactivates the DB.
The non-null callback guarantee does not imply every lookup/storage failure is
converted to orderly application rollback. In particular, validate application
preconditions explicitly when they must produce an ordinary business failure.

### The completion contract

Treat each supplied completion as a single-use continuation. Complete or transfer
ownership of it on every application path; dropping it during a live run can
strand the saga and prevent graceful stop. Never invoke copies twice. Do not
throw across the callback boundary.

| Direction / result | Application obligation and runner action |
| --- | --- |
| Forward `complete(true)` | Call only after the step's intended effect has committed, or a legitimate no-op has succeeded. Runner advances to the next step. |
| Forward `complete(false)` | The failed step must leave no effect requiring compensation. The runner records the failed step in the main intent, deletes any intent for that step, then reverses earlier steps in descending order. |
| Reverse `complete(true)` | Compensation, including an already-compensated no-op, has succeeded. Runner deletes the original forward step intent before moving to the preceding step. |
| Reverse `complete(false)` | Intentional abandonment after the application's best cleanup effort. Runner logs the saga type/ID/step at `Error`, stops processing that saga without calling its terminal completion, retains its remaining journal records, and continues other work. The application owns any remaining cleanup. |

Call `complete(bool(row->commit()))` after the mutation, as the final use of the
definition/continuation in that callback. Completion can advance execution and
release ownership; do not access `this`, `saga`, or the moved completion afterward.
The phase remains pending until its completion callback runs.

Do not report forward false after a committed effect that still needs undoing.
Abort uncommitted mutations or finish your own cleanup first. Keep compensation
silently idempotent. An absent reverse delete is handled automatically, but
inverse updates such as adding back a debit need application reasoning about
concurrent changes and crash/retry behavior. Persist any data needed to restore
state in the original saga payload; mutating the in-memory definition does not
automatically resave that payload. The framework does not journal arbitrary
network calls or provide exactly-once external effects.

The declared table and operation describe the forward mutation. Use that table,
the correct shard, and one journaled mutation per expanded forward invocation.
Do not yield between entering its mutation callback and commit. Asynchronous
reads/preparation may precede the operation; completion must remain owned
throughout.

### Submission and terminal outcome

```c++
ZmRef<ZdbAnySaga> request =
  new BalanceTransfer{transferID, fromID, toID, amount};
ZuTime deadline = Zm::now(30); // absolute time, 30 seconds from now
bool queued = db->saga(shard, sagaID, ZuMv(request),
  [](bool admitted) { /* admission result */ },
  [](bool success) { /* terminal result for this live submission */ },
  deadline); // omit the final argument or pass {} for no deadline
```

`sagaID` identifies the intent within its saga type; it is separate from payload
identifiers. The submission `shard` locates the main intent and need not be the
shard of each target mutation. Choose IDs and duplicate-request policy at the
application level.

The optional final argument is an absolute `ZuTime` deadline persisted in the
main saga row. Its sentinel null value means the saga never expires. A caller
may derive the value once from its initial submission time and a configured
interval, but must not pass or persist a relative interval or renew the deadline
on retry. The deadline does not gate initial submission or its live forward
execution.
Passing zero or another already-expired non-null time is valid and makes the
saga one-shot: it runs normally when submitted, but cannot replay forward after
a restart. During activation recovery, an expired unfinished saga enters
rollback without running later forward business steps. Zdb reconciles the last
journaled effect, removes an unapplied last intent where necessary, and
compensates only the applied prefix. If the terminal effect was already applied,
recovery performs terminal journal cleanup without rerunning that business
effect.

- Immediate `false`: the call could not queue; neither callback runs.
- `submit(false)`: asynchronous admission rejection; terminal completion does not
  run. Examples include an inactive/unconfigured DB, invalid shard, or invalid
  saga object.
- `submit(true)`: the main intent was locally committed and accepted for
  execution. Like row commit, this does not acknowledge completion of either
  replication or a write to local persistent storage.
- Application `complete(true)`: final forward success followed by normal journal
  cleanup.
- Application `complete(false)`: forward failure followed by all necessary
  successful compensation and terminal cleanup. The DB remains available.

Submission and terminal callbacks run on the DB thread after the associated
internal state changes. They must return promptly and must not throw. Their types
are templated, decay-owned at the asynchronous boundary, and moved through the
continuation chain; move-only callables are supported. Keep captures small. The
callbacks are not stored in DB-wide handlers or persisted.

If activation changes while admission is in flight, `submit(false)` can arrive
after the intent has already committed; that intent is left for recovery. Thus
an admission failure during failover is not proof that no durable request exists.
Reconcile by application identity before blindly retrying. Likewise, a state
change triggered by `submit(true)` can defer execution to recovery.

The live run has at most one terminal notification. A crash, deactivation, or
internal storage/invariant failure can abandon its continuation without delivering
one. Reverse `complete(false)` explicitly guarantees no terminal notification;
recovered execution uses a no-op application completion. Applications must
reconcile interrupted requests from durable application state. Internal failure
is not reported as orderly `complete(false)`.

### Recovery and rollback persistence

The internal `saga` table holds serialized intents, `saga_step` holds expanded
forward-step intents and target update numbers (UNs), and `saga_type` records
declared phase metadata. Their namespace is distinct from application tables.
Catalog validation checks compatible definitions at activation; keep type IDs,
phase ordering, repeat flags, operation/table metadata, and payload decoding
compatible with outstanding intents. Changing the catalog is not a migration for
already-persisted work.

When forward recovery is selected, recorded UNs let it execute or skip mutations
without blindly repeating an effect. Recovery finishes before application
`upFn`; malformed intents, incompatible metadata, or replay that cannot make
progress fail activation. Reads may run again even when a mutation body is
skipped.

On forward failure the runner sets `saga.rollback` to the failed expanded
step ordinal plus one before deleting that step's intent or compensating any
earlier step. Recovery honors this marker regardless of the deadline. It
discards any surviving intent for the failed step and compensates the remaining
earlier effects in reverse order. A zero marker leaves the usual forward replay
and deadline rules in effect.

Reverse operations use ordinary table mutations and reserve no saga UNs.
After each successful compensation the runner deletes the original step
intent. Recovery skips steps whose intents have already been deleted. A crash
between compensation and intent deletion can repeat that compensation, so
reverse operations must remain idempotent. Once rollback finishes, the runner
deletes the main intent. Forward success deletes the main intent first and
then cleans up the remaining step intents.

Reverse `complete(false)` leaves the main intent and outstanding step intents
in the journal. Zdb releases the in-memory run and recovery reservations so
unrelated work can continue. Operators can repair the cause of the failure
before the next activation resumes compensation.

### Durable transmission intents

A saga action can complete by persisting an intent for independent processing.
For example, a journaled table mutation can record a message to be transmitted
by an application-owned worker. The action's success then means that the
transmission obligation has been recorded, not that the remote effect has
completed. This requires a recovery path that processes the transmission intent
independently of the parent saga. The local commit and durability distinction
in the submission contract still applies.

Zdb adopts the durability posture that successful replication is as good as
writing to local persistent storage. Either satisfies the framework's durability
posture for a transmission intent; both are not required.

Recover transmission intents for idempotent resend or requeue, using stable message identities
and receiver-side duplicate handling. Include the parent saga identity, action
ID, and enough data to send the message again. Store the action ID explicitly
when it cannot be inferred unambiguously: multiple ledger updates in one saga,
for example, need distinct identities. A FIX message identity can include its
session and sequence number; other transports need their own stable identity
and replay rules.

Maintain a persistent, write-through-cached index from message identity to its
transmission record so resend requests can find the payload. Store the payload
directly, or reconstruct it from retained saga/action data. Reconstruction must
remain possible after normal saga journal cleanup; do not depend on the internal
main intent surviving completion. Retain transmission records during recovery
so the resend index can be rebuilt.

Protocol replay and application-level resend may have different identities and
duplicate indicators. Retention must cover the applicable acknowledgement,
session-reset, and replay-window rules; saga completion alone does not establish
that a message can no longer be requested again. Delete transmission intents
only after both saga completion and the end of any resend obligation, such as
a receiver's durable acknowledgement or expiry of the agreed retention window.
Perform this garbage collection incrementally in a background worker.

Transmission timing, workers, resend indices, retention policy, and remote deduplication
are application responsibilities. Coordinate worker visibility with rollback:
compensating a local intent cannot retract an already-observed remote effect.
The completion and recovery contracts above govern the journaled mutation;
they do not supply an atomic transaction with the remote receiver.

### Example: exchange trade workflow

A trade can aggregate ledger mutations and notification intents for both sides:

| Actions | Participants / effects |
| --- | --- |
| Settle balances | Buyer and seller base/quote credits or debits, plus commission debits |
| Record trade notifications | Buyer fill, seller fill, and trade broadcast |
| Allocate commissions | Referral and exchange commission credits for each side |
| Record balance notifications | Buyer and seller base, quote, commission, and referral commission balances; exchange balance |

Give each ledger mutation and transmission intent its own action identity, even
when several affect the same account or use the same message format. Encode
required ordering in the saga phases and persisted payload, and define
compensation for each completed mutation. Recording a notification intent and
delivering it are separate events; decide when each notification may become
visible relative to settlement and compensation. Repeated phases can expand
participant-specific work using the stable iteration mapping described above.

## Replication and activation

Zdb organizes configured hosts into a chain from leader to followers. Election
considers recovered database state, active status, and configured priority.
Recovery loads backing-store state and, where needed, catches up from the leader.
Replication is asynchronous and includes mutation ordering metadata and commit
messages. Do not infer quorum acknowledgment or synchronous consistency from
the RAFT-like election mechanism.

For multiple hosts, configure a distinct `hostID` per process and the same host
set with `ip`, `port`, and `priority`; use consistent table definitions, saga
bundles, and shard mappings. `standalone: true` is only valid for a single-host
configuration. DB options include `heartbeatFreq`, `heartbeatTimeout`,
`reconnectFreq`, and `electionTimeout` (seconds), plus `nAccepts`.
See [zdbsagareptest.cc](itest/zdbsagareptest.cc) for a complete two-host setup.

The application serves leader-owned work only between activation and deactivation.
Saga epoch checks discard stale continuations. Applications own coordination
with external services and the visibility of intermediate saga effects.

## Backend stores

Use `Decimal` and `DecimalVec` for exact values in application schemas.
Scalars, vector elements, and keys use the signed 128-bit mantissa with
implicit scale 18. The same numeric value sorts identically in memory,
SQLite, and PostgreSQL. Recreate stores and regenerate bindings when
migrating fields declared with the former variable-scale type.

Pass an explicit `ZmRef<Zdb_::Store>` to `init()` or omit it and configure
`store.module` to load a module exporting the `ZdbStore` entry point. `store.preload`
controls module preloading. A `store` configuration object is required even when
passing an explicit store instance.

The standard environment-variable convention for loadable stores is:

- `ZDB_MODULE`: module path used for `store.module`, for example
  `/opt/z/lib/libZdbPQ.so` for an SDK installed under `/opt/z`.
- `ZDB_CONNECT`: backend connection string used for `store.connect`, for
  example `host=/tmp dbname=test` for PostgreSQL.

`Zdb` does not read these variables itself; the application maps them into its
configuration. The PostgreSQL integration programs accept `--module`/`-m` and
`--connect`/`-c`, using `ZDB_MODULE` and `ZDB_CONNECT` as their respective
defaults.

### In-memory

`ZdbMem::Store` from `<zof/ZdbMemStore.hh>` is useful for tests and embedded
applications that do not require disk persistence. Supply `store.thread` and pass
`new ZdbMem::Store{}` via a `ZmRef`. Process loss loses that store's data; replication
can preserve copies only on surviving hosts. Do not confuse a test store that
preserves state across simulated restarts with persistence across process death.

### PostgreSQL

`ZdbPQ::Store` lives in [zdb_pq](../zdb_pq/). Its configuration requires `thread`
and a libpq `connect` string; `replicated` defaults to false. It uses prepared
statements and binary I/O. Install the PostgreSQL extensions required by the
types in use, including the project's custom types and `pguint` where applicable;
the type mapping is documented in [ZdbPQ.hh](../zdb_pq/src/ZdbPQ.hh).

```text
store: {
  module: "/path/to/libZdbPQ.so",
  thread: store,
  connect: "host=localhost dbname=app user=app",
  replicated: false
}
```

When `replicated: true`, the backend is declaring that storage replication is
provided externally; Zdb changes follower persistence behavior accordingly.
Enable this only when the backend deployment actually supplies that contract.
This flag does not configure PostgreSQL replication or make application commits
synchronous. PostgreSQL integration tests require `ZDB_MODULE` and `ZDB_CONNECT`;
see [zdbsagatest.cc](../zdb_pq/itest/zdbsagatest.cc).

### SQLite

`ZdbSL::Store` lives in [zdb_sl](../zdb_sl/). It provides local
persistent storage in a SQLite WAL database using one configured isolated
store thread. Its configuration requires `thread` and `connect` (the file
path); `synchronous` defaults to `NORMAL` and also accepts `FULL` and `OFF`.
The backend does not perform replication. It reports that capability to Zdb,
which performs replication when directed by the application configuration.
See [the SQLite backend documentation](../zdb_sl/README.md) for schema,
type encoding, inspection, backup, and test details.

### Implementing a store

Implement `Store` and `StoreTbl` in [ZdbStore.hh](src/ZdbStore.hh). The contract
includes synchronous `init`/`final`, asynchronous start/stop and table open/close,
count/select/find, recovery by shard/UN, and idempotent writes with completion.
Respect write/query queue ordering, internal table namespaces, schemas, and buffer
ownership. `InitData::replicated` advertises externally replicated storage.

On open, return row count, per-shard last UNs, and the table's last sequence number
(SN), including trailing deletes. Preserve deletion high-water marks even when
the table becomes empty; the interface describes the most-recent-deletes metadata
needed for this. Writes must retain the replication buffer until their commit
callback and report errors through the prescribed result/failure paths. Close and
stop must finish pending work and emit its callbacks before completing, so the
DB's final shard drain can safely release tables.

## Examples and verification

- [example/zdbsaga.cc](example/zdbsaga.cc): standalone two-shard balance transfer,
  full lifecycle, ordinary row operations, saga setup and submission.
- [test/ZdbSagaTest.cc](test/ZdbSagaTest.cc): admission, rollback, callback lifetime,
  catalog validation, replay, and interruption cases.
- [itest/zdbsagareptest.cc](itest/zdbsagareptest.cc): replica promotion and saga
  recovery; [integration-test notes](itest/README.md).
- [../zdb_pq/itest/zdbsagatest.cc](../zdb_pq/itest/zdbsagatest.cc): persistent backend
  restart/reconnect and saga recovery scenarios.

For debugging or memory checks, pass the executable from the configured
build tree's `bin/` directory directly to `gdb` or `valgrind`.
## Repair2 performance fixture

The `bench/` directory contains a shared workload header used by the existing
`test/ZdbSagaTest --repair-bench` mode. It has no separate library or build
framework. See [bench/README.md](bench/README.md) for measurement scope and the
matched-schema HEAD comparator.

Saga definition save returns the native codec error code. A serialization error
rejects submission through the existing submission callback, without throwing or
writing a journal row. `ZdbSagaTest` includes a missing-required-field admission
fixture for this path; existing exceptions from application code retain their
established handling.

`test/ZdbRepairTest.hh` supplies the supported-column conversion fixture shared
by `test/ZdbSagaTest` and `../zdb_pq/itest/zdbpqtest`. It covers native Float32
scalars/vectors and CStringVec with double/StringVec controls, defaults,
empty/single/multiple elements, primary/secondary keys, selection, updates,
recovery, reopen and deletion. Run `make -C zdb/test test` and
`make -C zdb_pq/itest test` from the repository root; the latter requires the
disposable postgres database, extensions, `ZDB_MODULE` and `ZDB_CONNECT`
described above.

The same header also supplies the native Float32/CStringVec saga fixture used by
`ZdbSagaTest` and both stores’ `zdbsagatest` integration programs. It covers
forward insert/update, compensation, mutable Float32 secondary keys, uncached
selection, deletion and journal cleanup. Run both store integration targets with
their documented disposable database setup. The data-store fixture additionally
checks parameter-size failure callbacks with synthetic length words. It runs
each invalid write in a separate store run, confirms rejection of the next
valid write, and restarts the same handles before executing the successful saga.

The shared native-field saga fixture also has controlled restart variants: it
pauses after updating Float32/CStringVec fields, fails/stops the DB, reinitializes
and checks replay success or compensation, cold row decoding and journal cleanup.
These variants are registered in the existing memory and both store saga programs.
They are distinct from separate-process crash fixtures. The parameter
callback fixture checks the backend's size-policy diagnostic.


Network buffer ownership
------------------------

The DB owns a dedicated receive allocator and heartbeat transmit allocator,
registers both with its multiplexer, and passes its receive allocator explicitly
to replication listeners and connections. Received database frame metadata lives
in a typed database buffer retaining the original payload without a copy.
Each table instance owns separate typed transmit allocator callbacks for every
producer shard and for its store; ADL `ZdbBufSize` and `ZdbBufHeapID` policies
continue to select row allocation. Local builders use an application allocator.

`IOBufAllocFn` retains the callback's ownership and exposes a borrowed allocator
handle for registration with the table's multiplexer. `tableBufAllocFn<T>()`
records that handle automatically. A custom network callback must retain its
allocator and record the same handle with `fn.allocator(ptr)`; ordinary local
callbacks leave it null. Buffer allocation and release do not acquire allocator
references.

Finalize typed DB record builders with `saveHdr(builder, owner)`. It prepends
the wire header before replication and store work share the original buffer.
The database buffer's current `skip`/`length` identify its complete message. Each connection sends an independent
transmit descriptor retaining that source buffer, with its own cursor and queue
links. Forwarding a received frame retains the original payload and uses the
DB's registered transmit allocator without copying payload bytes.
Recovery copies preserve this canonical span and its alignment when changing
the replication discriminator.

Initialize the DB, tables and sagas before the multiplexer allocates its pools
or starts. Stop and restart the DB using its existing handles. A replacement
that requests new handles needs a fresh multiplexer with its registry open.
Await database stop before finalizing tables and the DB. Release retained
network frames before the owning multiplexer is destroyed.
