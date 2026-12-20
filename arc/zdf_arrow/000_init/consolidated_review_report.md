# ZdfArrow · Consolidated feature review

**Both blockers are resolved in the design.** A1 specifies
[append-only live input](design_draft.md#live-source-order).
A2 records [why the library is native](design_draft.md#alternatives-considered).
All nine findings are resolved in the design or retired. A3 records
[standalone batch ownership](design_draft.md#standalone-batch-ownership)
and assigns the verification work.

Seven independent reviewers completed Stages 5–8 on the same
[draft](design_draft.md) before the A1 and A2 revisions, lines 1–157.
Stage 6 used the draft alone.
The other stages used eight linked workspace files and three
[Arrow 26.0.1 references](index.md#feature-specification-review).
The Zdf source references below use checkout `a174cb0c1`. These are
design findings. Stage 9 was excluded because there is no implementation
plan. No runtime or interoperability tests ran.

## 🔴 Blockers

### A1 · Resolved in design · Define the live delivery guarantee

The original [live follow design](design_draft.md#live-follow) relied
on consecutive offsets. Consider an indexed subscription
starting at key 20 with two rows.

| Event | Matching trade | Next expected offset |
| --- | --- | --- |
| Read keys 10 and 20 | Trade B at offset 1 | 2 |
| Insert key 15 before B | B moves to offset 2 | 2 |
| Zdf repeats the lookup | B arrives again at offset 2 | The offset check accepts B |

[Insertion resets the search](../../../zdf_db/src/ZdfDBRead.cc#L612).
[The follower locates the match again](../../../zdf_db/src/ZdfDBRead.cc#L449).
The client can count B twice. A rewind followed by a purge can also
mask a change.

**Adopted decision.** [Live exports](design_draft.md#live-source-order)
assume appends in arrival order. Finish positional inserts from a
disordered file before subscribing. This excludes the sequence above
and removes the need for a Zdf edit generation. Offset checks still
detect retention gaps. The [adapter checks](design_draft.md#adapter-checks)
cover late exchange timestamps in arrival order.

### A2 · Resolved in design · Explain the library choice

**Adopted decision.** Vertical integration and heap tracking drive the
choice of a native shared batch. The [alternatives comparison](design_draft.md#alternatives-considered)
covers the external runtime, Zdf-only exporter and
separate IPC model. [Goal 7](design_draft.md#goals) adds a release
check using Z heap counters.

## 🟡 Major actions

### A3 · Resolved in design · Standalone batch ownership and tests

[Standalone batches](design_draft.md#standalone-batch-ownership) retain
their backing after reader closure. [Pending writes](design_draft.md#ipc-writes-and-shutdown)
retain metadata and data through completion. A consumer that can outlive
a Zi allocator receives independent storage for the affected buffers.
[Shared memory](design_draft.md#shared-memory-with-an-apache-arrow-sender)
uses standard IPC bytes and local mapping owners. Live reuse requires
transport coordination.

The [standalone checks](design_draft.md#standalone-checks) cover lifetime,
shutdown and interoperability. The [adapter checks](design_draft.md#adapter-checks)
cover Zdf behavior. Implementation and test execution remain pending.

### A4 · Resolved · Applications own memory policy

[design_draft.md · Non-Goals](design_draft.md#non-goals) assigns input,
dictionary and retention budgets to the application. It decides
how to respond when a budget runs out. Format bounds, ownership and
release of Z allocations remain library responsibilities.

### A5 · Retired · Cancellation of a foreign blocking call

[Native streaming](design_draft.md#goals) delivers batches asynchronously.
There is no foreign blocking call to interrupt. The
[adapter](design_draft.md#live-follow) still stops the follower on its
shard and keeps callback state alive through completion.

### A6 · Resolved · Deliver completed batches directly

[Live follow](design_draft.md#live-follow) delivers each completed
batch directly to a callback or IPC writer. The application owns any
queue and decides when to pause or resume. Network connections follow
[Zi's slow receiver rule](../../../docs/io.md#slow-receivers).

### A7 · Resolved · Report export failure locally

[Completion and failure](design_draft.md#completion-and-failure) assigns
source errors and retention gaps to local completion and output errors
to Zi. An IPC close can look successful to a peer. Applications needing
remote confirmation provide it through their transport or protocol.

## 🟢 Nits

- **A8 · Resolved.** [Live follow](design_draft.md#live-follow) links
  the source declarations, defines the shard and identifies the local
  application as the recipient of the replay notification.
- **A9 · Resolved.** The [overview](design_draft.md#overview) names all
  three paths. [Goal 5](design_draft.md#goals) distinguishes zero batches
  from one zero-row batch and treats zero bytes at EOF as an error.

## Traceability matrix

The comprehension findings are numbered C1–C3 in their original order.

| Stage | Findings | Action |
| --- | --- | --- |
| [5 · Architecture](zoom_out_report.md) | Z1 | A6 |
| 5 | Z2, I1 | A7 |
| 5 | Z3 | A1, A8 |
| 5 | I2 | A1 |
| [6 · Comprehension](comprehension_report.md) | C1 | A3 |
| 6 | C2, C3 | A8 |
| [7 · Critique](critic_report.md) | D1, S1 | A2 |
| 7 | D2 | A1 |
| 7 | D3 | A3, A4 |
| 7 | D4, S3 | A4 |
| 7 | D5 | A5 |
| 7 | D6 | A7 |
| 7 | S2 | A3 |
| 7 | S4, T3 | A8 |
| 7 | T1, T2 | A9 |
| [8 · Architecture](intermediate_zoom_out_report.md) | M1 | A1, A3 |
| 8 | M2 | A6, A7 |
| 8 | M3 | A3, A4, A5 |
| 8 | M4 | A2 |

M4 concerns how much space to spend on alternatives. D1 and S1 set the
severity of the missing evaluation. A1 follows M1 by restricting the
live contract and leaving Zdf unchanged.
