# WriteSeries working hypothesis

Zdf's general-purpose `WriteSeries` will bind `ZfVSchema` accessors once
and consume native-width columns from `zdf_pq` and potentially `zdf_arrow`
without constructing a tuple per row. Binding rejects incompatible types,
and integer writes use signed `int128_t` storage with existing null handling
and the current `UInt128` range check. Results must match serial processing
in input order, including late rows, duplicate timestamps and failures.

## Context for review

The [Parquet importer](../../../zdf_pq/src/ZdfPq.cc#L350) currently fills
a runtime tuple for each row. Its scheduling limit of 32 rows leaves the
per-cell work in place. The goal is to remove avoidable work between
decoding a column and writing it to the frame. Parquet is the first
consumer. Arrow is a potential consumer. Neither format should be required
to use the facility.

Use the source type to decide convertibility when binding, without
repeating that decision for each row or value. Exact field type agreement
is unnecessary for convertible inputs. Preserve the existing exceptional
check for non-null unsigned 128-bit values above the signed maximum.
Consider what a caller must provide for repeated batches and how to
compare performance and observable results with today's serial path.
