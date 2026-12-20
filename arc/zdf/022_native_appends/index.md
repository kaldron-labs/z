# 022 · Native appends, block indexes and schema maps

Findings 5–7 from the December 10–20 comparison covered scalar writes,
in-memory block headers and schema compatibility.

5. [FrameWriter](../../../zdf_db/src/ZdfDBTable.hh) binds matching fixed-width
   native fields at acquisition. It stages each value once in write order
   and shares conversion, failure handling and delivery with runtime writes.
6. [Series](../../../zdf_db/src/ZdfDBColumn.hh) selects a [block entry](../../../zdf_db/src/ZdfDBBlk.hh)
   by codec. Timestamp and float entries use eight-byte endpoints. Direct
   entries omit the endpoint. Persisted headers and payload codecs stay
   unchanged. Timestamp readers and writers now use a distinct decoder type.
7. [Schema comparison](../../../zdf_db/src/ZdfDBTable.cc) walks the catalog's existing
   ordinal tree, checking names, ordinals and entry counts. It seeks in the
   tree when a supplied map enumerates entries out of order. Comparison uses
   O(1) auxiliary space and takes O(n) time for matching ordinal order or
   O(n log n) for arbitrary order. [Catalog opens](../../../zdf_db/src/ZdfDBStore.cc)
   check supplied schemas against existing frames, including the original
   series during an extension. Creation and extension decode the new catalog
   into the frame's factory without comparing it back to its source.

Regression cases cover [writer selection](../../../zdf_db/test/ZdfWriteColumnTest.cc),
[index endpoints](../../../zdf_db/test/ZdfCompressTest.cc) and
[map compatibility](../../../zdf_db/test/ZdfDBStoreTest.cc). Review was limited
to source and diff inspection. Builds, tests and benchmarks were deferred.
