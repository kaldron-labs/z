# zumd allocation defects

The original observation showed high allocation rates despite low concurrent
use. The peak column records the reported global heap peak.

| Heap | Reported allocations per second | Reported peak | Repair |
| --- | ---: | ---: | --- |
| `Ztc.App.Frame` | 640 | 8 | The publisher builds telemetry and control replies in worker-owned storage and copies the resulting span into the ring. Request handoffs and stored alerts retain owned frames. |
| `Zdb.Threads` | 1 | 2 | The publisher resets reused DB rows while preserving their thread-vector capacity. Each capture still owns its thread names. |
| `Ztc.App.*Samples` | 1 | 1 | Each telemetry group retains one idle snapshot with reusable array capacity. |
| `Ztc.App.Pending` and `Ztc.App.PendingIdx` | >8 each | | Pending snapshots are intrusive index nodes. Finishing or cancelling a snapshot returns it to the group's idle slot when that slot is empty. |
| `ZmScheduler.Fn` | >8 | | Small trivial captures fit in the deferred callable. The publisher leaves an armed timer in place when the earliest deadline stays the same. |

[Publisher](../../../ztc/src/ZtcApp.cc) ·
[Deferred callable](../../../zm/src/ZmRingFn.hh)

## Heap identifiers

- `ZmRBTree` had 3,429 reported allocations. The default ID did not identify
  its owner. The production tree declarations found with the default ID in
  the daemon's dependency path now have IDs for directory entries, Windows drive
  lookups and debug reference tracking. A directory iteration probe registered
  `ZmRBTree` on the baseline and `ZiGlob.Entries` after the repair. The Linux
  SQLite publisher fixture did not reproduce the original 3,429 allocations.
  [Directory entries](../../../zi/src/ZiGlob.hh) ·
  [Windows drive lookups](../../../zi/src/ZiFile.cc) ·
  [Debug reference tracking](../../../zm/src/ZmObjectDebug.cc)
- `ZtArray` had more than 150 reported allocations. Startup stack traces
  attributed the generic arrays in the SQLite fixture to Zdb table caches,
  table allocators and the per-shard update numbers returned by a store on
  open. Those allocations now have `Zdb.Table.*` and `Zdb.Store.OpenUN` IDs.
  [Table storage](../../../zdb/src/Zdb.hh) ·
  [Store open result](../../../zdb/src/ZdbStore.hh)
- `ZtBitmap` startup traces led to the action bitmaps constructed during Zum
  role bootstrap. Zum now uses `Zum.Actions` for action bitmaps across
  bootstrap, persisted rows and runtime authorization. The bitmap retains
  its `Zf.Bitmap` wire representation.
  [Action bitmap type](../../../zum/src/ZumTypes.hh) ·
  [FlatBuffers mapping](../../../zfb/src/Zfb.hh)

## Verification

A Linux Clang Debug comparison ran isolated SQLite-backed `zumd` processes
with one 1,000 ms subscription per non-alert telemetry group. The client
verified the encoded DB thread name and used heap telemetry from the third
and eighth heap snapshots to calculate `globalHeapAllocs` deltas. It
received 985 heap frames before the repair and 995 after it over the measured
window, with five DB samples in both runs.

| Heap | Baseline delta | Repaired delta |
| --- | ---: | ---: |
| `Ztc.App.Frame` | 2,365 | 0 |
| `Zdb.Threads` | 5 | 0 |
| `Ztc.App.*Samples` | 5 per active sample heap | 0 |
| `Ztc.App.Pending` | 40 | 0 |
| `Ztc.App.PendingIdx` | 40 | Heap removed |
| `ZmScheduler.Fn` | 49 | No heap registered |

Heap telemetry showed 176 allocations under the generic `ZtArray` ID and two
under `ZtBitmap` in the baseline. The repaired process published the named
Zdb array heaps and two allocations under `Zum.Actions`.

The 14 selected CTest entries passed, including publisher startup, cluster
promotion and demotion, ring reclamation, SQLite restart, alert replay,
database telemetry, and Zum authorization, OAuth and JWT checks. Eight
scheduler, callable, bitmap and FlatBuffers tests passed under
AddressSanitizer. Valgrind reported zero memory errors and zero definitely or
indirectly lost bytes in `ZtcAppTest`. The change verifier passed.

The repaired daemon reopened a database bootstrapped by the baseline daemon.
Both persisted role action bitmaps had identical bytes after reopening.

[Publisher regression](../../../ztc/test/ZtcAppTest.cc) ·
[Deferred callable regression](../../../zm/test/ZmRingFnTest.cc)
