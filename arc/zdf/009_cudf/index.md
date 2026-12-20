# 009 · cuDF and Zdf

The [cuDF analysis](analysis.md) maps bounded [series reads](../../../zdf_db/src/ZdfDBColumn.hh#L577)
to GPU columns and [dataframe projections](../../../zdf_db/src/ZdfDBRead.cc#L168)
to tables. Direct transfers would decode Zdf storage without a Parquet
file. [Phase 010](../010_snappy/index.md) covers the separate problem of
reading and writing Snappy-compressed Parquet files.
