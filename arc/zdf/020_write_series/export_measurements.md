# Parquet export measurements

The Clang Debug build ran `ZdfPqInteropTest` with the registered SQLite,
Zcomp and Apache peer paths, `ZDF_PQ_MEASURE=1` and the
[SHA-256 verified AAPL input](../006_parquet/mapping.md). Native, mixed
and AAPL checks passed. The [persistence driver](../../../zdf_pq/itest/zdfpqpersistencetest.cc)
saved the same CODEC frame using automatic selection and the test-only
PLAIN control. Every save reported 2,049 input and output rows with
zero conversions. The peer read every automatically selected output.

These are one-run diagnostic timings, including contention with other
build and test work. They support no Release speed claim. The following
times measure from save submission through publication and callback.
File sizes include all six columns and the footer.

| Codec | PLAIN ns | Selection ns | PLAIN bytes | Selection bytes |
| --- | ---: | ---: | ---: | ---: |
| Raw | 5170242 | 6127745 | 79114 | 43556 |
| Snappy | 4274597 | 6299733 | 30213 | 28747 |
| LZ4_RAW | 5637826 | 6487760 | 28241 | 28153 |
| Zstd | 7557106 | 7867788 | 20654 | 20654 |

The per-chunk probe measures preparation before the first page write.
Each row averages four 1,024-value chunks, two columns across two
groups. Repeated columns hold the symbol and currency. Unique columns
hold timestamps and trade counts. Scratch is the maximum combined
capacity of the live scratch arrays and retained header and compression
buffers in bytes. It excludes the original column, codec internals,
container descriptors and allocator overhead.

| Codec | Values | PLAIN ns | Selection ns | PLAIN scratch | Selection scratch | Dictionary chunks |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Raw | Repeated | 1706 | 61297 | 7207 | 30811 | 4 |
| Raw | Unique | 883 | 100622 | 8231 | 32859 | 0 |
| Snappy | Repeated | 11747 | 77183 | 17991 | 47126 | 4 |
| Snappy | Unique | 22032 | 130811 | 19015 | 49174 | 0 |
| LZ4_RAW | Repeated | 12310 | 77042 | 16475 | 44816 | 4 |
| LZ4_RAW | Unique | 45133 | 143837 | 17499 | 46864 | 0 |
| Zstd | Repeated | 43913 | 112416 | 16518 | 44951 | 0 |
| Zstd | Unique | 119409 | 248369 | 17542 | 46999 | 0 |
