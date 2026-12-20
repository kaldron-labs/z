# Goldfish annotated review report

**Original target** · [ZdfArrow implementation plan, lines 433–654](../plan.md#detailed-implementation-plan)

Round 1, Stage 9. The [review record](implementation_readiness_report.md#review-record)
maps every reviewer observation to the items below. Each item is a
**PROPOSE FIX**. The [follow-up](implementation_readiness_report.md#follow-up)
records subsequent changes. The [current contract](../plan.md#callback-lifetimes)
supersedes the original B1 proposal for reference-counted batch delivery
and the B2 and N3 proposals for keeping transport reads alive past
callback return. The original suggestions and line numbers follow.

## Blockers

### B1 · Native construction and delivery

**Readiness and codebase details** · [Slice 1, lines 465–480](../plan.md#1-share-a-native-batch-in-memory),
[slice 2, lines 501–513](../plan.md#2-exchange-normalized-columns-through-a-plain-stream) and [slice 4, lines 568–573](../plan.md#4-deliver-live-batches-and-exercise-compressed-ipc).

Owned ranges alone leave the caller to guess whether the library consumes,
retains or copies a span. A dataframe can recycle both slot descriptors
and the data they reference. A later worker cannot recover expired bytes.

**Proposed edit.** Add a declaration table beside the slice 1 public header
task. Specify these contracts and include the signatures for each overload
in the plan before coding.

- Construct an ordered schema by copying the field descriptors, names and
  supported metadata. Return a retained schema or a `ZeException`.
  Bind columns by ordinal. Define the typed input, normalized representation,
  null sentinel and accessor result for each supported field.
- Define a retained range as a read-only byte span within one immutable
  allocation and a shared owner held through `ZmRef`. Multiple ranges may
  share one owner. Require a lifetime guarantee covering the final slice
  or write. Check the extent and alignment before accepting the range.
- Provide distinct `Array::retain` and `Array::copy` factories.
  The latter consumes borrowed values synchronously. Pack text and binary
  directly into final payload and checked Int32 offsets. Copy label bytes
  in dictionary construction. Retain no input descriptors after the call.
  Validate UTF-8 only on text. Accept empty spans as null.
- Return a checked batch or error from construction and slicing. Deliver
  `ZmRef<RecordBatch>` to callbacks. Define the result and callback types
  for each endpoint. Reject a write synchronously before taking ownership
  or accept it with one completion. Never issue a completion for a rejected
  write. Define when input can be reused in each case.

**Acceptance.** Use Z-only producers. Copy three rows of transient text
and bytes, including an empty span, one zero byte and binary data that
is invalid UTF-8. Overwrite both the descriptors and the backing before
reading a retained slice or completing a delayed write. Repeat for labels
in slice 3. Check the original values, validity and offsets. For owned
input, check address identity and one final release. Include an input
larger than 4,093 bytes to catch accidental storage limits.

### B2 · Cancellation and retirement

**Readiness** · [Stream processing, lines 508–513](../plan.md#2-exchange-normalized-columns-through-a-plain-stream) and
[live delivery, lines 568–601](../plan.md#4-deliver-live-batches-and-exercise-compressed-ipc).

A reader can stop while a worker holds input or a consumer holds a slice.
Closing the only context that can retire those bytes leaves cleanup stranded.

**Proposed edit.** Add the following sequence to slice 4 and use the same
callback rules for slice 2.

1. Serialize publication on the application worker. Close admission on
   cancellation or the first terminal failure. Let the active callback
   return and check cancellation before delivering the next batch, even
   from the same feed.
2. Stop ingress and drain Rx. Join accepted decode and encode work with
   asynchronous continuations before completing the Tx drain. Settle
   each accepted write once and publish one terminal result. Never wait
   synchronously on an I/O thread.
3. Borrow transport bytes only when a transport owner can accept retirement
   independently of the reader until the last release. Post retirement
   to that owner on final release, even from a different worker. Otherwise
   copy before delivery or before posting if the source expires sooner.
   Complete allocator teardown only after dependent buffers retire.

**Acceptance.** Cancel inside the first of two callbacks from one feed.
Observe one batch and one terminal result. Repeat during a partial write.
Close the reader, release the last borrowed slice on another worker and
observe one retirement on the owning context before allocator shutdown.

### B3 · Unsupported metadata alternatives

**Codebase details and readiness** · [Wire mappings, lines 489–500](../plan.md#2-exchange-normalized-columns-through-a-plain-stream).

The [Zfb union verifier](../../../../zfb/src/Zfb.hh#L2059-L2073) traverses
mapped payloads before a later type switch can reject an unsupported tag.

**Proposed edit.** In `ZdfArrowWire.cc`, use bounded Zfb table, vector and
field checks to read the message discriminator first. For schemas in a
stream or footer, check each field's type tag before following its union
offset. Stop at an unsupported tag. Preserve the original ordinal for
every supported alternative. Run typed verification of accepted metadata
before exposing views. Leave Zfb unchanged.

**Acceptance.** Supply a valid unsupported Interval and independently
encoded Duration and LargeUtf8 fields. Verify the latter retain their
[original ordinals](Schema.fbs.txt#L450-L477). Exercise stream and footer
schemas. Instrument the check to show that an unsupported payload was
never visited.

## Major findings

### M1 · Wire defaults and test sequencing

**Codebase details and style** · [Slice 2, lines 489–520](../plan.md#2-exchange-normalized-columns-through-a-plain-stream) and
[slice 3, lines 547–551](../plan.md#3-retain-dictionary-versions-and-seek-in-files).

The Zf integer fallback can turn an omitted zero into a null sentinel.
A dictionary fixture also depends on a later slice.

**Proposed edit.** In the private wire declarations, set explicit
`Deflt<0>` for integral fields with a wire default of zero. Encode
schema-specific nonzero defaults, including Decimal width 128, Time
width 32 and the millisecond defaults for Date, Time and Duration.
Compare omitted fields with explicit equivalents in independent fixtures.
Test zero record length and the default decimal width in slice 2. Limit
that slice to plain conversion rows. Move dictionary ID zero and omitted
`indexType` to slice 3 and expect signed Int32 for an absent index type.
Check codec zero in slice 4. See the [Arrow schema](Schema.fbs.txt#L494-L505).

### M2 · Dictionary use before the first base

**Readiness** · [Slice 3, lines 536–555](../plan.md#3-retain-dictionary-versions-and-seek-in-files).

Conflating a delivered empty dictionary with a received base could let a
delta through before any wire definition.

**Proposed edit.** Deliver an all-null pre-base column with an immutable
empty label set and null codes. Keep the reader's ID unresolved. Reject
a delta until a base arrives. For a new output stream or file, emit an
empty base before that first all-null batch. A later dictionary extending
that empty base can be emitted as a delta. Verify the old batch still has
empty labels after the reader receives the real base. Re-export the old
batch and check the same nulls with an independent reader.

### M3 · Mapping cleanup

**Readiness and codebase details** · [File reader, lines 542–546](../plan.md#3-retain-dictionary-versions-and-seek-in-files)
and [resource tests, lines 579–596](../plan.md#4-deliver-live-batches-and-exercise-compressed-ipc).

A counter can fall to zero while the underlying view remains mapped.

**Proposed edit.** Give each successful mapping one noncopyable backing
object. Its final release calls `ZiMMapFile::close()` exactly once, including
when validation fails after mapping. Share that object across the reader,
batches, dictionaries, slices and pending writes. Test a real mapping
through reader close and final release. Observe the actual close and
cleared view in addition to the mapped byte balance. Repeat with a failed
footer check.

### M4 · Paths shared by clients in one process

**Readiness, codebase details and style** · [Codec tests, lines 563–591](../plan.md#4-deliver-live-batches-and-exercise-compressed-ipc)
and [deployment guidance, lines 626–632](../plan.md#5-verify-independently-and-publish-the-interface).

[Zcomp](../../../../zcomp/src/Zcomp.cc#L63-L98) retains a binding for the
process lifetime. Independent instances still require identical path strings.

**Proposed edit.** Document how applications derive the same full path
for both clients using [the configured directory and platform filename](../../../zdf/014_bytes/plan.md#store-configuration-and-codec-lifetime).
Use separate instances per worker. In fresh processes, bind first with
a Zcomp fixture and then with ZdfArrow, and reverse the order. Require
successful same-path loads with distinct instances and an explicit error
for a conflicting path. Run plain IPC in a fresh executable with neither
plugin available, before any successful load. Verify requested compression
reports an unavailable codec. Keep Zdf out of these tests.

### M5 · Standalone interop execution

**Codebase details** · [Component roles, lines 453–458](../plan.md#1-share-a-native-batch-in-memory) and
[peer driver, lines 605–625](../plan.md#5-verify-independently-and-publish-the-interface).

The integration suite might have built plugins that the interop driver
cannot build or locate independently.

**Proposed edit.** Register `ZdfArrowInteropTest` with direct build
dependencies on `Zcomp_lz4` and `Zcomp_zstd`. Use
[the existing TAP pattern](../../../../zcomp/interop/CMakeLists.txt#L6-L12)
to supply both target filenames. Pass the separately built executable
through `ZDF_ARROW_PEER`. Define peer arguments in order as operation
(`write` or `check`), transport (`stream`, `file` or `mapped`), codec,
case and path. Use the TAP workspace for artifacts, clean them after
each case and enforce a bounded timeout. Fail on a missing executable,
missing required codec, timeout or nonzero exit. Exercise the explicitly
selected interop suite without first building integration tests.

### M6 · Evidence for independent deployment

**Readiness and codebase details** · [Configuration, lines 440–444](../plan.md#detailed-implementation-plan)
and [final handoff, lines 634–648](../plan.md#5-verify-independently-and-publish-the-interface).

The current full installation can mask dependencies. The target graph
and the loaded libraries answer different questions.

**Proposed edit.** Keep the existing build tree. Separately resolve
`df_arrow` with roles off and `df;db` disabled. Record the closure and reject
unexpected dependencies. Create temporary `CMakeLists.txt` and `main.cc`
under the verification workspace. Build the subscriber against a staged
installation containing only the required component set. Run plain IPC
without plugins and inspect the loaded libraries. Record Zdf's production
closure separately and audit its configured plugin set, including Snappy,
against goal 7. Keep the optional peer outside both production closures.

## Editorial findings

| ID and reviewer | Location and reason | Proposed edit |
| --- | --- | --- |
| N1 · Style | [517–519](../plan.md#2-exchange-normalized-columns-through-a-plain-stream), ambiguous time | Replace “subsecond negative times” with “a timestamp one nanosecond before the Unix epoch and a rejected negative time of day”. |
| N2 · Style | [552–555](../plan.md#3-retain-dictionary-versions-and-seek-in-files), ambiguous file cases | Name a schema-only file and a file with one zero-row batch. Require the file writer to reject a write that would replace a dictionary. |
| N3 · Style | [582–586](../plan.md#4-deliver-live-batches-and-exercise-compressed-ipc), two reuse paths | In one run, assert a held borrowed slice prevents reuse until final release. In a second, overwrite the retired source and check the retained copy byte for byte. |
| N4 · Style | [628–631](../plan.md#5-verify-independently-and-publish-the-interface), unclear assignment | Add the module link to README.md, peer requirements and plugin paths to docs/dependencies.md, and suite selectors to docs/testing.md. |
