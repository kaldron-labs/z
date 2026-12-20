# Block recovery checks

On 2026-12-20 I exercised the staged [block save](../../../zdf_db/src/ZdfDBColumn.cc)
with the clang-debug settings, an isolated copy of the changed objects,
and the SQLite plugin from that build. The
[persistence fixture](../../../zdf_db/itest/zdfpersistencetest.cc) uses
fresh processes. The separate experiments below used temporary SQLite
databases. Neither experiment killed a live process.

## Results

`replay-seed` leaves four float series at 0, 5, 9 and 10 values. A
separate frame holds two timestamps and one price after an interrupted
rank-zero insertion. `replay-resume` submits the ten float positions
twice, compares their values, and withholds positional replay for
the interrupted insertion.

I captured a consistent prefix of SQLite changes immediately before the
first payload insert and, in a separate run, before the first payload
update. Each time I restored the affected tables and restarted with
`keys`, a phase that activates Zdb without opening the replay frame.
The rollback used the registered phase tables.

| Cut | Float header counts before activation | After activation | After replay |
| --- | --- | --- | --- |
| Before first payload insert | 10, 10, 10, 10 | absent, 5, 9, 10 | 10, 10, 10, 10 |
| Before first payload update | 10, 10, 10, 10 | 10, 5, 9, 10 | 10, 10, 10, 10 |

In both runs the initial payloads for series two and three remained 11 and
19 bytes long through activation. The newly committed first payload
survived the second cut. Activation cleared both saga tables, and replay
passed the value comparison. This tests the ordered interruption model
in [the plan](plan.md#block-save-recovery).

**A selective write failure can break the ordered prefix assumption.**
In two more runs SQLite rejected only inserts or only updates of
`a_zdf.blk_data`. Other writes could continue. Zdb signalled failure and
the process exited unsuccessfully. With inserts rejected, later payload
updates reached storage while the first payload stayed absent. With
updates rejected, old payloads remained under updated headers and
journal deletions reached storage. In the first run of each rejection case all
four headers reported ten values after activation. A second run of the
insert rejection restored one update and still retained the unmatched
insert. In each case the next append failed.
A subsequent update number or a removed intent is insufficient evidence
that an earlier, selectively rejected write reached storage. The exact
journal rows left by this experiment depend on backend scheduling.
Applications need to establish that the backend preserved an ordered
prefix before relying on positional replay after storage failure. The
one-shot saga provides no repair for arbitrary gaps in persisted effects.

## Reproduction

Use the environment of the registered Zdf persistence test, including
`ZDB_MODULE` and `ZDF_LIBDIR`. From the checkout, run the following
Python 3 code against a build containing the replay phases. The snapshot
includes both journal tables, both affected block tables and the update
number metadata. The trigger runs inside the payload statement before it
changes the row. All writes are confined to disposable fixture databases.

```python
from pathlib import Path
import sqlite3
import subprocess
import tempfile

exe = Path("build/clang-debug/bin/ZdfPersistenceTest").resolve()
tables = ["a_zdf.blk_float", "a_zdf.blk_data", "i_saga", "i_saga_step", "zdbsl_mrd"]

def experiment(op, reject):
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "frame.sqlite"

        def phase(name):
            result = subprocess.run([exe, "--phase", name, path], timeout=60)
            print(op, reject, name, result.returncode)

        def inspect():
            db = sqlite3.connect(path)
            for query in [
                'SELECT series_i_d, count FROM "a_zdf.blk_float"',
                'SELECT series_i_d, length(buf) FROM "a_zdf.blk_data"',
                'SELECT type, hex(id) FROM i_saga',
                'SELECT type, step, hex(un) FROM i_saga_step',
            ]:
                print(query, list(db.execute(query)))
            db.close()

        phase("replay-seed")
        db = sqlite3.connect(path)
        if reject:
            body = """BEGIN SELECT RAISE(ABORT, 'simulated payload failure'); END"""
        else:
            for t in tables:
                db.execute(f'CREATE TABLE "snap_{t}" AS SELECT * FROM "{t}" WHERE 0')
            body = "WHEN (SELECT count(*) FROM snap_i_saga)=0 BEGIN "
            for t in tables:
                body += f'INSERT INTO "snap_{t}" SELECT * FROM "{t}";'
            body += " END"
        db.execute(f'CREATE TRIGGER cut BEFORE {op} ON "a_zdf.blk_data" {body}')
        db.commit()
        db.close()
        phase("replay-resume")
        db = sqlite3.connect(path)
        db.execute("DROP TRIGGER cut")
        if not reject:
            for t in tables:
                db.execute(f'DELETE FROM "{t}"')
                db.execute(f'INSERT INTO "{t}" SELECT * FROM "snap_{t}"')
                db.execute(f'DROP TABLE "snap_{t}"')
        db.commit()
        db.close()
        inspect()
        phase("keys")
        inspect()
        phase("replay-resume")
        inspect()

for reject in [False, True]:
    for operation in ["INSERT", "UPDATE"]:
        experiment(operation, reject)
```

## Local stop ordering

I reproduced a live race in the missing-header rollover case. Once in
100 repetitions, stop reported success before the earlier rollover's
failure arrived. Waiting for the tail alone is insufficient. Runs that
span rollover now share a stop owner across the outstanding saves.
Destroying the last owner on the series shard completes stop. A writer
saving only its final tail needs no extra allocation.

The [regression case](../../../zdf_db/test/ZdfOpenFailureTest.cc) releases
16 terminal callbacks in reverse order. The tail succeeds and the
first rollover fails last. The check requires no early stop, one
writer error, one stop completion and one release per payload pin.
An isolated stress run of 100 iterations of concurrent saves, missing
header, missing header at rollover and backend rejection passed all
400 cases with the shared owner.

## Index ownership and verification

`scripts/zverify` flagged the base order of
[`BlockIndex`](../../../zdf_db/src/ZdfDBColumn.hh#L547). Its related location
points to [`ZfSchemaData::Index`](../../../zf/src/ZfStruct.hh#L4596),
a nested hash wrapper which inherits `ZmHeap`. The declaration here
uses `Zdf::Index`. The [queue macro](../../../zm/src/ZmPQueue.hh#L1817)
and [`ZuDerive`](../../../zu/src/ZuDerive.hh#L61) generate a class
derived from [`ZmPQueue`](../../../zm/src/ZmPQueue.hh#L313). The
queue inherits [node operations](../../../zm/src/ZmNodeFn.hh#L22) and
[disabled statistics](../../../zm/src/ZmPQueue.hh#L290). Its node
references manage the index pages. The enclosing queue owner receives
its own reference count from `ZmObject`.

Clang accepted these assertions in a separate syntax check with the
clang-debug ZdfSeries flags and staged headers.

```cpp
#include <zof/ZdfStore.hh>

static_assert(!ZuObjectTraits<Zdf::Index>::IsObject);
static_assert(ZuObjectTraits<Zdf::IndexBlk>::IsObject);
static_assert(ZuObjectTraits<Zdf::BlockIndex>::IsObject);
static_assert(!__is_base_of(ZmObject, Zdf::Index));
static_assert(!__is_base_of(ZuObject, Zdf::Index));
static_assert(__is_base_of(ZmObject, Zdf::BlockIndex));
static_assert(__is_base_of(ZmHeap<Zdf::BlockIndex>, Zdf::BlockIndex));
```

I retained the [required order](../../../docs/cpp.md#base-class-order)
of heap, reference count and queue. The checker report is a false
positive caused by resolving the other `Index` type.
