# Stage 9 — SBE and FIXP implementation readiness

The three blocker design decisions are recorded in the plan. The
independent interoperability gate remains open until the configured
Silverflash fixture demonstrates the selected handshake and recovery exchanges.

The original review covers [Detailed Implementation](plan.md#detailed-implementation),
lines 254–473 of `plan.md` at SHA-256
`976b6be1518dd3f7af95657f44cd3387298fccf07f2164bc09b23c1d34936b49`.
The design and codebase reviewers applied EGM's implementation-readiness
standard, which requires the plan to settle architectural decisions and leave
each slice buildable and testable.

| Independent reviewer | Result |
| --- | --- |
| Implementation readiness | Completed |
| Codebase details | Completed |
| Style | Completed |

## B1 follow-up — application-supplied header type

The plan's technical section already chooses a header layout through endpoint
configuration. The follow-up gives it a concrete form. The application supplies
a fixed header type when instantiating the endpoint. Its SBE field properties
identify the SBE header members and mark at most one stream length field with
`SBE::IncLength` or `SBE::ExcLength`. An inclusive length is the full frame
size. An exclusive length omits the framing prefix, whose size comes from the
header declaration. The framing prefix can be shorter than the combined
header when the length counts the SBE message header. With neither property,
the stream is fixed-only and Rx computes `sizeof(Header) + BlockLen` from
the transmitted root block length. Check catalog entries for repeating groups
and variable-length fields before using this profile. The published FIXP
control catalog needs an explicit framing length because it includes
variable-length data.

Once Rx has the declared fixed header extent, it reads the length and
dispatch fields at their declared offsets and byte orders. It adds the prefix
size for an exclusive length and checks the resulting extent against the header
size and configured frame limit. Once the full frame is available, Rx dispatches
by schema/template pair.
Tx writes the total extent for an inclusive length and subtracts the same
prefix size for an exclusive length before writing the field. Check catalog
compatibility with the endpoint's header at compile time when both are
available there.

Use an on-stack header object for alignment-safe parsing. Once Rx has
`sizeof(Header)` contiguous octets, copy exactly that many into the object
with `memcpy` and read its members. Use the existing Z byte-copy convention
of casting the destination to `void *`. Verify the wire size and member
offsets at compile time.

The following illustrative profile combines a big-endian framing length with
little-endian SBE fields to show that a protocol can specify different byte
orders within the combined header. Its field widths and byte orders are
example choices. The struct uses member alignment and the resulting natural
alignment.

```cpp
struct Header {
  alignas(2) ZuBigEndian<uint16_t>	length;
  alignas(2) ZuLittleEndian<uint16_t>	blockLen;
  alignas(2) ZuLittleEndian<uint16_t>	templateID;
  alignas(2) ZuLittleEndian<uint16_t>	schemaID;
  alignas(2) ZuLittleEndian<uint16_t>	version;
};

// After the fixed header bytes are available.
Header hdr;
memcpy(static_cast<void *>(&hdr), bytes.data(), sizeof(hdr));
uint16_t frameLen = hdr.length;
```

The sample has a two-byte framing length. Standard SOFH uses a four-byte
length marked `SBE::IncLength` and a two-byte encoding identifier before the
SBE header, so its declaration needs both framing fields and their exact wire
offsets. Slice 4 should also state how full-frame verification handles an unsupported
extension. Test mixed control and business traffic, a split header, an
unaligned header start, both explicit length conventions, fixed-only framing
without a length field, an incompatible catalog, and unexplained bytes after
a valid message prefix.
[Configured header](plan.md#integrating-fixp-with-managed-endpoints) · [Slice 4](plan.md#4-deliver-typed-fixp-traffic-through-the-managed-endpoint) · [SOFH and SBE headers](spec.md#message-framing) · [Z endian types](../../../zu/src/ZuByteSwap.hh) · [Existing Z byte copy](../../../zi/src/ZiMxIOCP.cc#L904)

## Blocker resolutions

### B2. Define delivery order across partial replay and receive pauses

Slice 5 names separate live and replay cursors. It does not say where to retain
later live messages behind a gap, how to charge and limit the backlog, or
which cursor advances when a frame is received but application admission pauses.
FIXP permits partial batches, correlates responses by request timestamp, and
requires `Sequence` each time live traffic resumes on this nonmultiplexed
profile. Define the outstanding request and remaining range, transitions
between replay and live traffic, and when queued input becomes eligible for
delivery or release. Add a deterministic test with a partial batch, intervening
live traffic, and an admission pause. Assert in-order, once-only delivery and
correct next sequence numbers after resuming. [Slice 5, Recovery](plan.md#5-recover-each-direction-independently-across-reconnect) · [FIXP 1.0, §§4.6.1–4.6.2.2](https://www.fixtrading.org/wp-content/uploads/download-manager-files/FIX_Performance_Session_Layer_V1.0.pdf)

**Resolution.** Slice 5 now resolves FIXP wire numbers through live and replay
cursors, feeds absolute sequence numbers into the existing bounded `SeqRx`,
and keeps one charged in-order pending frame across an application admission
pause. The handoff tests a partial replay with intervening live traffic on a
replacement TCP or TLS connection. [Updated slice 5](plan.md#5-recover-each-direction-independently-across-reconnect) · [Shared receive queue](../../../zfix/src/ZfixSeq.hh#L112)

### B3. Qualify an independent peer for the selected FIXP profile

The linked Silverflash candidate at commit
`ef066d2ffd4d123763e226c7caca1a976041e9f7` treats the SOFH length as payload
length. Its decoder reads the field as written, and its frame splitter adds
the six-byte header to that length. The Z plan uses a length that already
includes the header. The Silverflash schema also omits final-schema template
19. [Silverflash decoder](https://github.com/FIXTradingCommunity/silverflash/blob/ef066d2ffd4d123763e226c7caca1a976041e9f7/silverflash-core/src/main/java/io/fixprotocol/silverflash/frame/sofh/SofhFrameDecoder.java#L49-L54) · [Silverflash frame splitter](https://github.com/FIXTradingCommunity/silverflash/blob/ef066d2ffd4d123763e226c7caca1a976041e9f7/silverflash-core/src/main/java/io/fixprotocol/silverflash/frame/sofh/SofhFrameSpliterator.java#L89-L100) · [Silverflash schema](https://github.com/FIXTradingCommunity/silverflash/blob/ef066d2ffd4d123763e226c7caca1a976041e9f7/silverflash-core/src/main/resources/SBEschemaForFIXP.xml)

**Resolution.** Retain Silverflash as the initial candidate. The fixture
can express its framing with `SBE::ExcLength` and a six-byte excluded prefix.
The two pinned schemas match on templates 1–18, and template 19
(`MessageTemplate`) is out of scope. Qualify the roles and flows early.
Record both native-to-peer handshakes and the supported recovery exchange
at handoff. [Updated slice 6](plan.md#6-demonstrate-independent-interoperability-and-hand-off) · [Managed FIXP scope](requirements.md#managed-fixp-sessions)

## Major findings

### M1. Assign termination and finalization to specific slices

Slice 3 tests rejection of a finalized ID and slice 5 lists finalization as
new work. Assign graceful `Terminate` and transport unbinding, flow-specific
heartbeats, directional finish with an outstanding gap, and final identity
retirement to explicit handoffs. State which flow pairs may re-establish and
when logical state and history are cleared. Define the bounded policy for
rejecting retired identities. State what the managed state machine does with
valid mapped controls outside the selected profile, including `Context` and
`MessageTemplate`. [Slice 3, Transitions and Handoff](plan.md#3-encode-fixp-controls-and-establish-a-session) · [Slice 5](plan.md#5-recover-each-direction-independently-across-reconnect) · [FIXP 1.0, §§4.2, 4.4–4.5, 4.7](https://www.fixtrading.org/wp-content/uploads/download-manager-files/FIX_Performance_Session_Layer_V1.0.pdf) · [Bounded state requirements](../../../docs/guidelines.md#general-principles)

### M2. Acceptor link selection across sockets — resolved in plan

The application owns the logical links and can precreate a registry
keyed by UUID. The single-link server example can choose its link
in `accepted()`. The multi-session FIXP path learns the UUID from the
handshake and binds the connection only after lookup and admission.
The subsequent transport decision makes native late binding a prerequisite.
The accepted connection retains the socket, TLS state and buffered bytes
through admission. Verify failed lookup and stale close after replacement
on both transports. [Transport prerequisites](plan.md#transport-prerequisites) · [Server binding](plan.md#4-deliver-typed-fixp-traffic-through-the-managed-endpoint)

### M3. Specify shared wire admission and binary history contracts

`WireTx` already has an admission route that bypasses the classic nonzero
sequence check. It still stores classic `TxBody` and `TxContext`, derives
administrative reserve eligibility and reject statistics from TagValue, and
passes the classic body to completion. The history hook also carries a
TagValue body through ticketed asynchronous completion. Define the binary
payload and metadata at admission, reserve eligibility for sequenced
`Applied` and `NotApplied`, preservation of classic tracing and statistics,
and ownership after refusal, completion or teardown. Define the binary history
record, hook owner, requested range, result, and stale-ticket handling.
Test refusal and retry, teardown, and a history result after rebinding.
[Slice 4, Framing and output](plan.md#4-deliver-typed-fixp-traffic-through-the-managed-endpoint) · [Slice 5, Recovery](plan.md#5-recover-each-direction-independently-across-reconnect) · [Wire admission](../../../zfix/src/ZfixWire.hh#L103) · [History record](../../../zfix/src/ZfixTx.hh#L40) · [History completion](../../../zfix/src/ZfixLink.hh#L580)

### M4. Settle the typed callback and reply interface

Slice 4 leaves delivery open between a view and a materialized value. The
existing receive helper fixes `const Entry::Object &` for overload detection
and invocation, and reports a TagValue tag-35 error for a missing overload.
Specify the delivered type or catalog selection rule, the callback signature
and failure result, and how a FIXP entry declares permitted typed replies.
[Slice 4, Callbacks and lifetimes](plan.md#4-deliver-typed-fixp-traffic-through-the-managed-endpoint) · [Receive helper](../../../zfix/src/ZfixContext.hh#L86) · [Reply checks](../../../zfix/src/ZfixLink.hh#L533)

### M5. Fix the codec API and the limits of extension traversal

The first two slices list public operations and property precedence without
settling the declarations, signatures, or error and limit types. Specify the
schema, message, composite and group declaration forms and show their use at
the checked and trusted entry points. Counts alone do not identify a future
field's length or dimensions encoding. Define where the cursor gets that
information, the work and nesting limits, and the result and offset when it
cannot proceed. Test both a skippable extension and an unresolvable tail,
plus a short buffer that declares many empty group entries. [Slices 1 and 2](plan.md#1-load-and-save-a-fixed-block-message) · [SBE extension mechanism](spec.md#schema-extension-mechanism)

**Follow-up.** Slice 1 now specifies `ZfixSBE::MT<T, SchemaID, TemplateID>`
and `ZfixSBE::MTList<...>`, with the existing `zfix` type-list interface
and uniqueness by schema/template pair. [Slice 1](plan.md#1-load-and-save-a-fixed-block-message) · [Quote example](requirements.md#mapping-a-struct)

Slice 2 now follows Aeron's schema-driven traversal. It skips fixed
extensions using transmitted block lengths and walks variable structures
whose boundaries are known. It stops at the first unresolved boundary and
lets the caller discard the rest of the bounded frame. The independent
work limit and any remaining codec declarations still need specification.
[Slice 2](plan.md#2-complete-value-encodings-nested-groups-and-schema-evolution) · [Aeron versioning](https://github.com/aeron-io/simple-binary-encoding/wiki/Message-Versioning)

### M6. Make the unit and final verification gates runnable

The existing schema driver runs compiler-only cases and uses `Zfix` include
directories. Register runtime codec tests through `z_add_unit_tests` with
`ZfixFmt`, and state the schema driver's include target and compile-case
registration separately. Say whether a managed FIX configuration runs these
tests or they must be selectable from a standalone `fix_fmt` configuration.
Name the build targets and test selections at each handoff and the final
retained-context and reconnect memory-check command and passing result.
[Slice 1, Files and Handoff](plan.md#1-load-and-save-a-fixed-block-message) · [Slice 6, final checks](plan.md#6-demonstrate-independent-interoperability-and-hand-off) · [Current unit registration](../../../zfix/test/CMakeLists.txt#L1) · [Suite discovery](../../../cmake/ZTests.cmake#L44)

### M7. Resolve fixture ownership and build selection

Tracked Z-owned orchestration in `Peer.java` conflicts with the Node
requirements. Upstream framework programs run in their own runtime and are
acquired outside the checkout. The current interop parent also preflights
QuickFIX, OpenSSL and a pinned FIX44 dictionary before any child can be
included. Name the acquired peer entry point and the Z-owned runner, mark
`zfix/interop/sbe/CMakeLists.txt` as a new file, and describe selection and
missing-dependency behavior for both the SBE and existing QuickFIX suites.
[Slice 6, Fixture files](plan.md#6-demonstrate-independent-interoperability-and-hand-off) · [Node runtime rules](../../../docs/node.md#runtime-and-source-layout) · [Existing interop prerequisites](../../../zfix/interop/CMakeLists.txt#L1)

### M8. Specify the group and codec ownership assertions

The phrase “sibling groups after variable data inside an entry” can imply a
group following variable data at the same nesting level, which SBE prohibits.
Name the outer sibling and nested data and assert the next-entry and
next-sibling offsets. Set zero allocations as the passing threshold for fixed
reads and group iteration. Test that the borrowed span points into the input,
the owning field survives input reuse, and the saved octets survive source
reuse. [Slice 2, Handoff](plan.md#2-complete-value-encodings-nested-groups-and-schema-evolution) · [Worked mapping cases](requirements.md#additional-cases-for-design-review)

### M9. Verify both context lifetime and retention accounting

“Inspect retained bytes after teardown” leaves payload lifetime and byte
accounting indistinct. Require one resumed delivery, unchanged bytes in the
borrowed span while its context survives disconnect, and charges returning
to baseline after deferred work releases its last reference. [Slice 4, Handoff](plan.md#4-deliver-typed-fixp-traffic-through-the-managed-endpoint) · [Managed FIXP requirements](requirements.md#managed-fixp-sessions)

## Nit

- **N1. Name the control vectors.** Specify the exact UUID octets and present
  and null `NextSeqNo` cases for `Establish` and `EstablishmentAck`.
  [Slice 3, Handoff](plan.md#3-encode-fixp-controls-and-establish-a-session) · [Pinned schema](https://github.com/FIXTradingCommunity/fixp-specification/blob/af0e9d7eca87b2b7a9a1ace996dd3076013e37d2/v1-0-STANDARD/resources/SBEschemaForFIXP.xml)

## Verification

`scripts/zverify arc/zfix/010_sbe/plan.md` passed all seven checks. Peer
compatibility findings are from source inspection. Native builds, protocol
exchanges, and runtime tests were outside this document review.
