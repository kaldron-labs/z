# 012 · Parquet compression with csnappy

[Phase 018](../018_parquet_zcomp/index.md) replaced this private import with Zcomp.

The [adapter](../../../zdf_pq/README.md) embeds the C codec from
[zeevt/csnappy](https://github.com/zeevt/csnappy/tree/21b8430e9b22bba68c2e2bb882d45fd80cfe4328).
The original source subset contained the two codec
translation units, their headers and the BSD license. Only trailing
whitespace changed. The runtime installation includes the license.

The writer reuses 32 KiB per Snappy export. The public compression API
documents workspace exponents 9 through 15 and the fragment compressor
asserts that range, even though the upstream default macro specifies 16.
The reader parses the block prefix and calls csnappy_decompress_noheader
with the page buffer length. It checks the actual output count because
csnappy_decompress alone does not report a short decode.

Linux Clang Debug passed the zdf_pq unit, integration and interoperability
suites with the [AAPL fixture](../006_parquet/mapping.md). The wire tests
cover both a prefix-only dictionary and an incorrect prefix. A separate
AddressSanitizer check exchanged repetitive and pseudorandom blocks from
zero bytes through 1 MiB with Google Snappy in both directions. All 44
checks passed. The shared library has private codec symbols and no
libsnappy dependency. Both C files cross-compiled with MinGW. Native
Windows execution remains unverified.
