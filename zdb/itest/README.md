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
Coordination uses scheduler callbacks and semaphores, without sleeps.

The test uses loopback ports 9945 and 9946. Select it with
`ctest --preset gcc-release -R '^zdbsagareptest$' --no-tests=error`. For
debugging or Valgrind, use `bin/zdbsagareptest` in the configured build
directory. It uses the in-memory store and leaves external databases alone.

`zdbsagareptest` also runs `policyReplication` through three hosts. It replicates two row types with distinct ADL sizes/heaps and two
instances of the smaller type, checking typed producer/store allocations,
receiver frame backing, store-completion identity and retained buffers through
multiplexer stop. The intermediate host forwards the original receive backing
through an independent transmit descriptor; all three stores must observe each
row. The fixture uses ports 9955 through 9957. Startup and delivery waits are bounded on the controlling test thread.

In debug builds the three-host case runs again with the multiplexer fragmentation
fixture enabled. Each fresh TCP receive is limited to five bytes, splitting
replication headers and bodies across network buffers. Both receiving stores
must retain an `RxBuf` backed by App framing storage; network receive slots
remain Rx. The same table reads, forwarding and retention through stop checks
run in both passes. Deterministic coalesced frames and partial trailing headers
are covered separately by `zi/test/ZiRxTest`'s connection framing matrix.
