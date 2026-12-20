# 023 · Insertion into implicit null suffixes

[Bulk insertion](../../../zdf_db/src/ZdfDBTable.cc) uses the longest logical end
for explicit ranks. A present value in an implicit suffix extends the
shorter series through that rank. Historical nulls stay implicit.
Ordered fields reject gaps during validation. Scalar writer acquisition,
standalone insertion bounds and the repair guard are unchanged.

The [series edit](../../../zdf_db/src/ZdfDBColumn.hh) writes the gap one
block at a time, with the supplied value last for suffixes and first
for prefixes. At the frame end, only the padding is historical so the
actual append retains ordinary live delivery.

[Regression cases](../../../zdf_db/test/ZdfWriteColumnTest.cc) cover the
35/32/32 interruption, a tail append after historical edits, and a
multi-block gap in direct text and dictionary codes. Builds and test
execution were deferred at the user's request.
