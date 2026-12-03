# qir server stress


## Sessions

- **2026-11-28 22:03:51** — Report status. The current QIR image passed all four requested Zquic server cells, and a directed repeat passed them again. `make -C zquic/test -j8 test` passed all 295 tests; Valgrind reported zero memory errors in `ZquicLogTest`. Earlier QIR logs show intermittent server exit 139 on the qlog writer thread. Its root cause remains unverified, so I have made no repair or rebuild. A further directed stress run is active with core collection enabled. The goal remains active.
