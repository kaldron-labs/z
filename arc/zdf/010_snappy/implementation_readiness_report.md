# Snappy implementation readiness review

**Stage 9 · Round 1 · 2026-12-16**

Scope covers the [detailed implementation plan](plan.md#detailed-implementation-plan),
lines 268–522 of `arc/zdf/010_snappy/plan.md` at review time.
The step and line references below describe the 591-line revision at
the end of round 1. The author later narrowed the tests. See the
[scope update](goldfish_review_report.md) and the
[current plan](plan.md#detailed-implementation-plan).

**Round 1 resolved.** No blockers were reported. The following findings
describe the plan before revision. The author narrowed M1 during review,
then approved ten edits and declined the extra fixture in N1.
The [resolution record](goldfish_review_report.md) gives the decisions.
The revised plan has not had a second independent review.

## Resolved during review

### M1 · Keep the page limit check small

[Steps 4–5](plan.md#detailed-implementation-plan) (lines 311–338)
now use one count-only test for this rare case. Exactly 64 MiB passes
and one byte more fails. The original tiny fixtures could fail the
[chunk extent check](../../../zdf_pq/src/ZdfPqRead.cc#L778-L785)
regardless of the page limit. The author narrowed the scope to the
shared comparison and removed simulated oversized output from step 10.
The existing reader guard and the planned writer limits remain in place.

## Other major findings from round 1

### M2 · Choose where invalid save requests complete

[Step 8](plan.md#detailed-implementation-plan) (lines 371–381) validates the selection at the API boundary.
[Step 10](plan.md#detailed-implementation-plan) (lines 412–418) checks callback count. Today
[`save`](../../../zdf_pq/src/ZdfPqWrite.cc#L582-L585) goes through
[`Store::openDF_`](../../../zdf_db/src/ZdfDBStore.cc#L1067-L1084), which
dispatches work to the frame shard. An early error could invoke the
callback on the caller's stack, before the caller finishes setting up
its state.

Specify whether an invalid selection can complete inline or must use
the frame shard. Document the guarantee in the public header and test
it from outside the shard, including exactly one completion and no
temporary output. Distinguish execution on the caller's stack from a
callback that happens to run quickly on another thread.

### M3 · Separate the mixed, corrupt and large Snappy fixtures

[Step 5](plan.md#detailed-implementation-plan) (lines 323–345) needs a Zstd signal in the mixed case and
a Snappy signal in group 0 for the late failure. The existing
[fixture selector](../../../zdf_pq/test/ZdfPqTestData.hh#L262-L296)
has no group argument, applies corruption to both signal pages and
[recomputes the codec for the footer](../../../zdf_pq/test/ZdfPqTestData.hh#L330-L338).
Reusing that fault would stop the reader before the two expected rows.

Give each chunk one chosen codec for its dictionary, pages and footer.
Use a separate fault case with Snappy on group 0's signal and corrupt
only the page starting at row 2. For the separate-read case, specify
how the four-row fixture yields more than 1,024 **stored** bytes.
One option is an unused, deterministic, poorly compressible dictionary
entry. Assert the measured stored length and keep the small dictionary
budget fixture independent.

### M4 · Verify the first physical page before counting header bytes

[Step 12](plan.md#detailed-implementation-plan) (lines 443–460) derives the header length by subtracting
the stored body size from the stream advance. Arrow 23.0.1 can
[skip a non-data record](https://github.com/apache/arrow/blob/apache-arrow-23.0.1/cpp/src/parquet/column_reader.cc#L384-L393)
and [continue reading](https://github.com/apache/arrow/blob/apache-arrow-23.0.1/cpp/src/parquet/column_reader.cc#L445-L449)
in the same `NextPage()` call. A leading index page would become part
of the measured header. Matching totals could then hide an incorrect
data-page offset.

Require independent evidence that the first physical header at the
expected offset is V1 DATA_PAGE and that its length equals the measured
header length. Check page and chunk value counts against the group
row count, including nulls. Keep the separate normal decode. Arrow's
[uncompressed measurement path](https://github.com/apache/arrow/blob/apache-arrow-23.0.1/cpp/src/parquet/column_reader.cc#L548-L553)
does preserve the stored bytes.

### M5 · Specify a runnable benchmark and measure scratch reuse separately

[The performance check](plan.md#verification-at-each-handoff) (lines 532–560) assumes a single timed save.
The [driver](../../../zdf_pq/itest/zdfpqpersistencetest.cc#L306-L347)
currently batches two tiny exports and an overflow attempt in
`save-native`. Its [entry point](../../../zdf_pq/itest/zdfpqpersistencetest.cc#L461-L464)
takes a phase and directory. Opening SQLite also
[requires ZDB_MODULE](../../../zdf_pq/itest/zdfpqpersistencetest.cc#L102-L112).

Specify driver changes and example invocations for seeding each data
pattern, timing one codec in a fresh process and repeating saves.
Fix the schema, generator seed, row count, repetitions, idle interval,
sampling window and probe drain. Record sample counts so an empty
window cannot pass as a low-latency result.

Process peak RSS measures the high-water mark. Each
[save creates a new export](../../../zdf_pq/src/ZdfPqWrite.cc#L582-L585).
Check buffer capacities across comparable groups **within one export**
in the private writer test. Check retained process memory after completed
saves separately from peak RSS.

### M6 · State which performance and memory claims the build supports

[Verification](plan.md#verification-at-each-handoff) (lines 471–487) preserves the current Clang Debug tree.
The [final comparison](plan.md#verification-at-each-handoff) (lines 510–560) does not distinguish Debug
diagnostics from the matching Release runs required by
[Z's testing guide](../../../docs/testing.md#build-and-run).

Keep the [current configuration](../../../skills/build-and-test/SKILL.md)
for this handoff. Label its timings diagnostic. Record matching Release
runs with compiler, CPU, affinity and heap settings as pending. Also
track Clang ASan and LSan separately under
[build acceptance](../../../docs/build.md#acceptance). Memcheck covers
only the two executables named in the plan.

### M7 · Make the permitted file changes explicit

[Steps 1–13](plan.md#detailed-implementation-plan) (lines 263–469) mix phase-relative links, proposed
paths and read-only references. A reader reconstructing the write
scope has to distinguish those roles by reading each paragraph.

Add a repository-relative list of files to create and modify per stage,
including the Windows lock, private fixture, save test, driver and
documentation. Identify files touched at both handoffs. Exclude
unchanged references such as `cmake/ResolveBuild.cmake` and generated
build output. This fulfills the EGM standard's file boundary requirement.

## Nits

| ID | Location | Suggested clarification |
| --- | --- | --- |
| N1 | [Step 5](plan.md#detailed-implementation-plan) (lines 323–338) | Exercise a valid empty Snappy dictionary followed by an all-null optional string page. Check nulls and end of input to cover the [zero-length destination](plan.md#read-each-chunk-independently) (lines 130–139). |
| N2 | [Step 9](plan.md#detailed-implementation-plan) (lines 389–391) | Replace “expanded chunk count” with “expanded chunk size in bytes (H + U)”. |
| N3 | [Steps 11–12](plan.md#detailed-implementation-plan) (lines 426–460) | Require growth and shrinkage separately for Snappy and Zstd. Keep equality for Raw. |
| N4 | [Verification](plan.md#verification-at-each-handoff) (lines 473–486) | Both build-tree descriptions match this checkout. State the required suite selectors and confirm all three suites are registered so the procedure travels to other checkouts. |
| N5 | [Step 2](plan.md#detailed-implementation-plan) (lines 288–293) | Pair each package with its family in [setup-deps order](../../../scripts/setup-deps#L254-L266). Debian/Ubuntu uses `libsnappy-dev`, Fedora/RHEL and openSUSE use `snappy-devel`, and Arch uses `snappy`. |

## Review record

All three independent reviewers completed. The implementation readiness
and codebase reviewers applied the EGM implementation readiness standard.
The style reviewer checked clarity and evidence. Each received the same
38 workspace paths and nine approved external references.

The table maps each original finding to the merged issues above.
Severity belongs to the original finding. A merged issue carries the
highest severity reported for it.

| Reviewer | Major findings | Nits |
| --- | --- | --- |
| Implementation readiness | readiness-1-1 → M5, readiness-1-2 → M1, readiness-1-3 → M2 | readiness-1-4 → N1, readiness-1-5 → M7 |
| Codebase details | codebase-1-1 → M3, codebase-1-2 → M1, codebase-1-3 → M4, codebase-1-4 → M5, codebase-1-5 → M7 | codebase-1-6 → M6 |
| Style | style-1-1 → M6, style-1-2 → M5 | style-1-3 → N2, style-1-4 → N3, style-1-5 → N4, style-1-6 → N5 |

The plan passed all seven `scripts/zverify` checks. The three
[dependency probes](plan.md#verification-at-each-handoff) (lines 481–486) ran against the existing tree.
Only the interop selection added Apache Parquet. Neither production
selection requires Snappy yet. Local pkg-config reported Snappy 1.2.2,
libzstd 1.5.7 and Parquet 23.0.1. This was a document review. No
implementation build, runtime suite or benchmark was run.
