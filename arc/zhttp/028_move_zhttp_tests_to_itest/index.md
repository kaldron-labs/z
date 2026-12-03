# move zhttp tests to itest


## Sessions

- **2026-11-19 14:07:41** — Move zhttp tests to itest. Moved five C++ tests, two shell tests, and their fixtures from `zhttp/interop` to `zhttp/itest`. Updated the build order and documentation so `make -C zhttp/itest test` runs the relocated tests. The QIR endpoint and runner tooling stay in `zhttp/interop`. The Zhttp test move is committed as `416046da7`. `main` is two commits ahead of `origin/main`, and unrelated changes remain in the working tree. No tests were rerun.
