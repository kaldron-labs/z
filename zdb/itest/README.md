# Zdb integration tests

An out-of-source CMake build includes the in-memory store when you select
the Zdb integration role:

```sh
cmake --preset gcc-release -DZ_INTEGRATION_MODULES=zdb
cmake --build --preset gcc-release --target zdb-integration-tests -j8
ctest --preset gcc-release -L '^zdb-integration$' --output-on-failure
```

Build with `make -j8`, then run `make -C zdb/itest test`. The suite runs serially
because replication tests bind loopback ports.

`zdbsagareptest` exercises saga recovery on later leader activation, using two
DBs and in-memory stores. It pauses the leader after an insert and update have
replicated, fails and stops that leader, then checks that the promoted follower
replays the saga without repeating either mutation. Completion must precede
the follower's `up` callback, and the row must retain exactly one increment.
Two further cases pause the leader during rollback after the update fails.
The promoted follower must undo the insert without retrying the update,
whether the update would succeed or fail on that host.
Coordination uses scheduler callbacks and semaphores, without sleeps.

The test uses loopback ports 9945 and 9946. Select it with
`ctest --preset gcc-release -L '^zdb-integration$' --no-tests=error`. For
debugging or Valgrind, use `bin/zdbsagareptest` in the configured build
directory. It uses the in-memory store and leaves external databases alone.

`zdbsagareptest` also runs `policyReplication` through three hosts. It replicates two row types with distinct ADL sizes/heaps and two
instances of the smaller type, checking typed producer/store allocations,
receiver frame backing, store-completion identity and retained buffers through
multiplexer stop. The intermediate host forwards the original receive backing
through an independent transmit descriptor; all three stores must observe each
row. The table shard runs on a separate thread from the DB. After each host
stops, the test checks that its connection count is zero while the multiplexer
is still running. The fixture uses ports 9955 through 9957. Startup and
delivery waits are bounded on the controlling test thread.

In debug builds the three-host case runs again with `mx.frag(true)` to exercise
replication across short TCP reads. Both passes check that each receiving
store retains a valid frame in Rx or App storage and that all three rows arrive
intact. `ZiRxTest` feeds the framer explicit header and body splits and checks
the backing used for reassembled frames.
