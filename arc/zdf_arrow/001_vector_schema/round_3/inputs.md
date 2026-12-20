# Round 3 · Input verification

**Passed before dispatch.** All 46 text inputs were readable. No images
or other attachments were supplied. The working tree was at `b1e102c89`
with the local ZfArray.hh comment edit. The check read every input and
recorded its digest to detect changes during review.

## Target

[Shared native batches for ZdfArrow and Zdf](../plan.md#detailed-implementation-plan)
was reviewed at lines 560–1141. The preceding design supplied context.
The reviewed plan's SHA-256 digest was
`f28e7a321b3651320be41345197b44f5bb16d66f6441921d2973e5f1539dc620`.

## Context

Each reviewer received the saved HTML of the [Apache Parquet encoding specification](https://parquet.apache.org/docs/file-format/data-pages/encodings/)
and the following 44 workspace files. Links point to the checkout.

### arc

* [`arc/zdf_arrow/001_vector_schema/arrow_representation.md`](../../../../arc/zdf_arrow/001_vector_schema/arrow_representation.md)
* [`arc/zdf_arrow/001_vector_schema/float_capacity.md`](../../../../arc/zdf_arrow/001_vector_schema/float_capacity.md)

### docs

* [`docs/build.md`](../../../../docs/build.md)
* [`docs/cpp.md`](../../../../docs/cpp.md)
* [`docs/framework.md`](../../../../docs/framework.md)
* [`docs/guidelines.md`](../../../../docs/guidelines.md)
* [`docs/io.md`](../../../../docs/io.md)
* [`docs/style.md`](../../../../docs/style.md)
* [`docs/testing.md`](../../../../docs/testing.md)

### skills

* [`skills/audit/SKILL.md`](../../../../skills/audit/SKILL.md)
* [`skills/build-and-test/SKILL.md`](../../../../skills/build-and-test/SKILL.md)

### zdf_arrow

* [`zdf_arrow/README.md`](../../../../zdf_arrow/README.md)
* [`zdf_arrow/interop/README.md`](../../../../zdf_arrow/interop/README.md)
* [`zdf_arrow/src/ZdfArrow.cc`](../../../../zdf_arrow/src/ZdfArrow.cc)
* [`zdf_arrow/src/ZdfArrow.hh`](../../../../zdf_arrow/src/ZdfArrow.hh)
* [`zdf_arrow/src/ZdfArrowConvert.cc`](../../../../zdf_arrow/src/ZdfArrowConvert.cc)
* [`zdf_arrow/src/ZdfArrowIPC.cc`](../../../../zdf_arrow/src/ZdfArrowIPC.cc)
* [`zdf_arrow/src/ZdfArrowWire.cc`](../../../../zdf_arrow/src/ZdfArrowWire.cc)
* [`zdf_arrow/src/ZdfArrowWire.hh`](../../../../zdf_arrow/src/ZdfArrowWire.hh)

### zdf

* [`zdf/README.md`](../../../../zdf/README.md)
* [`zdf/src/Zdf.cc`](../../../../zdf_db/src/ZdfDBTable.cc)
* [`zdf/src/Zdf.hh`](../../../../zdf_db/src/ZdfDBTable.hh)
* [`zdf/src/ZdfRead.cc`](../../../../zdf_db/src/ZdfDBRead.cc)
* [`zdf/src/ZdfRead.hh`](../../../../zdf_db/src/ZdfDBRead.hh)
* [`zdf/src/ZdfScale.hh`](../../../../zdf_db/src/ZdfDBScale.hh)
* [`zdf/src/ZdfSchema.hh`](../../../../zdf_db/src/ZdfDBSchema.hh)
* [`zdf/src/ZdfSeries.hh`](../../../../zdf_db/src/ZdfDBColumn.hh)
* [`zdf/src/ZdfStore.cc`](../../../../zdf_db/src/ZdfDBStore.cc)
* [`zdf/test/ZdfWriteSeriesTest.cc`](../../../../zdf_db/test/ZdfWriteColumnTest.cc)

### zdf_pq

* [`zdf_pq/interop/README.md`](../../../../zdf_pq/interop/README.md)
* [`zdf_pq/itest/zdfpqpersistencetest.cc`](../../../../zdf_pq/itest/zdfpqpersistencetest.cc)
* [`zdf_pq/src/ZdfPq.cc`](../../../../zdf_pq/src/ZdfPq.cc)
* [`zdf_pq/src/ZdfPqRead.cc`](../../../../zdf_pq/src/ZdfPqRead.cc)
* [`zdf_pq/src/ZdfPqWrite.cc`](../../../../zdf_pq/src/ZdfPqWrite.cc)
* [`zdf_pq/test/ZdfPqTestData.hh`](../../../../zdf_pq/test/ZdfPqTestData.hh)

### zf

* [`zf/src/ZfArray.hh`](../../../../zdf/src/ZdfTable.hh)
* [`zf/src/ZfSchemaData.cc`](../../../../zf/src/ZfSchemaData.cc)
* [`zf/src/ZfStruct.hh`](../../../../zf/src/ZfStruct.hh)
* [`zf/src/ZfTuple.cc`](../../../../zf/src/ZfTuple.cc)
* [`zf/src/ZfTuple.hh`](../../../../zf/src/ZfTuple.hh)
* [`zf/test/ZfArrayTest.cc`](../../../../zdf/test/ZdfTableTest.cc)

### zt

* [`zt/src/ZtArray.hh`](../../../../zt/src/ZtArray.hh)

### zu

* [`zu/src/ZuDateTime.hh`](../../../../zu/src/ZuDateTime.hh)
* [`zu/src/ZuSpan.hh`](../../../../zu/src/ZuSpan.hh)
