# Snappy support and compression choices for Zdf Parquet

* **Author:** hrogers-kaldron
* **Date:** 2026-12-16

## Overview

Under this proposal, existing four-argument calls to [`ZdfPq::save`](../../../zdf_pq/src/ZdfPq.hh#L63)
will produce Snappy files after recompilation. The [current reader](../../../zdf_pq/src/ZdfPqRead.cc#L723)
rejects them. Upgrade readers first or select `Compression::Raw` for consumers
that need uncompressed files. Switching future writes to Raw leaves existing
Snappy files unchanged.

[Phase 010](index.md) lets dataframe exporters choose Raw, Zstandard or
Snappy. Load reads each column chunk's codec from the file. Callers need
no new load option.

## Analysis

The [writer](../../../zdf_pq/src/ZdfPqWrite.cc#L416) currently uses one size
for both stored and expanded bytes. It also puts the four-byte length of
the definition levels (which mark nulls) in the header buffer. Under
[Parquet V1 compression](https://parquet.apache.org/docs/file-format/data-pages/compression/),
that length belongs with the levels and values in the compressed body.
Leave the page header uncompressed. Record both body sizes, include the
header in both [chunk totals](https://github.com/apache/parquet-format/blob/master/src/main/thrift/parquet.thrift#L877-L881),
sum expanded totals for the row group and advance offsets by bytes written.

Keep one encoder for all three choices. Raw can still write separate
buffers directly. Compress required values directly and gather optional
column bodies into reusable buffers owned by the export. This adds a copy
for optional columns and holds scratch space until completion. Bound that
space using the codec's maximum output size. Keep the chosen codec even
when a page grows.

The review uncovered an existing dictionary memory accounting bug.
The [reader repair](index.md#dictionary-memory-accounting-repair) clears the
borrowed view left by the [array move](../../../zt/src/ZtArray.hh#L362).
Snappy should use the same 256 MiB budget, check both page sizes against
64 MiB and require the decoded length to match the header.

## Goals vs. Non-Goals

* **Phase 010 requires** external libsnappy for V1 data and supported dictionary
  reads and for Snappy writes. Retain Raw and Zstd reads. Expose all three
  save choices through `ZtEnumNS`. Default explicitly to `Compression::Snappy`.
* **We propose keeping** the [current PLAIN V1 output profile](../../../zdf_pq/README.md#supported-parquet-profile).
  Leave dictionary writing, per-column settings and compression levels for
  separate work. Follow [Z policy](../../../docs/guidelines.md) on breaking
  changes and omit legacy overloads.

## Alternatives Weighed

* Keeping Raw as the default protects older readers but misses the requested
  behavior. Explicit Raw lets callers control the transition.
* Using Apache Parquet in production would add a dependency on a full file
  format library to change one page operation. Keep it in the
  [independent test peer](../../../zdf_pq/interop/README.md).

## Key Decisions & Staging for Next Steps

**The file format requires** Parquet IDs 0, 6 and 1 for Raw, Zstd and Snappy.
Serializing the enum directly would mislabel both compressed formats.

**We propose adding** `Compression::T compression = Compression::Snappy`
after `SaveFn done`. This changes the exported symbol, so rebuild dependents.

```cpp
ZdfPq::save(path, store, key, done);
ZdfPq::save(path, store, key, done, ZdfPq::Compression::Raw);
```

**Suggested sequence**

1. Require libsnappy privately for [`df_pq`](../../../zdf_pq/src/CMakeLists.txt)
   in [dependency discovery](../../../cmake/ZDependencies.cmake), Linux and
   Windows setup and package metadata. Load Apache Snappy data and dictionary
   pages alongside Zstd fixtures. Test memory limits and corrupt pages with
   field and row-group context in `LoadReport`.
2. Exercise omitted and all three explicit choices through the
   [persistence driver](../../../zdf_pq/itest/README.md). Have Apache check
   every chunk's codec, sizes, offsets, values and nulls across multiple
   groups, including pages that grow. Invalid choices and codec failures
   should return one `SaveResult` error and preserve the previous file.

At each handoff, run the affected suites and resolve guideline findings.
At the final handoff, rebuild dependents and check peak memory and frame
shard latency on repetitive and incompressible data.
