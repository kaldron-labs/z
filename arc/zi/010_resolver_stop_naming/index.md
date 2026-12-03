# resolver stop naming


## Sessions

- **2026-10-18 11:30:26** — Explain ZiResolver stopSync naming. It appears to be a naming choice to make blocking explicit, not a technical requirement. `stopSync()` simply wraps `stop(StopFn)` in `ZmBlock` and waits for completion. The header warns against waiting from resolver callbacks. A plain overload would be unambiguous: ```cpp static void stop(ZiEvent::StopFn); // asynchronous static ZiEvent::StopResult stop(); // waits ``` There’s no implementation reason to require the `Sync` suffix. Overloading `stop` is reasonable; the blocking restriction should remain documented. The same applies to `startSync()`.
