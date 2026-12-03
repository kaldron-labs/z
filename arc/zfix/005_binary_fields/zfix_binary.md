# zfix dual-tagged binary fields

## Contract

Add `ZuFieldProp::FIX::Binary<Tag>` so one logical field can declare
`FIX::ID<4200>, FIX::Binary<4201>`. Its type code must be exactly
`ZfFieldTC::String` or `ZfFieldTC::Bytes`.

The wire representation is:

```text
4200=<decimal octet count><SOH>4201=<exactly that many octets><SOH>
```

The length tag immediately precedes the value tag. The count excludes both
tags, both equals signs, and the terminating SOH. The payload may contain any
octet, including SOH, NUL, `=`, and text resembling FIX fields or a checksum.
For example, the five payload octets `A`, SOH, NUL, `=`, `B` have length 5.
Neither character counts nor C-string termination determine the length.

Both tags belong to one field: one getter/setter, one presence bit or position,
one declaration-order position, and one required/optional/filter decision. A
present empty value emits `4200=0<SOH>4201=<SOH>`. An omitted optional value emits
neither tag, following existing `Opt`/`ZuNull` behavior. Required means that the
complete pair must occur; an empty payload can satisfy presence.

`FIX::Sig<LengthTag, ValueTag>` additionally marks a signature field. Normal Tx
suppresses that pair; `signMsg` appends the freshly computed pair when signing
is enabled. Rx treats it as an ordinary binary field. These signing rules are
the explicit exception to normal binary-field emission.

Binary Bytes use raw octets and require no `BytesFmt`. Reject combining `Binary`
with `BytesFmt` aliases (Base64, Base64URL, Base32, Hex), `Char`, or `Multiple`;
there is no transformation of the payload. Ordinary Bytes retain their explicit
text-encoding requirement. CString, UDT string adapters, scalar vectors, and
groups cannot themselves carry `Binary`; groups and components can contain
String/Bytes fields that do.

This is an implementation plan against the current working tree. It does not
implement the feature or change existing edits.

## Required FIX and venue mappings

The handler key is the declared length tag, independent of numeric ordering or
distance from the value tag. In particular, `93` precedes `89` on the wire.

| Use | Field properties | Payload and placement |
| --- | --- | --- |
| CME Drop Copy 4.0 | `FIX::ID<212>, FIX::Binary<213>` | XMLDataLen/XMLData in the `35=n` wrapper; the payload contains the original iLink or processed FIX message in an RTRF wrapper |
| FIX signature | `FIX::Sig<93, 89>` | SignatureLength/Signature in StandardTrailer, after the body and before CheckSum(10) |
| B3 authentication | `FIX::ID<95>, FIX::Binary<96>` | RawDataLength/RawData in Logon or the applicable trader-login message |
| B3 replay | `FIX::ID<95>, FIX::Binary<96>` | RawDataLength/RawData in Raw Data Reporting; may contain multiple encoded FIX messages |

CME specifies 212 as the byte length of 213. Treat the complete payload as an
opaque byte span, preserving the RTRF wrapper and embedded FIX delimiters. The
outer handler must not parse nested `8`, `9`, `35`, `10`, or other inner tags.
Application code may unpack it after outer decoding. See the
[CME Drop Copy 4.0 functional specification](https://cmegroupclientsite.atlassian.net/wiki/spaces/EPICSANDBOX/pages/665321494)
and its [AutoCert examples](https://www.cmegroup.com/tools-information/webhelp/autocert-drop-copy4/Content/AutoCert-Drop-Copy-4.pdf).

The FIX standard requires 89 to be immediately preceded by 93. Its octet count
and the complete signature pair contribute to BodyLength and CheckSum; tag 10
remains last. On Rx, 93/89 is an ordinary declared binary pair handled by the
same static-hash dispatch as every other binary field. See StandardTrailer and
the field definitions in
the [FIX Session Layer, June 2020](https://www.fixtrading.org/wp-content/uploads/download-manager-files/FIX_Session_Layer_June_2020.pdf).

B3 documents 95/96 both for credentials and for replay payloads. Preserve their
bytes without implicit text encoding, password transformation, or splitting
embedded messages. Requiredness and secrecy follow the message/profile: a
credential payload is sensitive; a replay payload is not automatically a
password merely because its tag is 96. See
[B3 Trader FIX.SUITE v2.5, Logon and Trader Login](https://www.b3.com.br/data/files/20/81/21/B7/03A21810C493CD08AC094EA8/Trader%20FIX.SUITE%20MessageSpecificationGuidelines%202.5.pdf)
and [B3 UMDF SBE Message Reference v2.0, Raw Data Reporting](https://www.b3.com.br/data/files/4A/73/3D/1F/90822710547B5127AC094EA8/UMDF_SBE_-_MessageReference_MBE_and_MBO.pdf).

String and Bytes representations must both support these mappings. Protocol
names such as XMLData or a venue's String datatype do not authorize scanning
their payload for SOH. Pair handling is selected by `Binary`, not the field name
or a hard-coded list of consecutive tag numbers. Venue-specific size limits
belong in profile configuration rather than the generic binary handler.

## Current implementation and affected paths

- `zfix/src/ZfixFmt.hh`: properties, flattened schema validation and tag indexes,
  object saving, scalar conversion, positional `parseScope`/`ObjectView`, and
  live `readScope`/`ReadFields` decoding.
- `zfix/src/ZfixFmt.cc`: `prefix`, SOH-delimited `scan`, and `inspect`.
- `zfix/src/ZfixFrame.hh` and `.cc`: current Header/Trailer types and combined
  schemas to remove, session-prefix inspection, frame handlers, BodyLength,
  checksum and incremental framing.
- `zfix/src/Zfix.hh` and `ZfixDispatch.hh`: catalog checks and secondary selector
  inspection, including selection before the concrete object schema is known.
- `zfix/src/ZfixTxMsg.hh`: selector checks for typed output, restored bodies,
  raw conversion and completed frames.
- `zfix/src/ZfixTrace.hh` and `.cc`: schema-derived tag metadata and independent
  scanning for escaped/redacted wire traces.
- `zfix/src/ZfixSession.hh` and `.cc`: built-in Logon declarations, render facets
  and administrative decoding, including optional raw authentication data.
- `zfix/src/ZfixContext.hh`, `ZfixRxMsg.hh`, `ZfixRx.hh` and `ZfixLink.hh`:
  retained message metadata, session processing and application-facing APIs
  affected by Header/Trailer removal. Propagate API changes through all module
  consumers, examples and tests.

The current decoder paths call SOH-delimited `scan` before field dispatch.
Move value consumption into the handler indexed by the length-tag ID. That
handler reads the count and following value tag, converts or borrows the raw
Bytes value, and returns the consumed byte count so the cursor advances beyond
the entire binary payload and its terminating SOH. The outer loop reads the next
tag from that advanced cursor. Inspection and tracing use the same handler
consumption model even when no object is assigned. The envelope framer already
uses BodyLength to locate the checksum and does not tokenize the body.

### Meaning of `Fmt::Trailer`

`Zfix::Fmt::Trailer` is currently a checksum-only envelope metadata wrapper.
The plan is to delete it, together with application-facing trailer accessors and
callback/context parameters. This has not been implemented. Checksum validation
and generation will remain internal to the envelope framer/writer.

The FIX standard's term StandardTrailer describes where 93/89 and 10 appear
on the wire. It does not require the application object to be split into body
and trailer objects. Declare `FIX::Sig<93, 89>` directly on the message's
signature member and use the normal generated Rx handler. Do not place the
signature in `Fmt::Trailer` or introduce a shared trailer field set for it.
Keep the application-facing API free of trailer accessors and callback/context
parameters; propagate that API shape through dependents without compatibility
forwarders. Tag 10 remains library-generated envelope data; `signMsg` appends
93/89 before finalization emits it.

### Remove `Fmt::Header`

Field ordering is not a reason to introduce or retain a separate header object.
`ZfStruct` declaration order can put required tags before other fields, including
each length tag immediately before its binary payload. Keep one metadata system
and ordinary message fields; applications must not need a second public message
representation just to get the right wire order.

The parser/session code can recognize session-level tags at the head of the
message and consume their values directly, including for unsupported message
types. Sequence numbers, peer identity and replay flags support session
processing. Timestamps are passed metadata, not grounds for session rejection.
None of these uses requires a `Fmt::Header` declaration, definition or type.

Delete `Fmt::Header` as part of the planned implementation. Use ordinary field
metadata and existing parser/session code rather than a separate header schema
or a renamed header aggregate. Reuse declarations through the existing field/
component machinery rather than duplicate complete Tx/Rx layouts. On Tx, use
the ordered field set and library-owned envelope generation. On Rx, consume
session-level fields directly through the same tag-dispatch mechanism and pass
timestamps as metadata. Preserve sequencing, peer checks and correct handling
of unknown message types and binary fields without timestamp-based rejection.

Use existing session/context state for values that must persist. Borrow
variable-size metadata from the retained message buffer and avoid re-decoding
or copying the full message. Propagate Header API removal through dispatch,
contexts and consumers without compatibility forwarders. Timestamp presence,
age, relative ordering and clock skew must not become session admission gates.
Tests must show that timestamp metadata is passed through,
and that neither a header/body object split nor an extra header field-ordering
system remains. These are planned changes only; no FIX code is implemented in
this task.

## 1. Properties and schema metadata

1. Add `Binary<int32_t>` alongside `ID`, using existing `HasValue`/`GetValue`
   conventions and concise traits for detecting binary fields and their value
   tags. Keep `tag<F>()` as the length/primary tag; add a separate payload-tag
   accessor. Do not change framework-wide field type codes.
   Add `FIX::Sig<LengthTag, ValueTag>` as shorthand for `FIX::ID<LengthTag>`,
   `FIX::Binary<ValueTag>` and the `FIX::Signature` marker. Normalize that
   shorthand in the FIX property traits so primary-tag lookup, every binary
   test and payload-tag lookup recognize it; do not assume
   inheriting from `Binary<Tag>` makes exact-template `HasValue` matching work.
   Expand the two-parameter property before using the existing single-value
   `HasValue`/`GetValue` helpers. The hash key remains 93 for `Sig<93, 89>`.
   Reject duplicate/conflicting ID/Binary/Sig declarations. A signature must be
   binary and have type code String or Bytes, with at most one signature field
   in the effective message schema after flattening components. The signing
   field must be root-scoped and non-repeating; a group may contain ordinary
   Binary fields but must not declare the message's Sig field.
2. Extend `Schema_::unique()` to validate type and property combinations, distinct
   nonzero pair tags, and reserved-tag rules for both members. Check all
   length/length, length/value and value/value collisions across flattened leaves,
   including component and selected-union leaves. Preserve separate group
   scopes. Rework reserved-tag checks alongside Header/Trailer removal: tags
   8, 9 and 10 remain library-owned envelope fields, and tag 35 remains owned by
   the selected message descriptor. Former Header fields must not be forbidden
   merely because they are now ordinary message fields. Validate their order
   through the ordinary metadata and protocol prefix rules.
3. Keep one static-hash entry per logical field, keyed by `ID`. For a binary
   field the key is its preceding length tag, never its payload tag. The typed
   handler knows the `Binary` tag at compile time. Keep hash sizing, position
   arrays and seen bitmaps based on logical leaves. Remove Header/Trailer slot
   offsets and region bookkeeping with those schemas; do not recreate them
   around a renamed header aggregate.
   Scope membership and group delimiters use the primary tag.
   A signature field uses `FIX::Sig<93, 89>` in the message's ordinary schema.
   Its Rx handler is generated by the same machinery as every other binary
   field; do not add
   signature-specific reservations, parser branches or trailer-transition state.
   Normal effective-scope collision checks still apply. Declare 212/213 and
   95/96 in their applicable message/profile field sets. If a pair appears in
   the session-level prefix, its handler must also be available to the code
   inspecting that prefix; this does not require a Header type or schema.
4. Generate static handler tables for inspection from the active facet and
   selected union configuration. Before secondary selection, combine framing
   handlers across candidate sources, recursively including group scopes, and
   deduplicate identical handlers. Size those tables from their distinct keys,
   rather than the leaf count of one candidate. Diagnose conflicting interpretations for
   the same key at compile time. These handlers consume fields without
   validating inactive candidates' scalar values, required fields or layouts.
   No separate runtime pair lookup or payload-tag index is needed.

## 2. Tag dispatch and handler consumption

Use this loop for message field parsing and inspection:

```text
read tag and '='
find handler in static hash keyed by tag
if no handler:
    skip the ordinary value through its terminating SOH
else:
    consumed = handler(remaining message payload, context)
    if consumed == 0: fail with the recorded error
    advance by consumed
```

Define consumed bytes from the start of the value, immediately after the
already-read `=`. A successful handler consumes through the final SOH, so even
an empty value returns a positive count. Scope/entry boundary decisions happen
after reading the tag and before consuming its value; they are separate from
the handler's consumed-byte/error result. Unknown tags cannot be binary and
follow the ordinary SOH skip path.

Move value scanning into the handler, after the single static-hash lookup.
Ordinary handlers consume one SOH-delimited value. A binary handler keyed by
`ID<4200>` consumes the length value, the following `4201=` prefix, the exact
payload bytes and their terminating SOH as one operation. The outer loop never
dispatches the payload tag. Keep standalone text scanning for the fixed
envelope fields, which do not need binary handlers.

The binary handler:

1. Read the length value as text. Require a nonempty unsigned decimal count with
   full consumption; reject signs, whitespace, junk and overflow. Leading zeros
   may be accepted; output uses ordinary unpadded decimal independently of
   `NumberFmt` and enum formatting.
2. Enforce `fieldBytes` on the count text and payload count. A count larger
   than the remaining bounded message payload means the message is corrupt;
   return the error sentinel immediately. Bounds-check by subtraction before
   adding offsets, and reserve space for the following prefix and final SOH.
   Require the next prefix to have the declared payload tag. Do not skip
   intervening fields or search ahead for that tag.
3. Borrow exactly the advertised number of payload octets and require a SOH at
   the following byte. Never search inside the payload. Supply payload offset
   and length to the handler's destination/context, retaining the primary tag
   and pair-start location for ordering and diagnostics. Return the total
   bytes consumed through the payload terminator, or zero on failure.
4. Never resume text scanning inside a malformed pair, including session-prefix
   recovery paths. A payload tag outside its length handler has no independent handler;
   it follows unknown-tag handling. Required-field checks still detect an
   absent required pair. Do not add a second dispatch entry to reject orphans.

Share the binary handler's byte-consumption logic between live decoding,
positional decoding, inspection and trace parsing. Each caller supplies the
appropriate assignment, position or observation context. Store only
offsets/counts into caller-owned input; add no payload allocation, NUL
termination, pending global state or second body pass to the ordinary live
path. Group lookahead reads only the next tag/prefix;
its eventual handler consumes the value.

Use existing errors with a documented mapping: `Value` for invalid length text,
`Size` for count overflow or configured bounds, `Length` for a count larger
than the remaining complete message payload, `Truncated` for missing syntax,
and `Length` for a wrong adjacent tag or missing terminator at the advertised
boundary. Existing `Duplicate`, `Group` and `Required` rules remain applicable;
reserved-field checks follow the revised envelope ownership rules above. Keep
offsets relative to the input at this layer and apply frame-relative adjustments
once. Tests must pin the tag/offset for each failure; payload boundary errors identify the
payload tag, and length-text errors identify the length tag.

## 3. Decode and encode one logical field

- Update `parseScope` and `readScope`/`ReadFields` to consume pairs atomically.
  Mark presence only after a complete valid pair. Store the payload range in
  the existing logical position slot. Duplicate pairs remain duplicates; a
  binary first field in a group uses its length tag as the entry delimiter.
  Decide whether that primary tag belongs to this entry before calling its
  handler. Once accepted, consume the complete pair atomically; never consider
  an entry/scope boundary inside the pair or its payload.
- Apply pair validation even to read-only or filtered-out fields and groups
  traversed without assignment. Preserve required checks, defaults, constructor
  arguments, component presence, update behavior and selected-union handling.
- Let `ObjectView::raw<F>()` return just the payload. String conversion preserves
  explicit lengths using existing borrowed/owning conventions. Add raw Bytes
  conversion that borrows for view types and copies once into destination-owned
  storage for owning types. Bypass Base64/Hex length/decode machinery for Binary.
  Audit supported field representations rather than assuming all Bytes types
  provide `ensure()`; encoded Bytes can retain that existing requirement.
- A member of type `ZuSpan<T>`, including `ZuBSpan`, must reference the payload
  directly in the original message buffer. Construct the view from the original
  buffer address plus the payload offset and its exact extent; never point it
  at a scratch buffer, decoded temporary, copied payload, or positional array.
  Preserve the same rule in live and indexed decoding, constructor-bound fields,
  components, groups and signatures. There is no payload allocation or copy for
  these members. Owning destinations alone copy into their own storage.
  Standalone callers keep the original buffer alive; retained receive contexts
  keep the enclosing message buffer alive for borrowed members. Do not extend
  lifetime by silently copying a span's backing. Respect the span's element
  type, constness and extent conventions when constructing the direct view.
- In `saveObject`, take the field value once, compute its octet length, emit the
  length tag/count/SOH, then the payload tag/raw bytes/SOH. Put this branch before
  ordinary Bytes encoding. Use `Sink` and existing bounded/growing storage;
  preserve sticky failure, per-field/frame limits and failure-before-publication
  behavior. No temporary encoded payload or extra contiguous conversion is
  needed. Logical filters and optional omission wrap the entire pair. Apply the
  signature exclusion filter before this normal emission branch; the signing
  hook uses the binary emitter explicitly to append the signature pair.

## 4. Dispatch, output validation and diagnostics

- Make secondary-selector `inspect` calls schema-aware in `ZfixDispatch.hh` and
  `ZfixTxMsg.hh`. Walk past complete binary pairs without seeing selector-like
  payload bytes. Preserve the shared-schema live fast path, allocation-free
  inspection and zero positional parse-budget behavior. Candidate inspection
  must not validate inactive alternatives' scalar values or required fields.
- Preserve root-only discriminator rules for both pair tags when checking
  nested groups in `Catalog_::rootSelector`. Inspectors must expose the real
  wire range if a root discriminator names either pair member; payload matches
  compare the exact bytes and length, and length-tag matches compare its wire
  decimal text. The length-tag handler reports either range to the inspector;
  the payload tag still gets no independent hash entry. Unknown ordinary
  selector tags can be observed on the text skip path. Do not append a
  standalone discriminator that conflicts with
  a declared pair. Test both modeled and unmodeled ordinary selectors.
- Session-prefix inspection reads a tag before deciding whether to consume it
  or leave it for ordinary message decoding. A binary pair accepted in that
  prefix is consumed by its length-tag handler; inspection must not SOH-scan
  its payload. Use ordinary field order and the parser's prefix rules, without
  separate header/body schemas or region offsets. Keep framing and checksum
  computation byte-based. Audit `Framer` and
  `ZfixRxFramer` with fragmented/coalesced binary frames; add pair metadata only
  where fields are actually inspected.
- On Rx, dispatch tag 93 through its ordinary generated binary handler, just as
  tag 212 or 95. Expose the signature through its declared field, using normal
  generic field assignment and borrowing. Keep it on the application's message
  object. Checksum bookkeeping remains internal to envelope framing. Signature
  verification belongs to application policy; ordinary parsing does not verify
  it or require a signature-specific Rx hook or separate trailer parser.
  Bound every binary handler to the complete frame's bytes before outer tag 10,
  so a corrupt length cannot consume the checksum or a coalesced following frame.
  On Tx, emit the signature pair after body fields and before tag 10 using the
  signing hooks below; include it in BodyLength and checksum calculations.
- Add optional raw authentication data to the built-in Logon and its active
  render facets as one `ID<95>, Binary<96>` String/Bytes field. Carry it through
  administrative encode/decode and existing credential preparation/admission
  hooks. For borrowed members crossing asynchronous work, retain their enclosing
  message buffer; copy the payload only when the destination field is owning.
  Install a consumption handler even in inspection or filtered operations that
  do not assign the credential. Require the pair in venue message schemas where
  the venue requires it; do not make it mandatory for every FIX Logon.
- Use binary consumption handlers in trace inspection. Trace complete payloads as
  escaped bounded byte spans, inherit field secrecy for the pair, and preserve
  existing opaque/redacted behavior. Unknown or ambiguous metadata must stop
  tracing opaquely rather than interpret payload bytes as loggable fields.
- Audit remaining `Fmt::scan`/`inspect` consumers throughout `zfix`, including
  utilities, benchmarks and interop fixtures. Propagate schema metadata where
  they parse application bodies. Raw frame retention, copying, replay and
  checksum operations should continue to transport exact bytes.

Binary length tags must have handlers in every path that parses or inspects
their message payload. A hash miss means an ordinary non-binary field and is
skipped through SOH. Do not infer binary partners from tag numbers or add a
global FIX pair table. Trace capture may retain its existing opaque-stop policy
for unknown fields.

## 5. Signing hooks equivalent to Zrest

Use the existing Zrest pattern as the model:
`Zrest::Request`/`Response::SignBody` selects signing at compile time;
`prefixBody(S &, const Object *)` runs before serialization and
`signBody(S &, const Object *, ZuCSpan)` observes the serialized bytes and appends
output. These are CRTP hooks with harmless defaults in `ZrestClient.hh` and
`ZrestServer.hh`. FIX needs equivalent application-controlled signing after
message fields are serialized and before envelope finalization. The FIX hook is
named `signMsg`; FIX has no `prefixBody`, `prefixMsg`, or other prefixing hook.

### Normal Tx field selection and normal Rx loading

Zrest's `REST::Signature` marks a field omitted by its `SaveField` filter during
normal JSON/URI Tx serialization and loaded normally on Rx. Its signing hooks
append the computed signature. Adopt this property/filter pattern for FIX;
neither library requires separate Tx/Rx facets or duplicate field declarations.
`bodyObject()` defaults to the object itself and is only an optional projection.

For FIX, retain one field declaration and mapping, including the signature's
`FIX::Sig<93, 89>`:

```cpp
(signature, (FIX::Sig<93, 89>), Bytes)
```

`Sig<93, 89>` means `ID<93>`, `Binary<89>` and `Signature`. Select a compile-time
save filter for normal Tx that excludes fields carrying that signature marker,
using the existing `Fmt::save<Facet, Filter>` / `saveObject` mechanism. Rx uses
the ordinary load/init filters and the same schema. Match the REST property semantics,
including suppression of a stale signature without mutating the source object.

- Compose the Tx predicate with `ZfFieldFilter::Save` and identify the signature
  field from the `Signature` marker, including its `Sig<LengthTag, ValueTag>`
  shorthand. Derive the length and value tags from that field's metadata rather
  than hard-coding 93/89. Exclude the whole logical pair, including when signing
  is disabled. Do not enumerate all other fields or require another
  facet, object type, object projection, or separate header/body object layout.
- Propagate that save-filter selection through normal typed native/raw encoding
  and replies. The signing hook supplies the freshly generated pair exactly
  once, even if the source object contains a nonempty received/stale signature.
  Leave that member unchanged. Do not mark it synthetic/read-only, remove its
  setter, or exclude it from Rx metadata.
- Archive bodies contain the normal unsigned Tx field set. Restore them using
  the corresponding field filter for required-field validation while retaining
  the complete schema for binary consumption. Final signed-frame inspection
  uses the complete schema and ordinary Rx validation. A signature required
  on Rx must not be required in an unsigned archive body.
- Apply the same compile-time save selection wherever generic serialization
  could emit the message's signature field. Keep suppression out of the generic
  serializer's tag-specific logic and add no mutable "currently signing" state.
  Rx signature spans continue to borrow
  directly from the original message buffer.

Add a compile-time `SignMsg = 0` policy and the following hook protocol
(names describe the planned API):

```cpp
template <typename S>
void signMsg(S &, const TxBody *, TxContext, ZuCSpan message) const;
```

- `signMsg` has a no-op base default. The disabled policy elides signing work
  through `if constexpr`. Applications implement the cryptography, key selection
  and signature format. No digest, MAC, private-key algorithm or encoding is
  imposed by the codec.
- `signMsg` receives the serialized message fields and the output stream, plus
  the immutable body and final transmission context. It computes the signature
  and appends its complete length/value pair to that stream. Use the ordinary
  binary-field emitter with the signature field's metadata to write the pair,
  bypassing the normal Tx filter that suppressed it. The computed signature's
  byte extent supplies the length value. No separate size callback, predeclared
  signature length or fixed-size signature format is needed.
- The borrowed `message` span contains the serialized fields from tag 35 through
  the last field preceding the signature. It excludes the outer 8/9 prefix,
  the appended signature pair and tag 10. Its session values (sequence,
  SendingTime, PossDup and OrigSendingTime) are final. The signing profile can
  select its prescribed coverage within that span. Document the exact covered
  bytes; a plain message digest and a cryptographic signature are separate
  operations.
- After `signMsg` returns, the resulting stream length includes the appended
  signature pair. Pass that stream to the existing frame finalization: compute
  BodyLength, write the 8/9 envelope prefix and calculate/append CheckSum(10).
  Appending the signature provides all the size information the writer needs.
  Do not add a separate preparation/finalization protocol for signing.
- Write through the existing bounded/growing sink into pooled output storage.
  The hook consumes the borrowed message span before appending output that may
  grow or relocate the buffer; it must not retain or reuse that span afterward.
  The sink retains sticky failure and normal field/frame limits. No extra copy
  of the complete message or REST-style scratch-body storage is needed. A
  standalone writer can use the same hook with caller-owned output storage.
- Invoke hooks on the Tx owner during final frame construction, after sequence,
  SendingTime, PossDup and OrigSendingTime are fixed. Propagate the policy through
  `txFrame`, `TxFrame`/`FrameWriter`, managed Tx publication, and raw frame encoding.
  Expose CRTP hooks through managed and raw endpoint implementations for both
  client and server. FIX envelope fields remain library-owned; no application
  prefixing step or prefix hook is introduced.
  Do not sign during `TxBody::encode`, where final session values are unavailable.
- Sign administrative as well as business messages when the selected policy
  enables it. Re-sign each newly constructed replay frame because its headers
  change. Partial writes and writability retries of an already constructed
  frame reuse its exact signature and bytes. Archive bodies remain unsigned;
  the normal Tx save filter omits the signature member, including a nonempty one.
  When restoring a pre-encoded unsigned body, its validation policy must reject
  an already-present signature field identified by the schema; do not silently
  discard it or append a duplicate. Raw admission of a caller-supplied complete
  frame preserves it and does not implicitly re-sign the frame.
- Hook or output failure prevents publication and follows existing frame-encoding
  failure handling, including retained association and replay behavior.
  Add no new sequence-assignment step, asynchronous key work,
  locks or cross-owner access. The application prepares Tx-owned key state before
  invoking synchronous signing. Rx remains ordinary binary parsing; applications
  may verify a received signature using their retained wire and borrowed field.

## 6. Tests and acceptance

Extend the existing TAP fixtures and compile-negative schema harness. Add a
dedicated `ZfixBinaryTest` only if it makes the matrix clearer; register any new
fixture in the source and relevant installed-consumer targets and document it in
`zfix/test/README.md`.

| Area | Required cases |
| --- | --- |
| Schema | String and Bytes without BytesFmt; invalid type codes; conflicting properties; equal/zero/reserved tags; collisions involving either pair member; flattened components/unions; ambiguous candidate framing |
| Round trip | Borrowed and owning String/Bytes; constructor-bound and writable objects; live and indexed decode; raw payload range; span pointer equals original message payload address; empty required value; absent optional pair; filters/defaults/update |
| Payload | SOH, NUL, `=`, high bytes, fake selector/header/checksum tags, trailing SOH within the advertised payload, and a normal field after the pair |
| Malformed input | Missing/reversed/intervening/wrong tags; standalone payload tag follows unknown-tag handling; duplicate pair; empty/signed/junk/overflow count; count beyond remaining payload; short/long count; missing boundary SOH; exact/exceeded field/frame limits |
| Structure | Binary first and later group fields, repeated entries, nested groups/components, shared parent/group tags under existing scope rules, pair at scope end, skipped groups, zero/excess entry counts |
| Dispatch/output | Selector before and after binary, fake selector inside payload, single-source and distinct-source candidates, both pair members as root selectors, typed send, archive restore, raw conversion and final selector validation |
| Frames/lifetime | Exact BodyLength/checksum, every split through a pair, coalesced frames, managed/raw delivery, retained borrowed values through existing message contexts, replay preserving payload bytes |
| Trace | Escaped SOH/NUL, fake tags within payload, binary secrecy/redaction, malformed/unknown/ambiguous pairs, record-budget truncation |
| CME 212/213 | `35=n` with RTRF-wrapped FIX containing inner delimiters/checksum; exact byte count; outer fields after the payload; borrowed and owning String/Bytes |
| Signature 93/89 | Nonascending tag order; optional presence/absence; ordinary binary field assignment in live/indexed schemas; direct borrowed signature span; pair before final 10 on Tx; exact BodyLength/checksum; length cannot consume outer checksum or next frame |
| B3 95/96 | Built-in Logon and trader-login credentials with redacted traces; Raw Data Reporting containing multiple embedded FIX messages; identical generic handler with message-specific requiredness and secrecy |
| Signing hooks | Disabled policy; client/server and managed/raw encoders; test signer asserts exact serialized field coverage; variable signature lengths; appended pair determines final BodyLength/checksum; sticky failure; binary signature bytes; unchanged covered fields; replay re-signing; partial-write retries reuse signature; supplied-pair conflict; no implicit signing of complete raw frames |
| Signature field selection | Same object loads signature normally on Rx; Tx save filter omits both tags even with a nonempty stale signature; source object remains unchanged; hook appends one fresh pair; required Rx signature does not break unsigned archive restore; final frame uses complete schema |
| Signature shorthand | `Sig<93, 89>` supplies ID, Binary and Signature semantics; normal Rx borrows payload; Tx omits the pair; invalid types, conflicting ID/Binary/Sig properties and multiple signature fields fail schema validation |
| Internal checksum | Framer rejects incorrect tag 10; writer calculates it over final signed bytes; application message owns its signature; application callbacks/contexts expose no Trailer or checksum bookkeeping |
| Session fields | Ordinary ordered field metadata and parser/session code work without Fmt::Header; timestamps pass through as metadata without timestamp-based admission/rejection; sequence and peer checks remain; unsupported message types still receive session processing |
| Signature verification | A real cryptographic test signer and application verifier agree on the exact covered FIX bytes; independently known digest/MAC or signature vectors; a valid received signature verifies; modifying payload, covered headers or signature fails; missing/wrong-length signatures fail verification; parsing success alone never counts as verification |

Use Zrest's `signatureBodyTest` and `signatureQueryTest` as the property/filter
and application-verification reference: a declared signature is suppressed from
Tx, emitted by the signing hook, loaded on Rx, and checked with HMAC-SHA256 over
the agreed unsigned payload. Those tests cover JSON/URI request and response
bodies and URI queries, with known MACs and payload/signature tampering. FIX
must additionally verify covered header fields, final BodyLength/checksum after
appending the signature, replay re-signing, exact borrowed 89 payload addresses
and partial-write retry behavior. Keep
signature verification in the application's Rx policy; `Sig` does not add a
special parser path or impose a cryptographic algorithm.

For every borrowed span fixture, assert pointer identity against the original
input buffer, in addition to byte equality and length. Cover owning versus
borrowed destinations, live/indexed and constructor paths, group entries, 213,
96 and 89. Retain a managed message context after dispatch and verify the view
still refers to that same retained message allocation; do not pass tests by
keeping an unrelated copy alive.

Implement unified field metadata and tag-dispatch handlers, removing the
Header/Trailer representations as part of that migration. Preserve sequencing,
peer and replay behavior while treating timestamps as passed metadata. Update
both decoders and the writer, then selection/output paths, signing, tracing,
integration and documentation. Add focused regressions with each step. Update
the property/API examples and current text-only Bytes statements in
`zfix/README.md`; keep non-Binary encoded Bytes examples.

Build and verify only with clang in release mode with debug symbols. Do not use
ASan, LSan, gcc, MinGW or ARM builds. This task's explicit build scope overrides
the broader verification defaults in `docs/GUIDELINES.md`.

Use existing built prerequisites. Do not build, clean or install other modules,
including `zrest`, and do not run top-level build/clean targets.
If the available prerequisites are incompatible with the required configuration,
report that blocker instead of expanding the build scope or mixing artifacts.
Configure through `z.config` only if needed; any configuration change must retain
clang release/debug-symbol settings and must not trigger builds outside `zfix`.

Build `zfix/src` with `make -C zfix/src -j8` before dependent module directories.
Then run `make -C zfix/test -j8` and `make -C zfix/test test`. Build affected
`zfix` utilities, examples, integration, benchmark and interop consumers as
needed, keeping every build within the module. Exercise relevant installed
consumers using compatible existing staged prerequisites. Run the native
TCP/TLS fixtures for delivery/fragmentation cases and applicable interop tests
without rebuilding external implementations.
Record the clang version, build flags and checks actually run.

Use Valgrind only when needed to debug suspected memory corruption and as a
final acceptance gate after the ordinary checks pass. Do not run it routinely
after each edit or test. Invoke it through `libtool exec` against the relevant
`zfix` tests; keep this gate within the same clang release/debug-symbol build
and module scope.

Acceptance requires identical logical results from live and indexed paths,
exact wire-byte round trips, consistent malformed-pair errors, no payload token
injection into selection or traces, and no new payload allocation/copy on borrowed
decode or temporary encoding on save. Compare the existing codec benchmark for
ordinary messages as well as binary payload sizes to catch extra lookups or
passes on the text-only hot path.
