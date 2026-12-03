# qir results tracking


## Sessions

- **2026-11-09 18:43:01** — Decide whether to ignore qir-results. No. `zhttp/interop/testdata/qir-results/` contains checked-in test fixtures used by `qir-script-test.sh` and listed in `Makefile.am`. Generated runs belong in `zhttp/interop/qir-results/`, which is already ignored. Committed as `6e822fbc` — `zhttp: add QIR results fixture`. Only the fixture JSON was included. JSON validation and whitespace checks passed.
