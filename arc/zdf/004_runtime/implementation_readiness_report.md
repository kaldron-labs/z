# Zdf runtime schemas · Implementation readiness

**Stage 9, round 2 · 2026-12-15 · Changes needed before implementation**

The two row layouts work with the current Zf API. A Clang Debug probe copied
`X{1.0, 2.0}` through a saved and restored factory into a runtime tuple
and back into a native `X`. The main blocker remains the order in which
pending opens observe database failure. Two further probes exposed a
compile failure in the time fixtures and a silent type change on corrupt
input.

This review covers the [detailed plan](plan.md#detailed-implementation-plan),
lines 690–1177. Earlier sections supply context. The three independent
reviews examined commit `fe27566e3`. The checks below also cover the
subsequent working tree change that removes formatting from factory
metadata. The [first review](implementation_readiness_report_1.md)
records the earlier plan.

## Blocker

### 1. Order open completion behind database failure

Steps 2, 5, 9 and 18 · lines 769–772, 823–843, 919–925, 1107–1115

A failed [lookup](../../../zdb/src/Zdb.cc#L2171-L2179) deactivates the
database and returns an empty result. A failed
[scan](../../../zdb/src/Zdb.hh#L2411-L2423) queues failure handling and
sends the normal end marker. The [startup ID scan](../../../zdf_db/src/ZdfDBStore.cc#L98-L120)
or [block index scan](../../../zdf_db/src/ZdfDBColumn.hh#L659-L689) could
publish incomplete state. An upgrade could save the wrong start offset.
Stopping admission leaves these callbacks in flight.

Give each Store activation an identity that the down callback invalidates.
Order scan completion behind queued failure handling on the database worker.
Check the activation on the owner shard before mutation or publication.
Settle each active and queued request once and release its claim before
draining. Keep Zdb's callbacks unchanged.

Extend [FaultTbl](../../../zdf_db/test/ZdfColumnTest.cc#L73-L102) to inject
backend errors for all three paths with separate database and shard workers.
Include a queued request and late completion. Require one failure per open,
no inserts or changed starts, no restart and a clean drain. Exercise a
normal miss separately.

*readiness-2-1, codebase-2-1, style-2-2*

## Major findings

### 2. Replace the Zf implementation task with checks of the existing API

Milestones 1 and 3 · lines 713–742, 1137–1140

The [typed builder](../../../zf/src/ZfTuple.hh#L372-L380) delegates to
the [span builder](../../../zf/src/ZfTuple.cc#L97-L157). Keep the native
schema for allocation, access and destruction of native rows. Finish
the portable definition before saving it. A key-only open uses the
restored factory for tuple allocation. Test the same facet both ways,
including source destruction, alias ownership and shared nested schemas.

Remove the instructions to preserve formatting and share format conversion.
The [reflected fields](../../../zf/src/ZfFactoryData.hh#L100-L135) keep
storage precision, defaults and ranges. The
[tests](../../../zf/test/ZfTupleTest.cc#L691-L750) check that native
and JSON records omit presentation settings. The probe's three-field
native record shrank from 1,256 to 641 bytes. Keep the compatibility
test that changes only the application's formatting.

The codebase reviewer rated this a blocker. The working API makes it
a plan correction that can accompany the first milestone.

*readiness-2-6, codebase-2-2, style-2-1*

### 3. State the input contract for nested schemas

Steps 4–5 · lines 730–734, 835–837 · context at 390–396

All schemas must form a DAG. The span builder follows
`ZfVFieldUDT::schema` and rejects missing schemas and cycles during
conversion. A supplied finished factory bypasses that conversion.
[addUDT](../../../zf/src/ZfTuple.cc#L90-L95) expects a finished nested
factory and [save](../../../zf/src/ZfFactoryData.cc#L236-L258) visits
nested schemas recursively. Require callers to supply a valid DAG.
Specify how conversion errors reach the open callback even for an
ignored field in a definition being saved. A second graph traversal
for a valid factory is unnecessary.

*codebase-2-3*

### 4. Migrate the time defaults before instantiating native schemas

Steps 5, 7 and 17 · lines 837–838, 877–883, 1095–1105

Clang rejected the date-string defaults in
[HistoricalRow](../../../zdf_db/test/ZdfDBStoreTest.cc#L64-L70) and
[Frame](../../../zdf_db/test/ZdfFloatTest.cc#L74-L82). The
[old Store](../../../zdf_db/src/ZdfDBStore.hh#L136-L143) converted through
`ZuCSpan`. The [Zf constant getter](../../../zf/src/ZfStruct.hh#L2824-L2831)
cannot implicitly convert the literal's `ZuString` to `ZuTime`.

Probes using `Deflt<1546300800>` and `Deflt<1577836800>` compiled with
both builders and restored those exact seconds and zero nanoseconds
from slot 1. Use equivalent typed defaults in the fixtures. Keep separate
tests for an absent default, Unix zero and an explicit earliest time.

*Clang fixture probe*

### 5. Detect corrupt catalog text that scans completely

Steps 5 and 7 · lines 831–838, 885–895

Changing the second field's `type` key to `xype` preserved length.
The [scanner](../../../zf/src/ZfStruct.cc#L338-L363) skipped the unknown
key, consumed all 641 bytes and produced a finished three-field factory.
The [default index](../../../zf/src/ZfFactoryData.hh#L109) selected
`UInt32` for an `Int32` column. Both use the same physical table.
A key-only caller has no independent schema to compare.

Define an integrity check before accepting saved definitions. For example,
verify a checksum over the stored bytes and validate required fields.
Test this mutation with no supplied schema and require rejection before
any writes.

*Round 1 finding 5 reproduced against both versions of the metadata*

### 6. Check output writability on the bound schema

Steps 13 and 16 · lines 1003–1006, 1062–1067

A native getter-only field had `writable == false` and a callable
[no-op setter](../../../zf/src/ZfStruct.hh#L2459-L2461). The corresponding
factory field was writable. Check each selected native destination's
`writable` flag before starting any load. Verify the same field can supply
a write and can be read into the runtime tuple.

*codebase-2-5 · reproduced with a native and portable schema*

### 7. Check local commit acceptance and restore cached payloads

Steps 5 and 9 · lines 839–843, 921–925

A callback row allows an attempt. [commit()](../../../zdb/src/Zdb.hh#L1587-L1594)
can still return empty. [Abort](../../../zdb/src/Zdb.cc#L2438-L2484)
restores transaction metadata while the changed payload can remain cached.
The [component path](../../../zdf_db/src/ZdfDBStore.hh#L283-L291) ignores
the result. Check every catalog and component commit. On rejection restore
the old version, factory bytes and starts, stop further inserts and release
the queue once. Test a cached retry and a fresh reopen.

*readiness-2-3, codebase-2-4*

### 8. Decide when an active layout can change

Steps 6, 9 and 12 · lines 845–855, 910–925, 967–991

Both callers request 1.1. A find-only open exposes stored 1.0 and a
create then requests an extension. Serializing callbacks still leaves
the first handle live. Specify whether to reject the extension until
existing users drain, including the rule for a version change with no
added columns. Test both orders and a retry after release.

*readiness-2-2*

### 9. Define the first milestone's object read and ownership rules

Steps 4, 6, 7, 16 and 17 · lines 811–819, 845–855, 870–875, 1041–1071, 1099–1105

Step 7 needs native and tuple reads before step 16 defines delivery.
Move the minimum full-row operation, finite bounds, selection, validity
mask and result lifetime into milestone 1. A
[tuple borrows its schema](../../../zf/src/ZfTuple.hh#L48-L69). Keep
the frame alive through row destruction and direct operations. Specify
which operations each handle may [stop](../../../zdf_db/src/ZdfDBTable.hh#L961-L980).
Drop all handles during a held read, reopen the key and verify writer
exclusivity and eventual release. Stop one of two concurrent followers.

*readiness-2-4*

### 10. Define logical seek and search behavior before a column starts

Steps 11 and 16 · lines 956–965, 1052–1060, 1073–1082

[Direct readers](../../../zdf_db/src/ZdfDBColumn.hh#L1451-L1463) use null or
NaN for completion. Define whether [frame operations](../../../zdf_db/src/ZdfDBTable.hh#L944-L959)
clamp seeks or return explicitly tagged absence. Specify logical offsets
for search, repositioning, stop and resume. Test 98, 100 and 101 for a
column starting at 100.

*readiness-2-5*

### 11. Make persistence and validity tests executable

Steps 7, 8, 12, 17 and 20 · lines 857–904, 967–991, 1095–1102, 1137–1148

The multi-process SQLite chain meets the
[integration test criteria](../../../docs/build.md#module-layout). Register
a TAP driver under `zdf/itest` and include its CMake file in the file
list. Reconcile that with the single new source file in step 20.

The two doubles in `X` cannot exercise integer zero. Add an integer
series starting at 100 in a separate native layout. Check validity bits
at 99 and 100 in both layouts with a stored zero at 100. Repeat the
missing-value check with external time.

*codebase-2-6, style-2-3*

## Other open issues from round 1

| Major | Evidence and acceptance check |
| --- | --- |
| Numeric limits · steps 10 and 15 | [Rescaling](https://github.com/kaldron-labs/z/blob/f2f418fefa506c1309209f1faadd295d908ac3ab/zu/src/ZuFixed.hh#L86-L119), the [five-bit scale](../../../zdf_db/src/ZdfDBBlk.hh#L39-L50) and [signed deltas](../../../zdf_db/src/ZdfDBCompress.hh#L455-L483) need explicit bounds and rounding. Overflow the last column and verify unchanged tails and no notification. |
| Short search index · steps 11 and 16 | An unmatched index ending at 100 can start [replay](../../../zdf_db/src/ZdfDBTable.hh#L671-L689) of selected prices ending at 102. Match [batch behavior](../../../zdf_db/src/ZdfDBTable.hh#L783-L805) and specify catch-up and delivery after repair. |
| Purge evidence · step 12 | The 102-row fixture cannot cross the [512-block boundary](../../../zdf_db/src/ZdfDBColumn.hh#L366-L369). Force at least 513 blocks as in the [retention test](../../../zdf_db/test/ZdfTest.cc#L455-L479) and assert an advancing retained head. |

Step 15 now scopes unchanged storage to incompatible opens and unchanged
counts to conversion failures. This resolves round 1 finding 13. The
first handoff now names replay and live delivery. Finding 9 above covers
the remaining API and ownership questions.

## Nits

* **style-2-4** · lines 839–843, 933–936. Require stored component epochs
  to agree with the catalog. Ignore a differing caller proposal on reopen.
  Invoke the time provider once per valid attempt after checking the binding.
* **style-2-5** · lines 949–953, 1153–1158. Measure peak replay storage
  during replay, live allocations after drain and field lookups with a
  separate counter across rows.

## Review record

| Independent review | Standard | Status |
| --- | --- | --- |
| readiness | Implementation readiness | Completed · 6 findings |
| codebase | Implementation readiness against source | Completed · 6 findings |
| style | Clarity, precision and evidence | Completed · 5 findings |

All three reviewers used the same 48 workspace files in fresh contexts.
The IDs preserve all 17 findings after consolidation. Additional probes
used the Zf Clang Debug build with isolated fixture declarations. No Zdf
runtime build or backend fault injection was performed. The plan and
its approval status remain unchanged.
