# 000 · Native Arrow interchange

The [goal](goal.md) explores Arrow support for Zdf. The
[design draft](design_draft.md) covers native Z batches, IPC streams and
files. The [current library](../../../zdf_arrow/README.md) links Zdf for
shared I/O contexts. Live subscribers can read IPC over shared memory
without opening a database.

The [implementation plan](plan.md) applies the [Z value conversions](conversions.md)
immediately on import and uses [Zcomp](../../../zcomp/README.md) to
read and write Zstandard and LZ4 Frame buffers in IPC streams and files.
These decisions supersede the original round-trip and compression goals.

## Implementation readiness after Zdf phase 014

The [Stage 9 reassessment](review_zdf_014/implementation_readiness_report.md)
assumes [direct text and bytes](../../zdf/014_bytes/plan.md) are complete.
The revised [callback contract](plan.md#callback-lifetimes) follows Zdf
without linking it. Consumers copy borrowed raw data and move decoded
storage to retain it. The plan now covers input retirement, cancellation
and mapping close. The [review status](review_zdf_014/implementation_readiness_report.md#follow-up)
identifies the remaining work, including unsupported Arrow type handling.
The review includes [proposed edits and tests](review_zdf_014/goldfish_review_report.md)
and a [snapshot of Arrow's schema](review_zdf_014/Schema.fbs.txt).

## Feature specification review

The [consolidated report](consolidated_review_report.md) maps each
finding to a proposed action. [Append-only live input](design_draft.md#live-source-order)
resolves A1. The [alternatives comparison](design_draft.md#alternatives-considered)
resolves A2 and explains why vertical integration and heap tracking
drive the native design. [Standalone batch ownership](design_draft.md#standalone-batch-ownership)
and [shared-memory interoperability](design_draft.md#shared-memory-with-an-apache-arrow-sender)
resolve A3. Memory budgets belong to applications (A4).
Native asynchronous delivery retires A5. [Direct batch delivery](design_draft.md#live-follow)
resolves A6. [Local failure reporting](design_draft.md#completion-and-failure)
resolves A7. The draft clarifies follower callbacks (A8) and empty
IPC inputs (A9). All nine findings are resolved in the design or retired.

The [initial architecture review](zoom_out_report.md) examines how a
live stream handles edits, slow consumers and failure. The
[comprehension test](comprehension_report.md) checks what a reader
can infer from the draft alone. The [critique](critic_report.md)
covers design, structure and style. The [second architecture review](intermediate_zoom_out_report.md)
checks the proposed remedies against project scope.

The original review used local copies of the Apache Arrow 26.0.1 specifications
for the [columnar format](review_sources/Columnar.html),
[C Data Interface](review_sources/CDataInterface.html) and
[C Stream Interface](review_sources/CStreamInterface.html). The last
two references document the earlier scope only.

## Implementation and verification

[ZdfArrow](../../../zdf_arrow/README.md) installs `Z::df_arrow` and implements
native batches, checked slices, selective ownership, V5 IPC streams and
indexed files, immutable dictionary versions and per-buffer Zcomp
compression. The Zi adapters post retained Rx ranges to the worker and
settle asynchronous Tx back on that worker. The live test runs a
publisher and a separate subscriber with bounded reuse notifications.
It also tests the Zi Rx handoff with a registered allocator and the
copy-before-post path.

The Clang 21.1.8 Debug build on Linux x86-64 built all three
`zdf_arrow-*-tests` targets. CTest ran `zdf_arrow-unit`,
`zdf_arrow-integration` and `zdf_arrow-interop` with
`-L '^zdf_arrow-(unit|integration|interop)$' --output-on-failure --no-tests=error`.
All three passed. The external Apache Arrow 23.0.1 peer reported both
LZ4 Frame and Zstandard support.

| IPC transport | Compression | Peer to ZdfArrow | ZdfArrow to peer |
| --- | --- | --- | --- |
| Stream | Plain | Pass | Pass |
| Stream | LZ4 Frame | Pass | Pass |
| Stream | Zstandard | Pass | Pass |
| File | Plain | Pass | Pass |
| File | LZ4 Frame | Pass | Pass |
| File | Zstandard | Pass | Pass |

The peer checked normalized dictionary values, nulls, UTC nanoseconds,
and actual compressed and fallback prefixes. Native tests also covered
regression cases for misaligned and fragmented input, source reuse,
file seek with an unreadable preceding record, dictionary extension
and replacement, and raw fallback in a fresh process without a codec
load.

Before the [dependency change](../001_vector_schema/index.md), the
original standalone build ran with `df` and `db` disabled.
Its resolved closure was `u;m;t;e;f;i;fb;comp;arrow` and its unit
suite passed. A CMake subscriber built against the staged package and
read a peer-produced plain IPC file. The staged package contained
neither codec module nor the peer. Link graph, archive symbol and ELF
dependency checks reached the C foundation dependencies and the
compiler runtime. ZdfArrow, Zdf and the two Zcomp plugins had no linked
Arrow SDK or external FlatBuffers runtime. System `libzstd` appeared
transitively through the host's C Binutils library, outside the IPC
codec path. There were no production consumers of `Z::df_arrow` to
rebuild in the checkout beyond the installed subscriber.

Memcheck reported zero errors and zero definitely or indirectly lost
blocks in the batch, stream, dictionary, file, live, heap and codec
cases, including the live and fallback child processes. Heap tests
checked reserve balances across arenas, per-ID fallback counters once
per ID, mapped lengths, oversized allocations and final codec release.

The change-scoped `scripts/zverify` run reported no findings or tool
errors. The verifier reported parser recovery around framework declarations and
peer macros. The native and peer builds checked those declarations and
expanded macros. `git diff --check` passed.

The current build verified Linux. The native suite exercised every
dictionary index width and signedness, omitted index type defaults,
and file dictionaries whose footer order differed from physical order.
A Windows build and multi-gigabyte interoperability fixtures were not run.

## Verification repairs

The [live handoff test](../../../zdf_arrow/itest/zdfarrowlivetest.cc) submits
a record synchronously from the schema retirement callback. The reader
queues its copy first so the worker receives both messages in order.
The [conversion tests](../../../zdf_arrow/test/ZdfArrowConvertTest.cc) cover
plain descriptors with alignment padding, short and oversized buffers,
and unsupported extension metadata. Native and imported schemas now
reject extension fields in the same validation step.
