# qlog review


## Sessions

- **2026-11-17 20:00:19** — It has some debugging value, but the current tests don’t need it except to test the logger itself. I’d lean toward removing it. Fixed. Commit `6a1dbab7` removed control free-count telemetry from the utility but left the interop checker expecting `control=free/total`. Updated the checker and documentation within `zutcp` to use the current drain contract. All 36 kernel interop cases now pass.
