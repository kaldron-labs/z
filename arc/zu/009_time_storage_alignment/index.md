# Time storage and C API alignment

[`ZuTime`](../../../zu/src/ZuTime.hh) and the C API
[`zu_time`](../../../zu/src/zu_time.h) use `m_sec`, `m_nsec`, and
`alignas(uint64_t)`. Both keep 16-byte size, 8-byte alignment, and field
offsets of 0 and 8 on the tested targets. POSIX constructors continue to
read `tv_sec`, `tv_nsec`, and `tv_usec` from the system types. The
[C adapter](../../../zu/src/zu_time.cc) checks size and alignment.

The [PostgreSQL adapter](../../../zdb_pq/ext/zof/ztime.c) uses the renamed
fields and retains the 12-byte binary format. Its receive and conversion
paths zero-initialize the allocation where the explicit padding field was
previously initialized.

The focused Zu and Zt tests passed in Debug, under AddressSanitizer and
LeakSanitizer, and under Valgrind. C and C++ layout probes passed on Linux,
and Windows-target C and C++ compilation passed. The staged PostgreSQL
extension regressions, ZdbPQ integration tests, and a binary COPY round trip
with an exact wire-payload check passed. `zverify` reported no findings in
the selected Zu time sources.
