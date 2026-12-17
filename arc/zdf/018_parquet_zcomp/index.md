# 018 · Parquet compression through Zcomp

ZdfPq uses the in-tree Zcomp Snappy, LZ4 and Zstandard plugins for V1 data
and dictionary pages. Export defaults to Snappy. The reader checks the decoded byte
count against the page header. The writer checks the signed codec results
and both page size limits. Raw pages require no codec.

The build selects all three runtime plugins with `df_pq`. ZdfPq
obtains the plugin directory from its `Zdf::Store`. Parquet LZ4_RAW
pages use the Zcomp block interface. Direct Zdf LZ4 values use the
existing frame interface. The adapter removes the private
[phase 012 import](../012_csnappy/index.md) and the Parquet build
dependency on external libzstd.

Clang Debug passed the Parquet unit, SQLite integration and Apache
Parquet C++ interoperability suites with the checksum-verified AAPL
fixture. The Zcomp unit, integration and interoperability suites passed
in the same configuration.

The installed-prefix interoperability run passed with the explicit
plugin directory from the staged SDK. A separate liblz4 check exchanged
raw blocks in both directions for repetitive and pseudorandom inputs
from zero bytes through 1 MiB. The [Parquet compression
specification](https://github.com/apache/parquet-format/blob/master/Compression.md#lz4_raw)
defines the block format used by the adapter.
