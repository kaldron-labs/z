# 021 · Native read and write counters

The December 10–20 comparison identified two accounting errors.

- [Native float reads](../../../zdf_db/src/ZdfDBRead.cc) now count precision
  loss and underflow during decoding. The float reader borrows the
  active join's counters until the fill completes.
- [Bulk writes](../../../zdf_db/src/ZdfDBTable.cc) count each position once across
  overlapping series ranges. A failed conversion ends the range before
  the rejected value. A failed write includes the attempted position.

[ZdfWriteSeriesTest](../../../zdf_db/test/ZdfWriteColumnTest.cc) covers
rounding, signed underflow, exact values, nulls, missing timestamps
across turns and a failure after another series advanced.
Build and test execution were deferred at the user's request.
