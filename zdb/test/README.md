# Zdb unit tests

`ZdbFBTest` checks the native hash-backed DBState adapter against canonical
message readers and writers. It covers heartbeat serialization, wide sequence
numbers, receive-side merging, repeated loads, save filters, empty states and
absent states.
Run it from the configured build tree with `make -C zdb/test ZdbFBTest` and
`./zdb/test/ZdbFBTest`; it is also included in `make -C zdb/test test`.

`ZdbSagaTest` also covers ordinary updates. Its `ordinaryUpdate` cases check
that aborts invalidate retained rows, including pinned rows, and that lookups
recover committed values from pending writes and the store. They also check
secondary indexes when callbacks throw before or after commit.

The latched-failure cases hold the DB thread while the memory store processes
a failing write and its backlog. They check one error per request, rejection
across tables, and one application down callback. Separate cases cover a
store-originated notification, a core-only failure, a late table-open result,
an interrupted election, and a close error. The fixture queues a start behind
stop completion and checks that a healthy restart preserves memory rows.

`ZdbSagaRepeatTest` exercises zero and four repeated effects, compensation in
expanded-step order, overflowing-count admission rejection, and activation
failure for malformed or overflowing saved payloads. It runs with the other
unit binaries through `make test`; it can also run directly from this directory.

Saga definitions, phase bodies, codec metadata, and CRTP instantiations live in
the individual `ZdbTest*Saga.cc` files. `ZdbSagaTestDefs.hh` exposes contexts
and non-template factories. Test callers register the descriptors and submit
`ZmRef<ZdbAnySaga>` instances without including concrete saga definitions.
`ZdbRepairDefs.hh` exposes the shared repair row/context and its saga factory.
