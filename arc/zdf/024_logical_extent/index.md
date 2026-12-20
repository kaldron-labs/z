# 024 · Logical dataframe extent

[DataFrame](../../../zdf_db/src/ZdfDBTable.hh) caches the longest logical series
end as components open and grow. [Joined reads](../../../zdf_db/src/ZdfDBRead.cc)
decode the stored intersection of each requested range and fill implicit
prefixes and suffixes in the destination. With ends `[35, 32, 32]`, the
last three rows read as `value, null, null`. A short column selected alone
has the same logical extent. Retention still excludes purged history.

Searches use physical index values. Historical subscriptions use the
frame extent. Live delivery still waits for tuple completion.
[Parquet export](../../../zdf_pq/src/ZdfPqWrite.cc) uses the same count
and batch reader.

[Insertion](../../../zdf_db/src/ZdfDBTable.cc) saves the catalog only when a series
start changes. The guard for partially applied historical insertions lasts
for the open frame. On a fresh open, unequal lengths alone cannot identify
a shifted series. Suspected interrupted inserts require an alignment check.

[Bulk reads](../../../zdf_db/test/ZdfWriteColumnTest.cc),
[index lookups](../../../zdf_db/test/ZdfFloatTest.cc),
[guard lifetime](../../../zdf_db/test/ZdfDBStoreTest.cc) and
[restart and catalog version checks](../../../zdf_db/itest/zdfpersistencetest.cc)
cover the changes. Build and test execution were deferred at the user's request.

## Follow-up verification

Static review found four cases at the boundary between physical and
logical ends. Late insertion now checks the timestamp series end. Typed
indexed reads capture the frame end before an asynchronous lookup.
Out-of-range time reads on spans return an empty result without reserving
a join. Live readers skip padding before a tail append. A reader with
earlier rows pending keeps the skipped range against its read budget
until it catches up, seeks or stops.

[WriteSeries regression cases](../../../zdf_db/test/ZdfWriteColumnTest.cc)
exercise all four paths, including a pause across the failed write and
recovery. The changes add no catalog writes.
