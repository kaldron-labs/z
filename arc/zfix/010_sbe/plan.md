# ZfixSBE and FIXP implementation plan

**Author** Huw Rogers\
**Date** 2026-12-09\
**Status** Author-approved plan, ready for independent design review

## Transport prerequisites

Complete the [TCP refactor](../../ztcp/000_refactor/plan.md) and
[TLS refactor](../../ztls/014_refactor/plan.md), including migration and
verification of existing dependent protocols, before starting slice 1.
The standalone codec continues to link independently of either transport.

## Overview

Add a standalone SBE codec to `libZfixFmt`. An application declares an
SBE template on its C++ business type with `ZfStruct`. The same
compile-time mapping lets it inspect a received message, construct or
update the business object, and encode an outgoing message into a
caller-supplied buffer. The target is FIX SBE 1.0 with the November 2020
errata, including exchange-specific templates. [Requirements](requirements.md) ·
[SBE technical standard](spec.md)

In the same phase, add managed FIXP sessions to `libZfix`. A trading
application can send and receive typed SBE messages through the existing
`Zfix` endpoint contract. A feed handler that already receives complete
messages can use the codec directly. Use the published FIXP 1.0 Technical
Standard as the session baseline. [FIXP standard](https://fixtrading.org/packages/fixp-session-layer-technical-specification-v1-0-technical-standard/)

## The Problem

An application that already represents a quote in Z can map it to FIX
TagValue using field tags. To consume the quote from an SBE feed it also
needs the template's offsets, widths, byte order, and presence rules.
For example, an unset bid size can omit tag 134 in TagValue. In the
example SBE template it still occupies two bytes. Dropping those bytes
would move the following symbol length into the bid-size slot.
[Quote wire example](requirements.md#mapping-a-struct)

Schema evolution adds a second problem. A reader built for an older
template can use the transmitted root block length to reach the first
group, even when the publisher has appended a fixed field. To reach the
next entry after an unfamiliar nested group or variable field, the reader
also needs enough information to walk that entry's tail. An outer frame
can identify the next message even when it cannot identify the next entry.
[Schema extension mechanism](spec.md#schema-extension-mechanism)

An order-entry client also needs to know what happened to outstanding
orders after a disconnect. A single FIXP session can carry idempotent
orders in one direction and recoverable execution reports in the other.
Automatically resending an order and recovering a missing report have
different business consequences. The endpoint must expose the negotiated
delivery rules while preserving the application's typed callbacks and
buffer ownership. [FIXP flow model](https://fixprotocol.io/fixp-specification/)

## Goals

- Express the full SBE 1.0 wire layout in compile-time metadata, including
  header and group dimension layouts, scalar encodings, constants, inline
  composites, fixed arrays, nested groups, and variable-length data.
  Verify exact bytes against published examples and exchange messages in
  both directions with an independent codec. Exercise both byte orders.
- Let one business object use both FIX and SBE facets. Test construction,
  load, update, and filtered save through the public entry points. Verify
  a field-level override on a nested type and distinguish an older
  version's absent field from a present null and a present zero.
  [Z adapter conventions](../../../docs/adapter_patterns.md)
- Read fixed fields and iterate groups without heap allocation. Verify
  that a loaded span refers to the input, an owning string survives input
  reuse, and the encoded output survives reuse of the source object.
- Exchange older and newer templates with fixed extensions at the root
  and inside groups. Report the consumed extent when the decoder knows
  the message boundary. Report the first unresolved offset for an unknown
  variable structure so the caller can skip to an enclosing frame boundary.
  Verify that truncated input and insufficient output produce an error.
- Exercise both client and server through negotiation, establishment,
  keepalive, transport loss, re-establishment, and logical session finish.
  Verify that a recoverable report gap can be filled once, an idempotent
  order gap reaches the application for a retry decision, an unsequenced
  flow delivers without session recovery, and a direction negotiated as
  `None` sends no business messages.
- Prove integration through a managed typed send, receive, and reply.
  Pause receive admission, retain a context across disconnect, and check
  that borrowed bytes survive and local write completion cannot advance
  the peer's recovery position. Run the existing classic FIX session
  regression suite alongside the FIXP cases.
  [Managed FIXP requirements](requirements.md#managed-fixp-sessions)

## Non-Goals

- Generating C++ from XML schemas or loading an XML schema on the
  production message path. An independent codec may use XML fixtures in
  interoperability tests.
- Exchanging schemas in band with FIXP `MessageTemplate` (template 19).
  Configure the session and business schemas before connecting.
- Implementing a particular exchange's proprietary packet framing,
  credentials, or order retry policy. Compatibility checks include both
  bare SBE messages and messages enclosed in the standard Simple Open Framing Header.
  [Framing requirements](requirements.md#byte-fields-and-framing)

## Technical Plan

```text
Caller-owned bytes ──────────────────┐
                                     v
TCP/TLS → frame extraction → bounded SBE message → schema + template lookup
                                                      │
                                ┌─────────────────────┴────────────────────┐
                                v                                          v
                        FIXP control template                     Business template
                                │                                          │
                          session transition                   standalone view / load
                                │                                          or
                         control reply on Tx                managed flow → typed callback
```

### One compiled layout for reading and writing

Put the typed interface in `zfix/src/ZfixSBE.hh` and the reusable binary
reader and writer routines in `zfix/src/ZfixSBE.cc`. Register both on
the `fix_fmt` branch of the module build. Put SBE-specific APIs and
implementation in `ZfixSBE` and custom field properties in
`ZuFieldProp::SBE`. Reuse common `Zfix` facilities where their contracts
apply. Keep common codec dependencies available in `libZfixFmt` so
standalone callers can link the codec on its own. The selected schema supplies
its byte order and header layout before the reader can interpret a
template ID. Compile each template's fixed fields, groups, and data
fields in declaration order. Record offsets, widths, block lengths,
version gates, and the encodings of counts and lengths at their own
nesting level. Reject contradictory static declarations at compilation.
[Component build](../../../zfix/src/CMakeLists.txt) · [Message structure](spec.md#message-structure)

Use the SBE facet by default. Resolve `ZfixSBE_Fmt(T *)` and the shared
`ZfValueProps` for each mapped value. The parent owns field placement.
An effective field-level override must reach both the parent and the
nested conversion. Constructor order and operation filters select native
accessors independently of wire order. For example, an update that selects
only the quote's symbol still locates its length after the entire fixed
block. On save, an excluded optional bid size still occupies its two-byte
null slot. Use the same layout for verification, views, materialization,
and filtered writes. [Field filters and type defaults](../../../zf/src/ZfStruct.hh) ·
[Quote example](requirements.md#mapping-a-struct)

Read fixed values from bounded, potentially unaligned byte ranges using
the declared byte order. Interpret null and constant encodings before
converting to the native field. Preserve decimal components, enum values,
choice bits, and date/time components when the caller selects a raw
representation. Expose inline composites through their own offsets. Map
fixed text padding and variable text lengths explicitly so binary payloads
can retain every octet. [SBE field encodings](spec.md#field-encoding) ·
[Z byte-order facilities](../../../zu/src/ZuByteSwap.hh)

For a checked read, first bound the header and the acting root block.
Walk the tail depth-first. For each group read its dimensions, bound
each entry's acting fixed block, then walk that entry's own groups and
data before advancing to its sibling. Check a length against remaining
octets before advancing. Bound work as well as bytes when a legal empty
fixed block permits many entries in a small message. Return the consumed
extent or a reason and offset. Read a member only if its version is
active, even when old padding covers its offset. Stop at the first
variable structure whose start or extent cannot be established from the
known layout and wire metadata. Report the first unresolved offset. A
supplied frame end lets the caller skip the remainder of that message.

The view borrows the verified input. The typed handler constructs, loads,
or updates native storage with the shared filters. The writer emits the
header and fixed block, zeroes padding, and writes each group's dimensions
and data lengths in the same traversal order. Report capacity failure
before publishing output. Retain the output owner through send and the
input owner through every use of a borrowed span.
[Adapter ownership contract](../../../docs/adapter_patterns.md#borrowed-and-owning-fields)

### Integrating FIXP with managed endpoints

Add FIXP control declarations and session handling to `libZfix`. Describe
the controls using the same SBE mapping as application templates. The
client and server link templates already accept an `Engine` parameter.
Use that integration point for FIXP. Their constructors currently take
classic `SessionConfig` and call `LinkHooks::role`. Allow the selected
engine to receive its own configuration there. Keep the existing transport
connect, bind, disconnect, send-completion, and shutdown entry points.
[Client](../../../zfix/src/ZfixClient.hh) · [Server](../../../zfix/src/ZfixServer.hh) ·
[Shared network hooks](../../../zfix/src/ZfixNet.hh)

The application supplies the fixed wire header type when instantiating the
managed endpoint. The header describes both the framing fields and SBE
dispatch fields, with the byte order declared for each member. For standard
SOFH, the framing prefix contains the network-order total length and encoding
identifier. Handle split headers and multiple messages in one read. Reuse
pooled frame extraction and admission accounting. Dispatch control and business
templates by schema/template identity in the endpoint's configured header
layout. Only established flows can deliver business messages. [Receive framer](../../../zfix/src/ZfixRxFramer.hh) ·
[Catalog dispatch](../../../zfix/src/ZfixDispatch.hh)

The application owns the persistent link, which represents the logical
FIXP session. The client connects through its selected link. A server
can precreate links at startup and index them by session UUID in an
application-owned registry. A newly accepted physical connection stays
pending until the FIXP handshake supplies the UUID. The application
looks up the link and authorizes the handshake before the connection
becomes that link's active binding. A failed lookup or admission leaves
existing bindings intact. On admission, the FIXP link owns the native
connection via `ZmRef`, and the connection borrows the link. The
connection retains its socket, unread input and any TLS state. The
link retains its UUID, negotiated flows, sequencing and recovery across
reconnects. Native replacement closes the previous connection. Track
the binding generation so a stale callback cannot publish on its successor.
[Persistent link contract](../000_session_repair/endpoints.md#persistent-links-and-connection-replacement) ·
[Client example](../../../zfix/example/zfix.cc#L217) ·
[Single-link server example](../../../zfix/example/zfixd.cc#L157)

Rx owns inbound sequencing, admission
and inbound deadlines. Tx owns outbound sequencing, queued output and
replay transmission. Pass events between owners through their existing
handoffs. Reuse buffer allocation, bounded queues, timers and transport
completion where their contracts fit. In particular, managed
`WireTx::admit_` currently requires a nonzero sequence. Controls and
unsequenced business output need admission with their actual sequence
semantics. A successful socket write retires transport resources. Only
the appropriate peer or application event advances delivery state.
[Wire admission](../../../zfix/src/ZfixWire.hh) · [I/O ownership](../../../docs/io.md)

| Event | FIXP action and observable result |
| --- | --- |
| Negotiate and establish | Validate the requested identity and directional flows, obtain the application's credential decision where required, and bind the accepted session to the connection. Correlate responses with the outstanding request. Expose rejection to the endpoint owner. |
| Sequence and keepalive | Track implicit numbers for sequenced application messages from the applicable FIXP sequence-forming controls. Maintain negotiated keepalive deadlines. Unsequenced delivery carries no implied sequence. A `None` direction admits only control traffic. |
| Recoverable gap | Track the missing range, send `RetransmitRequest`, check the response against that range, and deliver recovered messages in order once. Serve peer requests from retained or application-supplied history. Expose rejected or unavailable recovery. |
| Idempotent gap | Use `NotApplied` to identify the missed range. Surface it to the sending application, which decides whether to issue another order. Suppress duplicate application of a sequenced operation. |
| Transport lost | Release the physical binding, discard incomplete frames, cancel connection deadlines, and retain the logical session's eligible recovery state. Re-establish with the session ID and reconcile each direction before resuming the relevant delivery. |
| Logical finish | Track `FinishedSending` and `FinishedReceiving` by direction. Account for outstanding recovery before confirming finish. Finalization retires the logical identity. |

For example, disconnect after the client submits order 20 and before it
receives report 71. A local send completion for 20 establishes neither
acceptance nor loss at the exchange. If the peer reports 20 as unapplied,
notify the order owner. Independently, when the recoverable return flow
shows a gap at 71, request that report and deliver it once. Run the same
case with receive admission paused. Resuming the callback must preserve
the original sequence and backing buffer.
[FIXP session procedures](https://www.fixtrading.org/wp-content/uploads/download-manager-files/FIX_Performance_Session_Layer_V1.0.pdf)

### Application context and interoperability

**Q1 resolved.** Give the FIXP receive hook a distinct context type.
Classic callbacks take `Zfix::RequestContext`. A FIXP callback receives
the selected SBE schema and template identity, the flow direction, and
sequence or retransmission information when the flow supplies it.
Applications that handle both protocols can overload the hook on the
context type or use a generic handler for their common business logic.

The receive dispatch helper currently names `RequestContext` in both its
overload check and its call signature. Use the context type supplied by
the selected engine in both places. The reply helper already takes a
context type parameter. Carry the FIXP context through typed reply and
bounded deferred work. Copying it retains the pooled frame that backs
borrowed fields across disconnect. Exercise a classic and a FIXP receive
overload on the same application, and retain a FIXP context with a borrowed
payload beyond the callback to verify the ownership contract.
[Request context](../../../zfix/src/ZfixContext.hh) ·
[Endpoint contract](../000_session_repair/endpoints.md)

Keep codec tests in `zfix/test` linked to `ZfixFmt` and deterministic
session tests there linked to `Zfix`. Exercise socket fragmentation,
reconnects, backpressure, and retained contexts in `zfix/itest` using the
existing TCP/TLS fixtures. In `zfix/interop`, record the independent
peer version, schema, supported flows, and framing before exchanging
traffic. Verify both cross-implementation directions. An independently
generated SBE vector establishes byte compatibility. Managed session
acceptance additionally requires an independent peer to complete the
selected FIXP exchange. Run the classic session and transport suites
alongside the new tests. [Unit targets](../../../zfix/test/CMakeLists.txt) ·
[Transport fixtures](../../../zfix/itest/README.md) · [Interop harness](../../../zfix/interop/README.md)

## Alternatives Considered

| Alternative | Author decision and technical rationale |
| --- | --- |
| Extend the classic receive context to cover FIXP | Rejected by author: a common type would let callers use the same callback signature, but its `frame()` and `is<Entry>()` currently assume a TagValue frame and discriminator. A distinct FIXP context gives the compiler enough information to select the applicable hook and exposes the SBE template directly. |
| Deliver the SBE codec in phase 010 and defer FIXP | Rejected by author: a codec alone serves callers that already own framed messages. Managed order-entry clients also need establishment, recovery, and retry notifications through the existing endpoint contract. This phase delivers those session capabilities in `libZfix` while keeping the codec independently usable in `libZfixFmt`. |
| Place SBE in a separate module alongside `zfb` and `zpb` | Rejected by author: `zfix` already packages standalone formatting and managed sessions in separate libraries. That boundary supports both direct codec use and managed FIXP endpoints. `Zfb` and `Zpb` remain precedents for the compile-time mapping. |
| Generate production C++ bindings from an SBE XML schema | Rejected by author: the application must be able to describe the full wire layout on its own types using `ZfStruct`. Generating bindings would add a build step beyond that requirement. An independent peer may still generate its test bindings from XML. |

## Detailed Implementation

The six slices below give the planned file changes in dependency order.
Paths start at the repository root. Update direct callers in the same slice as any breaking declaration, including classic FIX users of shared wire and dispatch interfaces. At each handoff, review the changed declarations, allocation
and ownership against the repository guides and run the checks named for
that slice. Reuse the current build directory recorded in
`build/.z-build-dir`. Batch incremental builds by handoff and defer the
full dependent rebuild to slice 6. [Build workflow](../../../docs/build.md) ·
[Test workflow](../../../docs/testing.md)

### 1. Load and save a fixed-block message

- **Files.** Create `zfix/src/ZfixSBE.hh` for the SBE facet, public
  properties, format hook, typed operations, and compiled layout. Create
  `zfix/src/ZfixSBE.cc` for exported byte access, bounded header reads,
  and error reporting. Update `zfix/src/CMakeLists.txt` to install the
  header and build the source into `ZfixFmt` with its existing export
  declarations. Create `zfix/test/ZfixSBETest.cc` for public-API byte
  tests and `zfix/test/ZfixSBESchemaTest.cc` for invalid compile-time
  mappings. Register both in `zfix/test/CMakeLists.txt` using the existing
  schema-test driver.
- **Mapping.** Declare `ZfixSBE::MT<T, SchemaID, TemplateID>` to bind a
  native message type to its wire identity. Declare
  `ZfixSBE::MTList<...>` as the typed catalog of those entries. Mirror
  `Zfix::MT` and `Zfix::MTList` for the type-list interface and use the
  pair `(SchemaID, TemplateID)` as the unique key. A template ID may
  recur in a different schema. The schema declaration supplies the
  version, byte order, and header composite.
  Supply the four-field header from the worked examples and the six-field
  layout shown in the 2020 text as reusable declarations. Read each member at
  its declared width. Compute field extents in declaration order from
  primitive width, fixed count, offset, and constant presence. Keep one
  layout for sizing, verification, reading, and writing. Check overlaps,
  narrowing, and declared block lengths before using the layout.
- **Entry points.** Provide checked verification of one message in a
  bounded span, a trusted typed view, handler construction/load/update,
  and `save<Facet, Filter>` to caller storage. The checked result supplies
  consumed octets or the failing offset and reason. A view reads fixed
  fields in place. Apply `ZfValueProps` to mapped types and the existing
  field filters to native accessors. Resolve wire absence, wire null, and
  supplied zero before native conversion. Save zeroes padding even when
  writing into previously used storage.
- **Handoff.** Compare an encoded fixed template against hand-specified
  bytes in both byte orders. Start the input at an unaligned address.
  Exercise required, optional, and constant fields, a custom facet,
  constructor order, a getter-only constructor field, filtered saves, and
  a destination one octet too short. Diagnose an overlapping offset and
  a duplicate catalog key at compile time. Accept the same template ID
  in distinct schemas. Build and run the codec test linked only to
  `ZfixFmt`.

### 2. Complete value encodings, nested groups, and schema evolution

- **Files.** Extend `zfix/src/ZfixSBE.hh` and `zfix/src/ZfixSBE.cc` with
  composite and collection handlers and the depth-first cursor. Extend
  `zfix/test/ZfixSBETest.cc` with scalar and ownership cases. Create
  `zfix/test/ZfixSBEGroupTest.cc` for group traversal and version pairs.
  Extend `zfix/test/ZfixSBESchemaTest.cc` for invalid group/field/data
  ordering. Register the new suite in `zfix/test/CMakeLists.txt`.
- **Values.** Map the complete field-encoding table in the requirements.
  Cover IEEE floats and NaN nulls, signed and unsigned widths, fixed
  arrays, character padding, enum values, bit choices, mantissa/exponent
  decimals, each date/time family, and inline composite references.
  Preserve wire components when the requested native scalar cannot
  express them. A typed conversion that cannot represent a supplied
  value reports a conversion error. Test a field-specific override on
  one of two occurrences of the same price type.
- **Traversal.** Use the acting block length separately for each root and
  group. Advance variable payloads by their declared unsigned length;
  limit arithmetic before accessing the bytes. Walk even an unselected
  group when a later selected member depends on its end. Check
  `sinceVersion` before using old padding. Skip appended fixed fields
  through the transmitted block length. Walk variable structures only when
  the known layout and wire metadata establish their start and extent.
  Group/data counts alone do not supply the dimensions or length encoding
  of an unfamiliar structure. If a newer message makes a variable boundary
  ambiguous, stop with an unsupported layout at the first unresolved
  offset. A caller can discard the enclosing bounded frame.
  [Aeron schema versioning](https://github.com/aeron-io/simple-binary-encoding/wiki/Message-Versioning) ·
  [Aeron variable extension issue](https://github.com/aeron-io/simple-binary-encoding/issues/356)
- **Handoff.** Run the requirements' quote vector, empty and nested
  groups, an outer group containing variable data in an entry followed
  by a sibling of the outer group, and two concatenated messages. Expose
  a zero-length value as present. Decode
  old and new fixtures in both directions across a fixed extension,
  including a newer field placed in old padding. In a newer fixture with
  an unknown variable field in a group entry, assert the first unresolved
  offset and use the outer frame length to reach the next message. On a
  populated object, check that an older template supplies the field
  fallback on update, a present null applies null conversion, and an
  unselected member retains its value. Exercise the same business type
  through both FIX and SBE facets with a nullable scalar and an opaque
  payload. Compare each encoding with its expected bytes. Count
  allocations around fixed reads and group iteration. Prove wire-backed
  spans, independent owning fields, and source reuse after save.
  [Mapping cases](requirements.md#additional-cases-for-design-review)

### 3. Encode FIXP controls and establish a session

- **Files.** Create `zfix/src/ZfixFIXP.hh` for the session configuration,
  flow types, and control mappings. Create `zfix/src/ZfixFIXPState.hh`
  and `zfix/src/ZfixFIXPState.cc` for role-specific transitions, expected
  responses, and deadline events, independently testable without sockets.
  Register these files on the `Zfix` branch of `zfix/src/CMakeLists.txt`.
  Create `zfix/test/ZfixFIXPStateTest.cc` and register it in
  `zfix/test/CMakeLists.txt` to drive an initiator and acceptor with a
  controlled clock and captured output.
- **Wire baseline.** Map templates 1–18 from the published FIXP schema,
  ID 2748, version 0, little-endian, with the four-field SBE header.
  Treat template 19 (`MessageTemplate`) as an unsupported template.
  Map UUIDs as 16 octets and preserve opaque credentials. Bind each
  template to its numeric ID. In particular, ID 13 carries the
  retransmission rejection. Classify messages by their role as well as
  their template ID. `Applied` and `NotApplied` are sequenced application
  messages. Their session-schema identity alone cannot send them through
  a control path that bypasses sequencing. Keep the published schema
  revision in the fixture record. [FIXP 1.0 schema](https://github.com/FIXTradingCommunity/fixp-specification/blob/af0e9d7eca87b2b7a9a1ace996dd3076013e37d2/v1-0-STANDARD/resources/SBEschemaForFIXP.xml)
- **Transitions.** Track logical session identity, negotiated flow in
  each direction, binding generation, outstanding handshake correlation,
  deadlines, and finish state. A credential hook can accept or reject a
  request. Capture the reason on rejection and omit credential bytes
  from traces. Bind on successful establishment. On a timeout or transport
  loss, retire the binding and any stale timers. Re-establishment may
  resume an eligible logical session. Finalization closes that identity.
- **Handoff.** Run published control layouts against expected octets,
  including UUID order, optional sequence, and credential length.
  Demonstrate successful negotiation in both roles, rejection, keepalive
  timeout, re-establishment, and rejection of a finalized ID. Attempt
  business delivery before establishment and verify no application hook
  fires. A late response from the old binding cannot advance the new one.

### 4. Deliver typed FIXP traffic through the managed endpoint

- **Files.** Create `zfix/src/ZfixFIXPLink.hh` for the managed engine,
  typed session/business dispatch, and owner-shard handoffs. Create
  `zfix/src/ZfixFIXPContext.hh` for the distinct receive context selected
  in Q1. Update `zfix/src/ZfixClient.hh` and `zfix/src/ZfixServer.hh` to
  construct the chosen engine with its configuration. Update
  `zfix/src/ZfixNet.hh` to pass the role and reuse the endpoint's pooled
  input, posted-work budgets and resume path. Give the classic and raw
  engines their existing configuration type in `zfix/src/ZfixLink.hh`
  and `zfix/src/ZfixRaw.hh`. Generalize the receive hook's context
  parameter in `zfix/src/ZfixContext.hh`. Register the new headers in
  `zfix/src/CMakeLists.txt`.
- **Server binding.** Accept a native unbound `Cxn`. Frame the initial
  FIXP exchange on its Rx stream. The application looks up its persistent
  logical link by UUID and authorizes establishment before binding. Use
  the native bind operation to install the same connection and publish
  its Tx route. The native connection retains its socket, TLS state and
  unread bytes. A successful replacement forcibly closes the incumbent.
  A rejected or timed-out accept closes only the pending connection.
  Scope FIXP handshake correlation, session callbacks and timers to the
  admitted binding. [Native binding contract](../../ztcp/000_refactor/plan.md#binding-contract-for-tcp-and-tls)
- **Framing and output.** In `zfix/src/ZfixRxFramer.hh`, share the code
  for retaining slices or assembling a split frame. Keep the TagValue
  parser and its span rebasing on the classic path. Define the SBE header
  field properties in `zfix/src/ZfixSBE.hh`. An application-supplied
  `Header` uses `ZfStruct` SBE properties to identify block length,
  template ID, schema ID, version, and at most one frame length field.
  `SBE::IncLength` gives the total frame size. `SBE::ExcLength` excludes
  the framing prefix, whose size is declared with the header. Each field
  uses the endian type required by the protocol. The SBE block length
  covers the fixed root body. If neither length property is present, the
  header selects a fixed-only stream profile. Compute the frame size as
  `sizeof(Header) + BlockLen` using the transmitted block length. Every
  message on that stream must consist solely of the header and fixed root
  block. Check registered schemas for that constraint, including any
  session controls. The published FIXP control catalog includes
  variable-length data and therefore requires a framing length.
  Check header size and field offsets at compile time. Once the framer
  has `sizeof(Header)` octets, copy the fixed header into an on-stack
  `Header hdr` with `memcpy(static_cast<void *>(&hdr), bytes, sizeof(hdr))`
  and read the members there. Bound the total frame size and check any
  configured encoding identifier before admission. Tx writes the length
  with the same convention. Supply a standard SOFH header declaration
  and keep reusable byte access in `zfix/src/ZfixSBE.cc`.
  In `zfix/src/ZfixWire.hh`, share bounded admission, output ordering, and
  local completion. Keep sequence validation where the submitting engine
  knows the flow. Test classic managed admission's existing nonzero
  sequence requirement and allow FIXP control or unsequenced frames to
  carry their actual metadata.
- **Callbacks and lifetimes.** Dispatch through the `ZfixSBE::MTList`
  from slice 1. Reject entries whose schema is incompatible with the
  endpoint header at compile time. Deliver the chosen
  entry with its SBE view or materialized object and FIXP context. A context
  copy owns the pooled input and its identity snapshot. It can outlive
  disconnect; a reply still has to obtain admission on an eligible session.
  Reuse `Work<Input, Impl>` with the FIXP context, including release of
  retained-byte charges on the owning shard.
- **Handoff.** Create `zfix/test/ZfixFIXPLinkTest.cc` and register it in
  `zfix/test/CMakeLists.txt`. Drive a typed send, receive and reply with
  the two receive-context overloads on one application. Pause admission
  after framing, resume once, and inspect retained bytes after teardown.
  Split the header across reads and put consecutive complete frames in one
  read. Exercise both explicit length conventions and a header at an unaligned
  input offset. Exercise the fixed-only framer with consecutive messages
  whose transmitted block lengths differ. Reject a variable-tail catalog
  paired with a fixed-only header. On one listener, route two preconfigured
  UUIDs to distinct links. Verify a handshake and the bytes buffered after it
  stay on the same connection through attachment over TCP and TLS. Check
  that an unknown UUID or failed admission leaves established links intact.
  Run the existing context, wire, framer,
  raw, and managed tests.

### 5. Recover each direction independently across reconnect

- **Files.** Extend `zfix/src/ZfixFIXPState.hh`, `zfix/src/ZfixFIXPState.cc`
  and `zfix/src/ZfixFIXPLink.hh` with per-flow cursors, outstanding
  retransmit ranges, application recovery notifications, and finalization.
  Extend `zfix/test/ZfixFIXPStateTest.cc` and `zfix/test/ZfixFIXPLinkTest.cc`
  with deterministic fault cases. Create `zfix/itest/fixp_io_test.cc` and
  register TCP and TLS executions in `zfix/itest/CMakeLists.txt`, using
  the existing transport fixture. Reuse the bounded `SeqRx` queue in
  `zfix/src/ZfixSeq.hh` with a FIXP message node keyed by its absolute
  sequence number. Keep FIXP request correlation in the FIXP state.
- **Receive recovery.** On TCP or TLS re-establishment, keep the logical
  receive position. On an idempotent flow, promptly send `NotApplied` for
  a detected gap, advance past the missing range, and continue accepting
  higher-numbered messages with duplicate suppression. On a recoverable
  flow, use `Sequence` to set the live cursor and a
  correlated `Retransmission` to set the replay cursor and batch count.
  Assign each sequenced frame its absolute number once before handing it to
  `SeqRx`. Resume the live cursor from the next `Sequence` after a replay
  batch. Queue higher-numbered live frames behind the gap using the existing
  read-ahead count and retained-byte bounds. Suppress duplicate deliveries.
  If read-ahead exhausts its bounds behind a gap, retire the binding through
  the overload path and retain eligible logical recovery state.
  Keep one outstanding `RetransmitRequest` with its timestamp, range and
  binding generation. Check the returned batch against that request. After
  consuming the batch, request the lowest contiguous missing remainder, if
  any. Ignore completions from a retired binding.
- **Delivery and transmit recovery.** When the next in-order frame leaves
  `SeqRx` but application admission pauses, transfer its buffer and charge
  into one pending-delivery slot and hold the queue. Keep that slot on the
  logical receive state across an eligible reconnect. Advance the last
  admitted delivery only when the pending frame is admitted, then resume
  the queue. Release the slot on final teardown. Advancing a wire cursor
  or taking a queue node does not advance application delivery.
  Assign outbound numbers on Tx at successful admission and associate
  recoverable payloads with the logical session and original range. Use
  bounded retention and the application history hook for older records.
  Route `NotApplied` to the order owner with the affected
  range. A fresh order is an application decision. Unsequenced and
  `None` flows require no retransmit history.
- **Handoff.** Run the order-20/report-71 scenario in both endpoint roles.
  Bind a new physical connection to the same application-owned link.
  Refuse re-establishment with a different UUID on that link.
  On the idempotent flow, omit order 20 and deliver order 21. Check one
  `NotApplied` for 20 and one delivery of 21, including after a duplicate.
  Across TCP and TLS reconnects, start with recoverable reports 71–72 missing. Replay
  71 in a partial batch, resume live traffic at 73, then replay 72 in
  response to a request for the remainder. Pause application admission
  for 72. Verify 73 waits, the pending frame retains its original number
  and buffer, and admitting 72 delivers 71–73 exactly once in order.
  Inject lost transport, duplicate delivery, unavailable history, and
  a late socket completion. Verify the following application message has
  the right implicit number after an `Applied` or `NotApplied`. Exercise
  a gap at finish, overlapping reconnect and deferred work, and an
  unsequenced or disabled direction. Drain deadlines, posted callbacks,
  pooled buffers, and retained work before destroying the endpoint.

### 6. Demonstrate independent interoperability and hand off

- **Qualify the peer early.** Start this fixture check alongside slice 1.
  Use Silverflash revision `ef066d2ffd4d123763e226c7caca1a976041e9f7` as
  the initial candidate. Its schema has the same wire declarations for
  templates 1–18. Configure a peer fixture header with `SBE::ExcLength`
  and a six-byte framing prefix for this peer's payload-only length.
  Verify the candidate's actual roles and flow support early. Record both
  native-to-peer handshakes and the supported recovery exchange at handoff.
  Use the Aeron SBE tool for an independent codec fixture. Peer support
  for a subset of schemas or flows is evidence only for the cases it runs.
  [FIXP implementations](https://github.com/FIXTradingCommunity/fixp-specification) ·
  [Silverflash](https://github.com/FIXTradingCommunity/silverflash) ·
  [Aeron SBE](https://github.com/aeron-io/simple-binary-encoding)
- **Fixture files.** Create `zfix/interop/sbe/quote.xml` for independently
  declared quotes with groups and variable fields, and
  `zfix/interop/sbe/peers.lock` for qualified versions, source revisions
  and schema hashes. Create `zfix/interop/sbe/codec.cc` to exchange typed
  values and hex vectors with independently generated bindings;
  `zfix/interop/sbe/session.cc` to run a native client or server; and
  `zfix/interop/sbe/Peer.java` to drive the qualified external peer for the
  opposite role. Register fixture builds and peer discovery in
  `zfix/interop/sbe/CMakeLists.txt` and include it from
  `zfix/interop/CMakeLists.txt` for the selected interoperability suite.
  Keep peer generation and dependencies within the fixture build.
- **Handoff.** Exchange bytes in both codec directions, then have the
  native FIXP client talk to the peer server and the peer client talk to
  the native server. Capture schema/encoding IDs, negotiated flows,
  delivered sequence ranges, and the final recovery outcome. Distinguish
  external peer results from native loopback and published-vector checks.
  A skipped or incompatible peer leaves the corresponding gate open.
- **Documentation and final checks.** Update `zfix/README.md` with the
  standalone and managed entry points and a dual-facet example;
  `docs/adapter_patterns.md` with the implemented SBE property and
  ownership contract; `zfix/test/README.md` with the unit coverage;
  `zfix/itest/README.md` with the loopback commands and reconnection
  expectations; and `zfix/interop/README.md` with peer setup, commands
  and the verified profile. Record actual checks and outstanding limits
  in `arc/zfix/010_sbe/index.md`. Build affected dependents, run the
  existing classic FIX regression suites and the new suites, and run the
  repository verifier on the changed files. Use the existing sanitizer
  configuration when enabled and do a final targeted memory check on
  retained contexts and reconnect teardown. [Build and test constraints](../../../skills/build-and-test/SKILL.md)
