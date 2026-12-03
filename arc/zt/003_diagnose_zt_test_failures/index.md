# diagnose zt test failures


## Sessions

- **2026-10-17 16:13:33** — Diagnose zt test failures. `make -C zt/test test` fails only in `ZtDateTest`, subtest 3: the summer UK offset check. The winter check and the other 16 test programs pass. The test asks `Zt::tzOffset` to use the timezone name `GB`, then expects a one-hour summer offset. Committed as `16e22b17` (`zt: fix timezone test fallback`). Only `zt/test/ZtDateTest.cc` was included; the other working tree changes remain untouched.
