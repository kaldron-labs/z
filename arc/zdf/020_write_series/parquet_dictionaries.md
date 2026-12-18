# Parquet dictionary use beyond strings

On 2026-12-18 we checked whether a text-only dictionary reader could
load ordinary writer output. Both default writers tested used numeric
dictionaries. The [load plan](plan.md#load-parquet-columns) therefore
covers dictionary pages for all supported input types. The author also
requested [dictionary output](plan.md#choose-the-output-encoding).

## Dictionary size

Parquet sets no fixed number of entries or target byte size. Each
[column chunk](https://parquet.apache.org/docs/file-format/data-pages/columnchunks/)
can have at most one dictionary page, placed first. Its
[header](https://github.com/apache/parquet-format/blob/master/src/main/thrift/parquet.thrift)
records the actual entry count. The dictionary stays fixed within
that chunk. A writer can switch to PLAIN data pages if it reaches its
own limit. For example, [PyArrow](https://arrow.apache.org/docs/python/generated/pyarrow.parquet.write_table.html)
defaults to a 1 MB dictionary page limit.

ZdfPq already [buffers at most 1,024 rows](../../../zdf_pq/src/ZdfPqWrite.cc#L118)
per output group. With this bound the largest possible set of distinct
16-byte decimal values takes 16 KiB before compression. A dictionary of
eight distinct INT64 values takes 64 bytes plus a page header and uses
three-bit indices on the data page. Text size depends on the UTF-8 byte
lengths and four-byte length prefixes. The current text outputs are the
frame ID and constants, each with at most one distinct present value.
These output bounds do not limit dictionaries read from other writers.

## Writer defaults

[PyArrow](https://arrow.apache.org/docs/python/generated/pyarrow.parquet.write_table.html)
enables dictionaries by default and can fall back to plain values.
[Apache Parquet Java](https://github.com/apache/parquet-java/blob/master/parquet-column/src/main/java/org/apache/parquet/column/ParquetProperties.java)
also enables dictionaries by default. Its [V1 writer](https://github.com/apache/parquet-java/blob/master/parquet-column/src/main/java/org/apache/parquet/column/values/factory/DefaultV1ValuesWriterFactory.java)
uses that setting for INT32, INT64, FLOAT and DOUBLE.

We wrote 100,000 rows in a single row group with DuckDB 2.0.1
(`COPY … FORMAT PARQUET`) and PyArrow 26.0.1 (`parquet.write_table`
on the same query's Arrow table). Neither had encoding overrides.
For row `i` starting at zero, each repeated column used `i % 8`.
The timestamp added that many nanoseconds to 1,700,000,000,000,000,000.
The unique column used `i`.

| Input | PyArrow data pages | DuckDB data pages |
| --- | --- | --- |
| Repeated INT32, INT64, FLOAT, DOUBLE | RLE_DICTIONARY | PLAIN_DICTIONARY |
| Repeated DECIMAL(18,2) | RLE_DICTIONARY on fixed bytes | PLAIN_DICTIONARY on INT64 |
| Repeated DECIMAL(38,18) | RLE_DICTIONARY on fixed bytes | PLAIN |
| Repeated nanosecond timestamp | RLE_DICTIONARY | PLAIN_DICTIONARY |
| Unique INT64 | RLE_DICTIONARY | PLAIN |

## Published data

The [NYC Taxi and Limousine Commission](https://www.nyc.gov/site/tlc/about/tlc-trip-record-data.page)
[January 2024 yellow taxi file](https://d37ci6vzurychx.cloudfront.net/trip-data/yellow_tripdata_2024-01.parquet)
contains 2,964,624 rows in three row groups. Its footer identifies
parquet-cpp-arrow 14.0.2. The file's SHA-256 was
`c4d59da7bbc8abaeeeb1727947ee93d9891a71acb42854bd80db1571b2030510`.

All 54 non-string column chunks used dictionary indices. The 48
integer and double chunks used RLE_DICTIONARY throughout. All six
pickup and drop-off timestamp chunks started with one RLE_DICTIONARY
data page and continued with five or seven PLAIN pages. These timestamps
use microseconds. The sample establishes encoding use only. ZdfPq's
event time binding still requires nanoseconds.

## How to verify

For each file, read the row groups and column chunk offsets with
`pyarrow.parquet.read_metadata`. Starting at the dictionary offset
when present or the first data offset otherwise, decode each compact
[Thrift PageHeader](https://github.com/apache/parquet-format/blob/master/src/main/thrift/parquet.thrift)
and skip its compressed body until the chunk ends. We used thriftpy2
0.7.3. Record the encoding from each **data** page in order. The
[Parquet encoding specification](https://parquet.apache.org/docs/file-format/data-pages/encodings/)
uses PLAIN for dictionary entries themselves, so a footer listing both
PLAIN and RLE_DICTIONARY alone cannot establish a fallback.

This sample shows that standard writer settings and published datasets
exercise these paths. It gives no population-wide frequency estimate.
