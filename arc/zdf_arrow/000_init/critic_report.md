# Stage 7 · Critic review

Three independent reviewers read the [draft](design_draft.md), lines
1–157, and consulted all eleven approved sources. Design and structure
used the EGM feature specification standard. Style used the editorial
persona. All three completed their reviews.

## Design

### D1 · Blocker · Evaluate alternatives

[Overview](design_draft.md#overview) and [Live follow](design_draft.md#live-follow)
justify a single subscription but leave the library decision unexplained.
Compare the native library with a Zdf-only exporter and an external Arrow
runtime. Show how reuse, dependencies, implementation cost and supported
interchange paths affect the decision. The standard requires explicit
reasons for rejecting viable options.

### D2 · Blocker · A repeated trade can have the expected offset

[Live follow](design_draft.md#live-follow), lines 114–116 and 140–155.
Suppose the only trade matching an indexed subscription is at offset 5.
After delivery, insert a nonmatching trade before it. Zdf
[rewinds the follower](../../../zdf_db/src/ZdfDBRead.cc#L612),
[repeats the search](../../../zdf_db/src/ZdfDBRead.cc#L553) and
[resumes at the match](../../../zdf_db/src/ZdfDBRead.cc#L449).
The same trade now occupies offset 6, exactly the expected offset.
Test this case. Either require an append-only source, obtain independent
edit information or limit detection to visible jumps.

### D3 · Major · Ownership and input boundaries

[Goals](design_draft.md#goals), lines 65–88. Describe who retains metadata
and buffers through C moves, pending writes and reader teardown. State the
trust assumptions for C producers. For external IPC, bound framing,
verify FlatBuffers metadata on entry and check body ranges before use.
Consult the [C Data contract](review_sources/CDataInterface.html),
[Zfb](../../../zfb/README.md) and [Zi](../../../zi/README.md#buffers-and-streams).

### D4 · Major · Dictionary limits and retained versions

[Goals](design_draft.md#goals), lines 70–82, and
[Live follow](design_draft.md#live-follow), lines 118–139. A bounded
queue leaves dictionary growth and retained versions outside the budget.
Copying the full dictionary per label can cost quadratic work. Define
entry and byte budgets, behavior at index or size limits and when old
versions can be reclaimed. Separate producer storage from batches held
by consumers. [Zdf limits](../../zdf/011_strings/plan.md#design-decisions)
apply only to Zdf.

### D5 · Major · Cancellation across the C interface

[Goals](design_draft.md#goals), lines 70–77, and
[Live follow](design_draft.md#live-follow), lines 131–139.
The [C Stream interface](review_sources/CStreamInterface.html) has no
cancel callback and offers no general thread safety guarantee. Provide
a separate wakeup path for Z-owned or cooperating producers. Serialize
release after the active call returns. Describe how shutdown handles
a foreign producer still blocked in a call.

### D6 · Major · Distinguish IPC failure from completion

[Live follow](design_draft.md#live-follow), lines 132–146. Closing
between batches can be a successful [IPC end](review_sources/Columnar.html).
Define who receives a terminal status with both offsets and test that
the recipient can distinguish failure from clean completion.

## Structure

The draft has one title and five consistently nested sections. The
standard requires coverage and leaves heading names to the author.

- **S1 · Blocker · Whole draft.** Compare the shared batch design with
  a C Data bridge alone or separate memory and IPC representations.
  Give concrete reasons behind the choice.
- **S2 · Major · Goals and Live follow.** The detailed workflow is for
  the separate adapter. Trace a standalone batch through C exchange and
  Zfb/Zi IPC, including ownership. Identify live follow as downstream.
- **S3 · Major · Goals and Live follow.** Explain risks and mitigations
  for external IPC, producer trust and memory growth from dictionaries
  and retained batches.
- **S4 · Nit · Lines 28, 109, 134 and 140.** Refresh links to
  [ColumnBuffer](../../../zdf_db/src/ZdfDBRead.hh#L35),
  [follow](../../../zdf_db/src/ZdfDBTable.hh#L132),
  [FollowCtrl](../../../zdf_db/src/ZdfDBRead.hh#L154) and
  [inserted](../../../zdf_db/src/ZdfDBRead.cc#L612).

## Style

- **T1 · Nit · Overview, lines 18–21.** Name in-process exchange, streams
  and files. “The same options” could imply access to a Zdf subscription
  without a database.
- **T2 · Nit · Goals, lines 83–84.** Distinguish a schema with no batches,
  a batch with zero rows and zero input bytes. State what the independent
  peer should accept.
- **T3 · Nit · Live follow, lines 127–129 · CALIBRATE.** Identify the
  public `CaughtUpFn` passed at subscription. `FollowCtrl::caughtUp()`
  is private.
