# rename zimxbackend uring


## Sessions

- [2026-11-02 17-14-29](../../../transcripts/rollout-2026-11-02T17-14-29-01a19d41-5ed0-7c31-9bb3-cefff4462290.jsonl) — Rename ZiMxBackend::Uring. Renamed `ZiMxBackend::Uring` to `ZiMxBackend::URing` in the enum, implementation, tests, and the `uring.md` and `side.md` docs. I did not run tests. Removed the `Node_` template parameter from `ZmList`; `Node` is now always derived from `T` and `NTP`. Updated the derivation macros, the `ZmTest` explicit-`Impl` use, and `WorkList` in `ZgrpcEndpoint.hh`. I didn’t build or run tests. The working tree already contained many unrelated changes, which I left untouched.
