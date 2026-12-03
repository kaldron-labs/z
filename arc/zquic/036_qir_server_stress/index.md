# qir server stress


## Sessions

- [2026-11-28 22-03-51](../../../transcripts/rollout-2026-11-28T22-03-51-01a2242f-a2db-7631-8c4f-0be7880316da.jsonl) — Report status. The current QIR image passed all four requested Zquic server cells, and a directed repeat passed them again. `make -C zquic/test -j8 test` passed all 295 tests; Valgrind reported zero memory errors in `ZquicLogTest`. Earlier QIR logs show intermittent server exit 139 on the qlog writer thread. Its root cause remains unverified, so I have made no repair or rebuild. A further directed stress run is active with core collection enabled. The goal remains active.
