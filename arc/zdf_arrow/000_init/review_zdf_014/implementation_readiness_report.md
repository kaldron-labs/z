# ZdfArrow implementation readiness after Zdf phase 014

## Follow-up

The revised [callback contract](../plan.md#callback-lifetimes) supersedes
the original retention proposals below. Consumers copy borrowed raw
data before returning and move owned decoded data to keep it. The
[teardown sequence](../plan.md#live-shared-memory-and-teardown) retires
input independently of any saved slice. This addresses the lifetime
part of B1, B2, M3 and N3 in the plan. The remaining public declarations
in B1, metadata verification in B3 and unrelated findings remain open.
No implementation or independent re-review has verified this revision.
The line numbers, hashes and findings below describe the reviewed draft.

## Original Stage 9 decision

**Decision · Revise before implementation.** The [five implementation slices](../plan.md#detailed-implementation-plan)
leave three decisions unresolved that affect the first public API, safe
shutdown and metadata verification. Keep ZdfArrow standalone. Phase 014
changes how a producer supplies borrowed values and how a process loads
codecs. It gives ZdfArrow no reason to link Zdf.

This Stage 9 review covers [plan.md lines 433–654](../plan.md#detailed-implementation-plan)
on 2026-12-17. The earlier sections supply requirements. The
[proposed edits and acceptance tests](goldfish_review_report.md)
record the original recommendations.

## What changes with Zdf

Use the [phase 014 contract](../../../zdf/014_bytes/plan.md) wherever
the live checkout is still transitioning. The earlier draft's
[assumption that every string has a dictionary](../design_draft.md#the-problem)
is obsolete. Its [bulk follow approach](../design_draft.md#live-follow)
still fits the separate adapter.

| Source | What crosses the boundary | Consequence for ZdfArrow |
| --- | --- | --- |
| Keyed series String | Borrowed label text. The storage codes stay private. | A producer can build a dictionary per projected symbol column. Never infer a shared dictionary from equal codes or from the span type. |
| Non-key series String and Bytes | Direct text and binary spans. Empty means null. A single zero byte is present. | Offer plain Utf8 and Binary construction. Validate text only. Preserve arbitrary binary data. |
| Finite dataframe read and bulk follow | Only the filled slots are current. A pause can protect the slots from reuse, but their borrowed payloads still expire on callback return. | Finish copying variable data into retained offsets and payloads before returning. A retained outer span or a posted copy is too late. |
| Standalone direct series | Raw values can shadow pinned bytes. Decoded arrays own their storage. Calling `own()` during delivery covers both cases. | This array contract belongs to standalone Zdf readers. Dataframe callbacks provide no such ownership transfer. |
| Numeric dataframe columns | Integer reads use `int128_t`. Time reads use decimal seconds relative to a series epoch. | The adapter applies declared widths, sentinels and epochs. The intermediate integer width does not require Arrow Int128 support. |

See [field selection](../../../zdf/014_bytes/plan.md#dataframe-series),
[ownership](../../../zdf/014_bytes/plan.md#read-ownership),
[batch pinning](../../../zdf/014_bytes/plan.md#pinning-direct-values) and
[bulk delivery](../../../../zdf_db/README.md#following-batches).
The [4,093-byte limit](../../../zdf/014_bytes/plan.md#goals) applies to
individual direct Zdf values. Dataframes use raw direct fields. Optional
standalone compression has a per-value tag. Neither the cap nor the tag
belongs in Arrow IPC. A future recorder must handle the storage limit
before committing a row. Recording and the adapter remain
[outside this plan](../plan.md#non-goals).

## Blockers

### B1 · Specify how a native batch retains or copies data

[Slice 1, lines 465–480](../plan.md#1-share-a-native-batch-in-memory) calls for owned ranges.
The [API contract](../plan.md#native-api-and-ownership) also promises
a copy path. Neither the range owner nor the public creation operations
are defined. Copying an array of spans alone leaves every payload borrowed.
A pending write could then observe a later batch's bytes. Specify the
installed declarations, storage lifetimes and synchronous copy boundary
before implementing readers or writers. Include binary data in slice 2
and dictionary labels in slice 3.

### B2 · Define cancellation and final retirement across workers

[Slice 2, lines 508–513](../plan.md#2-exchange-normalized-columns-through-a-plain-stream) and
[slice 4, lines 568–586](../plan.md#4-deliver-live-batches-and-exercise-compressed-ipc) leave two cases undecided.
If the first callback cancels a combined feed, can the second callback
run? If the last slice is dropped on another worker after reader close,
what can still retire the read? Establish when admission stops, who
drains accepted work, and how long the retirement context stays alive.
Follow [Zi allocator lifetime](../../../../docs/io.md#allocator-registration)
and [Rx then Tx teardown](../../../../docs/io.md#teardown).
The reader must be able to close while a delivered batch remains usable.

### B3 · Check unsupported union tags before visiting payloads

[Slice 2, lines 489–500](../plan.md#2-exchange-normalized-columns-through-a-plain-stream) preserves all Arrow
union positions and uses Zfb verification. The plan also requires
[rejection without following unsupported payloads, lines 274–277](../plan.md#ipc-metadata-streams-and-files).
An unsupported [Interval precedes supported Duration](Schema.fbs.txt#L450-L477).
Simply filling unused positions with placeholders fails this requirement.
[AsUnion verification](../../../../zfb/src/Zfb.hh#L2059-L2073) resolves the
payload offset and dispatches every in-range alternative. Define a
bounded tag check for messages, schema fields and footer schemas before
that traversal. The existing [Verifier primitives](../../../../zfb/src/Zfb.hh#L380-L405)
allow this inside ZdfArrow.

## Major findings

| ID | Plan location | Evidence and consequence |
| --- | --- | --- |
| M1 | [Wire defaults and conversion tests, lines 489–520](../plan.md#2-exchange-normalized-columns-through-a-plain-stream) | [Zfb](../../../../zfb/src/Zfb.hh#L1380-L1385) reads absent scalars using field defaults. [Zf integers](../../../../zf/src/ZfStruct.hh#L2530-L2532) fall back to null sentinels. Omitted zero lengths or IDs can therefore change meaning. Declare explicit defaults. Slice 2 also requests dictionary fixtures before dictionary support exists. |
| M2 | [Delayed dictionaries, lines 536–555](../plan.md#3-retain-dictionary-versions-and-seek-in-files) | [Arrow permits an all-null batch before the dictionary](../review_sources/Columnar.html#ipc-streaming-format). The array contract expects a dictionary. Define what that batch exposes and exports, and keep the missing wire base distinct from an empty delivered dictionary. |
| M3 | [File lifetime, lines 542–546](../plan.md#3-retain-dictionary-versions-and-seek-in-files) and [accounting, lines 592–596](../plan.md#4-deliver-live-batches-and-exercise-compressed-ipc) | [ZiMMapFile](../../../../zi/src/ZiFile.hh#L266-L356) has no destructor calling its own close. [Base destruction](../../../../zi/src/ZiFile.hh#L151-L177) alone can leave the view mapped. The final owner must call [ZiMMapFile::close](../../../../zi/src/ZiFile.cc#L760-L784) explicitly. Heap balances cannot demonstrate unmapping. |
| M4 | [Codec setup and tests, lines 563–591](../plan.md#4-deliver-live-batches-and-exercise-compressed-ipc) | [Zcomp](../../../../zcomp/src/Zcomp.cc#L63-L98) binds each kind to one literal path per process. [Zdf](../../../../zdf_db/src/ZdfDBStore.cc#L169-L189) constructs it from a directory and platform filename. Different spellings of the same file can break the second client. A binding in another process cannot contaminate a no-plugin test. |
| M5 | [Independent peer, lines 605–625](../plan.md#5-verify-independently-and-publish-the-interface) | [Role selection](../../../../cmake/ZComponents.cmake#L173-L191) resolves components. [TAP registration](../../../../cmake/ZTests.cmake#L330-L335) adds the driver to the suite. Neither supplies its plugin build edges, module paths or peer invocation protocol. A clean interop-only run could fail despite a passing integration run. |
| M6 | [Build selections, lines 440–444](../plan.md#detailed-implementation-plan) and [installed consumer, lines 642–648](../plan.md#5-verify-independently-and-publish-the-interface) | The selected tree includes all components and explicit Zdf suites. [Installed package discovery](../../../../cmake/zofConfig.cmake.in#L3-L11) resolves the entire installation. That test cannot demonstrate a build with df and db deselected. [Goal 7, lines 90–98](../plan.md#goals) also requires a separate Zdf dependency audit. |

## Editorial findings

- **N1** · [Lines 517–519](../plan.md#2-exchange-normalized-columns-through-a-plain-stream) conflate a negative timestamp with a negative time of day.
- **N2** · [Lines 552–555](../plan.md#3-retain-dictionary-versions-and-seek-in-files) leave the empty file cases and dictionary replacement assertion implicit.
- **N3** · [Lines 582–586](../plan.md#4-deliver-live-batches-and-exercise-compressed-ipc) combine two mutually distinct reuse tests. A retained borrow delays reuse. A copy survives immediate reuse.
- **N4** · [Lines 628–631](../plan.md#5-verify-independently-and-publish-the-interface) assign four documentation topics to three documents using “respectively”.

## Review record

All three fresh-context reviewers completed round 1. Implementation
readiness and codebase details used the implementation-readiness
standard. Style used its persona alone. Each reviewed the same target
range. The 20 observations below map to 13 issues. The highest severity
sets each combined priority. This round did not converge.

| Reviewer | Blocker | Major | Nit |
| --- | --- | --- | --- |
| Implementation readiness | readiness-1-1 → B1, readiness-1-2 → B2 | readiness-1-3 → B3, readiness-1-4 → M2, readiness-1-5 → M3, readiness-1-6 → M4, readiness-1-7 → M6 | None |
| Codebase details | codebase-1-1 → B3 | codebase-1-2 → B1, codebase-1-3 → M1, codebase-1-4 → M3, codebase-1-5 → M4, codebase-1-6 → M5, codebase-1-7 → M6 | None |
| Style | None | style-1-1 → M4, style-1-2 → M1 | style-1-3 → N1, style-1-4 → N2, style-1-5 → N3, style-1-6 → N4 |

The working tree at `22fdc6311` included ongoing Zdf work. The
review used [phase 014](../../../zdf/014_bytes/plan.md) as complete
by assumption. No conclusion about its implementation or test status
follows. The [snapshot](Schema.fbs.txt) preserves the plan's approved
[Apache Arrow source](https://github.com/apache/arrow/blob/main/format/Schema.fbs#L377-L418)
from main. The implementation still needs to pin its schema revisions.

| Input | SHA-256 |
| --- | --- |
| ZdfArrow plan | `922d341588389d474b15ff5a517adf28aa861c263b05057b7c49c0baa77f8b1e` |
| Zdf phase 014 plan | `13498df9eebd803ee5e3f5cee7ed8eb125dd74c8e953ebc8c2eff80a7d3db810` |
| Arrow Schema.fbs | `c5187ee92f011736e3877f22372869aaf11930fb176eb63fa942d39a9a11be8d` |

## Checks performed

- `scripts/zverify arc/zdf_arrow/000_init/plan.md` passed all seven checks.
- A temporary CMake script used a copy of [the registry](../../../../cmake/ZComponents.cmake)
  with the proposed public `i` and private `fb;comp` dependencies.
  With test roles off and `df;db` disabled, the resolver returned
  `u;m;t;e;f;i;fb;comp;arrow`. The current production `df` closure
  resolved separately to `u;m;t;e;f;i;fb;v;db;comp;df`.
- No build tree was reconfigured. Compilation, installed-consumer,
  runtime, interoperability and leak tests await implementation.
