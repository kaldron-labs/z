# 010 · Snappy support and Parquet writer compression

Snappy reads and selectable Parquet compression · 2026-12-16

The [adapter](../../../zdf_pq/README.md) reads Raw, Snappy and Zstandard
independently for each column chunk. Rebuild callers of
[`ZdfPq::save`](../../../zdf_pq/src/ZdfPq.hh#L71). Four arguments now select
Snappy. Use `Compression::Raw` to keep writing uncompressed pages.
The [implementation plan](plan.md) stages read support before the new
save default. The [concepts brief](concepts_brief.md) summarizes the
seven independent reviews.

The [Stage 9 readiness review](implementation_readiness_report.md)
identified seven major findings and five nits. The [resolution record](goldfish_review_report.md)
captures the original decisions. The author then narrowed verification
to the existing test programs, one corrupt Snappy block, one page limit
comparison, public save calls and Apache metadata and value checks.
The plan includes native Windows setup and excludes data migration and
backward compatibility.

## Dictionary memory accounting repair

Moving an expanded dictionary into its own storage left a borrowed view in
the page buffer. The reader counted only the increase over that view's
capacity even though the next page needed a separate allocation. The
[reader now clears the view](../../../zdf_pq/src/ZdfPqRead.cc#L827)
before reserving the next page. The production limit remains 256 MiB.

The [regression test](../../../zdf_pq/test/ZdfPqWireTest.cc#L74) uses a
smaller budget on the private reader. On Linux x86-64, the first column
needs 8 dictionary bytes, a 16-byte span and a 9-byte data page. Before
the fix, 32 bytes let the reader reach the timestamp column. It now rejects
the symbol page at 32 bytes and reaches the timestamp at 33.

Before adding Snappy, the Linux unit, persistence and interoperability suites
passed with the [pinned AAPL fixture](../006_parquet/mapping.md).
The wire test also passed under AddressSanitizer, LeakSanitizer and
Valgrind Memcheck.

## Implementation

The [reader](../../../zdf_pq/src/ZdfPqRead.cc#L718) uses libsnappy for
V1 data pages and string dictionaries. The [writer](../../../zdf_pq/src/ZdfPqWrite.cc)
maps the public Raw, Zstd and Snappy choices to Parquet IDs 0, 6 and 1
respectively. It preserves the [phase 006](../006_parquet/plan.md) PLAIN
encoding and compresses complete page bodies. Stored and expanded sizes
each have a [64 MiB limit](../../../zdf_pq/src/ZdfPqWire.hh).

## Verification

Used the existing `build/zdf-parquet-config` Clang 21.1.8 Debug build on
Ubuntu 26.04 x86-64 with Snappy 1.2.2, Zstd 1.5.7 and Apache Parquet
23.0.1. The [pinned AAPL fixture](../006_parquet/mapping.md) matched its
SHA-256 before testing.

At the first handoff, all three Parquet suites passed with the original
Raw writer. Mixed-codec pages decoded through EOF. The corrupt Snappy
block reported `signal`, group 0, row 2 once, after two completed rows.
The [peer](../../../zdf_pq/interop/README.md) wrote Snappy dictionaries
for the late rows and verified the 846-row AAPL export.

Dependency resolution kept plain `df` free of Snappy and selected it for
`df_pq` directly and through tests. Only interoperability required Apache.
`ZdfPq.pc` lists both codecs privately. The shared adapter links libsnappy
and libzstd and leaves Arrow and Parquet to the peer.

At the second handoff, all three Parquet suites passed again, including
the 846-row AAPL cases. The [persistence driver](../../../zdf_pq/itest/README.md)
reloaded the four exports in separate namespaces and checked every row
after SQLite reopened. Apache verified the default and explicit codecs,
values, nulls, signed zero, and all 18 chunks per file across groups of
1,024, 1,024 and 1 row. Stored bytes advanced the offsets from byte 4 to
the footer. The expanded sizes matched each group's total. Both compressed
formats kept the selected codec when a small chunk grew.

Passing `Compression::N` delivered one error on the frame shard and left
the default file byte-for-byte unchanged. The next process read it and
the earlier file preserved by the integer overflow case. Dynamic symbol
inspection found only the new five-argument `save` in the library and
both persistence executables.

The Zdf unit and SQLite integration suites passed and the examples built.
Valgrind 3.26.0 reported zero errors and no definite, indirect or possible
leaks in `ZdfPqWireTest`. It reported 31,904 bytes still reachable.
The module and plan passed `scripts/zverify`. The compiler resolved the
Zi test headers and compiled the macro declarations and default arguments
where the static parser reported incomplete coverage.

### Save measurements

One run of `ZdfPqPersistenceTest` measured the three explicit saves of the
same 2,049 rows from submission through completion. The host exposed an
Intel Xeon Platinum 8488C with CPU affinity 0–7. The test used the default
heap settings. These Debug measurements have no pass threshold.

| Codec | Elapsed (ns) | File size (bytes) |
| --- | ---: | ---: |
| Raw | 10,331,545 | 79,114 |
| Zstd | 9,904,714 | 20,654 |
| Snappy | 9,356,550 | 30,217 |

### Platform coverage

The Linux prerequisite probe passed, as did the shell and PowerShell
syntax checks. On Linux, the Windows resolver selected Snappy for direct and
test-driven `df_pq` builds. The [pinned UCRT64 package](../../../packaging/dependencies/windows-snappy.json)
matched its SHA-256 and contained `snappy-c.h`, `snappy.pc`,
`libsnappy.dll.a` and `libsnappy.dll`. The DLL exports the three C
functions used by the adapter.

Native Windows setup, SDK reuse or installation, DLL loading and unit
tests remain pending. Matching Release measurements and Clang ASan and
LSan runs for the codec changes also remain pending.
