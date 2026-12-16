# 006 · Parquet import and export

The [goal](goal.md) describes Parquet schema mapping, dataframe storage
and interoperability. Decimal import uses the
[Zdf decimal contract](../../zu/021_i128/plan.md#1-widen-the-decimal-contract).
The [working mapping](mapping.md) records the verified AAPL fixture layout,
the native tuple bindings, numeric save types and per-frame ordering for mixed-key input.

The [consolidated design review](consolidated_review_report.md) identifies
decisions and acceptance checks for implementation planning against the
completed integer, decimal and double series. The supporting reports cover
the [initial design review](zoom_out_report.md),
[comprehension](comprehension_report.md), [design critique](critic_report.md)
and [final design review](intermediate_zoom_out_report.md).

The [implementation plan](plan.md) starts with
[ordered insertion in Zdf](insert.md) as Phase 0. Its 252 cases cover the
seven supported type and encoding pairs. Phase 1 builds Parquet import and
export on that work. Export uses the native dataframe schema. Integers stay
integers, decimals use DECIMAL(38,18), and doubles use DOUBLE.
The [out-of-order ingestion comparison](out_of_order.md) examines six
databases and the choices for historical bars arriving late within a frame.

## Phase 0 · Ordered insertion

The Clang Debug `zdf-unit` and `zdf-integration` suites passed. The
change-scoped audit reported zero findings. The codec oracle covers 252
fresh and resumed block cases and seven byte-limit cases. Separate storage
tests cover evicted blocks, aligned columns with late starts, follower
replay, split-save rejection and cross-process SQLite reopen and append.

The coverage follow-up runs the full 252-case matrix through the public
series writer, with unsealed live blocks and reloaded blocks whose payload
reads are observed at the backing store. Each case compares the complete
sequence before and after reopening, then appends and checks it again.
Fourteen extra storage cases force byte-limited splits across all seven
codecs and both source states. Dedicated tests cover physical repeat
codes, empty series, exact block seams, a split ahead of an active tail,
and the retained lower bound after purge. [Zdf test coverage](../../../zdf/test/README.md)

The split path takes one encoded-midpoint cut. Already full blocks skip
the single-block trial. A present value can materialize an implicit null
gap in an unordered series. An ordered series rejects that edit when the
gap would invalidate its lower-bound index.

The two matched fixtures each performed 16 repacks after the initial
split. Warm repacks took 1.440 ms total with no payload reads. With forced
eviction they took 1.928 ms and 16 reads. A single warm split took 257 μs
with two later blocks and 333 μs with eight later blocks, each with zero
reads. The matched evicted split took 274 μs and one read. These are
samples from a Clang Debug test fixture.

## Phase 1 · Parquet adapter

[`ZdfPq`](../../../zdf_pq/README.md) loads the supported flat Parquet profile
with foundation libzstd and saves native Zdf frames as uncompressed PLAIN V1.
The loader drains its active writer before switching symbols. The exporter
holds a finite read for the scan and publishes the file after successful
footer finalization. The catalog keeps a typed `constants` object inside its
existing JSON field. The old physical catalog layout stays compatible with
existing stores. A Phase 1 process appended to and reopened a SQLite catalog
created with the Phase 0 build.

On Linux, all five final suites passed: `zdf-unit`, `zdf-integration`,
`zdf_pq-unit`, `zdf_pq-integration` and `zdf_pq-interop`. The dependent Zdf
examples rebuilt successfully. The scoped audit and both module audits
reported zero findings. The standalone reader also ran under ASan and
UBSan on 2,400 deterministic AAPL mutations and truncations.

The pinned Zstandard fixture imported and exported across processes before
Apache Parquet was installed. The optional Apache Parquet C++ 23.0.1 peer
later compared all 846 AAPL rows by field and checked the native and
mixed-symbol round trips, late rows, exact duplicates, failed input, and
preservation of the destination after an overflow error. ELF dependency
inspection confirmed that Arrow and Apache Parquet are linked by the test
peer. The production adapter links libzstd for Parquet decoding.

## Verification environment

- The downloaded AAPL file matched the SHA-256 recorded in [mapping.md](mapping.md).
- The Linux `zconfig.sh` frontend configured Clang Debug and identified
  foundation `libzstd` 1.5.7. Both existing Zdf suites passed in `build/clang-debug`
  before the insertion rebuild.
- The locked MSYS2 UCRT zstd 1.6.0 archive matched its repository checksum.
  It contains the x64 DLL, import library, header and `libzstd.pc`. The
  PowerShell frontend reached the Windows-specific setup script, which requires
  the native Windows environment. Native verification is pending.
