# zumd defects and concerns

- `Ztc.App.Frame` sustains 640 allocations per second !!!
  - global peak is only 8
  - this is highly concerning
- `Zdb.Threads` sustains 1 allocation per second
  - peak is only 2
  - frequent repeated allocation and freeing is concerning
- `Ztc.App.*Samples` sustain 1 allocation per second
  - peak is only 1
  - frequent repeated allocation and freeing is concerning
- `Ztc.App.Pending` and `Ztc.App.PendingIdx` sustain >8 allocations per second
  - this is concerning
- `ZmScheduler.Fn` sustains >8 allocations per second
  - this is concerning

## anonymous allocations

these allocations need heap identifiers

- `ZmRBTree`
  - 3429 allocations
- `ZtArray`
  - 150+ allocations
- `ZtBitmap`
