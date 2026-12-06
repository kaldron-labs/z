# Signed 64-bit nanoseconds

[ZuTime](../../../zu/src/ZuTime.hh) and the [C API](../../../zu/src/zu_time.h)
store signed 64-bit seconds and nanoseconds. The Linux ring passes this pair
directly to futex. Previously the kernel read four padding bytes as the high
half of the timeout's nanoseconds.

The [FlatBuffers mapping](../../../zfb/src/Zfb.hh) and
[Protobuf mapping](../../../zpb/src/Zpb.hh) use signed 64-bit nanoseconds.
Generated FlatBuffers `Zf::Time` and `ZuTime` convert in both directions.
[ZuDateTime](../../../zu/src/ZuDateTime.hh) retains its three 32-bit calendar
fields and normalizes a `ZuTime` before converting its fraction.

The follow-up restored `ZuTime::normalize()` to checked seconds carry and borrow. The widened field matches the kernel ABI. The valid fractional range remains zero through 999,999,999 nanoseconds, including in the database and serialization fixtures.

[ZdbSL format 3](../../../zdb_sl/README.md#storage-format) and
[PostgreSQL extension version 1](../../../zdb_pq/README.md#postgresql-type-extension)
store 16-byte times. ZdbPQ also uses this representation to transfer calendar
values through PostgreSQL's `ztime` type.

The [Linux layout test](../../../zu/test/ZuTimeTest.cc) and
[FlatBuffers interoperability test](../../../zdb/interop/zdbmsginterop.cc)
cover the native layout and direct conversions. The Protobuf, SQLite and
PostgreSQL round trips exercise normalized fractions. On Linux x86-64,
strace observed the one-millisecond futex timeout as 1,000,000 nanoseconds and
the kernel returned `ETIMEDOUT`. Memcheck reported zero errors in
`ZmRingWaitTest` and `ZmTimeoutTest`.
