# ZfixSBE and FIXP

`ZfixSBE` is a latency-sensitive binary adapter in `zfix`. An application
describes an SBE schema with `ZfStruct` and uses the same compile-time
mapping to load and save messages. The target is the full wire scope of
FIX Simple Binary Encoding 1.0 with the November 2020 errata, including
non-FIX application templates. XML-to-C++ code generation is a non-goal.
Production encoding and decoding require only the compiled mapping and the
message buffer. [Canonical specification](spec.md)

Phase 010 also covers the FIX Performance Session Layer (FIXP) in
`libZfix`. Managed applications use the existing `Zfix` endpoint
contract to exchange SBE messages. Standalone codec users link
`libZfixFmt` and supply their own message boundaries.

## Adapter conventions

Follow the shared adapter conventions in the standalone `libZfixFmt`
component. Use `ZfixSBE` for SBE-specific code and reuse common code from
`Zfix` where its contracts apply. Put public and type-dependent code in `zfix/src/ZfixSBE.hh`,
installed as `<zof/ZfixSBE.hh>`, and reusable, type-independent routines
in the companion source where applicable. Declare `ZuStructFacet(SBE)`
and use `ZuFacet::SBE` by default for verification, views, typed handlers,
load, and save. Accept a custom facet rendered with `ZfStructRender` or
an explicitly selected `ZuFacet::Core`. Carry that selection through
composites and group entries. Keep custom SBE field properties in
`ZuFieldProp::SBE` so a business type can also have a FIX TagValue mapping.
[Zfix components](../../../zfix/README.md) ·
[Z adapter conventions](../../../docs/adapter_patterns.md)

Accept a bounded read-only input. A typed view, a group iterator, and a
string or byte span loaded from the wire borrow the input. Keep its
storage alive and valid for each use. Owning members copy their data and
survive its release. A span exposing a schema constant needs backing with
the lifetime of the compiled mapping. Read fixed fields at known offsets and traverse
the variable tail in wire order. Fixed-layout access and iteration over
groups must work without heap allocation or a materialized message tree.
During synchronous save, the source object and its borrowed members must
remain valid until save returns. The completed bytes then have the
destination buffer's lifetime. [Borrowed and owning fields](../../../docs/adapter_patterns.md#borrowed-and-owning-fields)

Checked input reports the consumed extent on success or an error with an
octet offset from the start of the supplied message. This lets a caller
expecting exactly one message detect trailing bytes when the layout
determines its end. Check boundaries, count arithmetic, and narrowing at
ingress. Trusted access to verified bytes can reuse the same layout
without another verification pass. A conversion error may leave earlier
fields assigned on load or update. Save reports the written extent or an
error. After a failed save the destination may contain a partial prefix.

## Type formats

| Mapping | Load | Save |
| --- | --- | --- |
| Message template | Interpret the schema-defined header, check schema and template identity, then read the body using the acting version and block length. | Write the declared header, root fixed block, groups, and variable data. |
| Composite | Read ordered primitive, enum, set, or nested composite members at their declared offsets. Reusable named encodings can appear in several composites. | Write members inline using the composite's layout, including constants and padding. |
| Repeating group | Read dimensions once, then walk each entry and its descendants in wire order. | Write the dimensions and finish each entry, including its variable tail, before starting its sibling. |
| Encoded scalar or fixed array | Interpret the primitive width, byte order, extent, presence, and semantic encoding. | Produce the same wire representation regardless of the native object's alignment or member order. |
| Variable data | Read the declared unsigned length and expose exactly that many octets. | Write the octet count followed by the payload. |

### Properties of a UDT used as a field

Select the representation by ADL through `ZfixSBE_Fmt(T *)`. A
type may separately declare `using Props = ZfProps<...>;` and
`friend Props ZfStruct_Props(Type *);`. Resolve each applicable property
from the field, then the type, then the adapter default. A use-site
override, including an explicit false, affects that occurrence alone.
Use the shared `ZfValueProps` lookup on the mapped value (the pointee for
a mapped pointer). A type without a properties hook supplies an empty list.
Resolve placement and presence at the parent before computing block lengths
and counts. Pass effective value properties to the nested handler and
resolve group-entry properties for the entry type itself. For example, bid and offer may
share a price type and its constant exponent, occupy different offsets,
and use different presence rules. Field identity, offset, and introduction
version belong to the enclosing layout. [UDT defaults](../../../docs/adapter_patterns.md#defaults-declared-by-a-udt)

## Mapping a struct

Consider a quote with an instrument number, an optional bid size, and a
venue symbol. The following illustrates the proposed field vocabulary.
The enclosing template declares little-endian schema 7, template 42,
version 0, the four-`uint16` header used in the standard's worked
examples, and a six-octet root block.

```cpp
ZfStruct(, (Quote, SBE),
  (instrument, (SBE::ID<48>), UInt32),
  (bidSize,    (SBE::ID<134>, SBE::Opt), UInt16),
  (symbol,     (SBE::ID<55>, SBE::VarData<uint8_t>), String));

using QuoteMT = ZfixSBE::MT<Quote, 7, 42>;
using Messages = ZfixSBE::MTList<QuoteMT>;
```

The catalog key is the pair of schema and template IDs. Each pair is
unique within a catalog.

| Bytes in order | Meaning |
| --- | --- |
| `06 00 2a 00 07 00 00 00` | Root block length 6, template 42, schema 7, version 0. |
| `04 03 02 01 ff ff` | Instrument `0x01020304`, followed by the default unsigned 16-bit null indicator for bid size. |
| `03 58 59 5a` | Three octets of symbol data, `XYZ`. |

Loading yields a null bid size. Saving a present zero changes only
`ff ff` to `00 00`. The IDs 48, 134, and 55 identify declarations in the
schema and occupy no wire space. Test this example in both directions
against the stated bytes.

## Additional cases for design review

| Case | Required behavior and evidence |
| --- | --- |
| Schema-defined header and dimensions | Exercise the six-member header and group dimensions with group/data counts shown in the 2020 text, its worked-example shorter layouts, and differing legal unsigned widths. Read and write each using the declared layout. |
| Root and entry padding | Place a fixed field at an explicit offset and reserve trailing space with `blockLength`. Check the first dynamic element starts at the end of the transmitted block, even with no dynamic fields on the preceding entry. |
| Multiple and nested groups | Use two outer entries, an empty child group in one, child data in the other, a sibling group, and root data after both. Check depth-first order and correct cursor position after every empty or skipped collection. |
| Old and new schemas | Exchange both ways across appended fixed root and entry fields. Exercise version absence even when the older block reserved enough padding to fit the newer field. For an added group or data field, walk it when its encoding and extent are known. With an older decoder and an unknown variable boundary, assert the unsupported layout and exact offset, then use the enclosing frame boundary to reach the next message. |
| Open-ended values | Receive a newly added enum value and an unfamiliar set bit. Preserve the underlying value for a raw mapping and let typed conversion report an unrepresentable value explicitly. |
| Constructor and update filters | Use a getter-only constructor argument and a writable constructor argument whose constructor order differs from wire order. Load and update a populated object. Check a primary key, a mutable field, and an unselected field. Compare full, update, and delete output against their declared templates. |
| Nested facet and UDT properties | Render a custom facet through a group of composites. Override an inherited optional price to required on one member and retain the inherited setting on its sibling. Check their null handling and exact wire positions through the public load and save APIs. |
| Lifetimes and boundaries | Load the same wire text into a span and an owning string. Verify the span refers to the input and the string survives its reuse. Reuse the source after saving and check the output bytes. Append a second known message and check the reported end of the first. |
| Invalid input and output limits | Reject a truncated header, short active block, count or length beyond the bounded input, and insufficient output. A failed write cannot publish a valid frame. |
| Interoperability | Compare exact vectors for fixed, grouped, and variable messages with the standard's worked examples. Exchange encoded messages in both directions with an independent SBE codec for agreed fixture schemas. Include both byte orders and exercise borrowing and owning destinations. |

## Field properties shared with other adapters

Use the shared `ZfFieldFilter` predicates on the selected facet.

| Operation | Native field selection |
| --- | --- |
| Construct | Supply `Ctor<I>` arguments in index order, including getter-only fields. Then assign remaining writable `Init` fields. Apply this to construction by value, allocation, and placement construction where exposed. |
| Load | Assign `Load` fields through writable accessors, including writable constructor-bound members. |
| Update | Assign writable `Upd` fields (mutable members and primary keys). Preserve unselected and read-only members. |
| Save | Use `Save` membership, including constructor-bound members, keys, and borrowed accessors that retain their source's save membership. Filtered writes use the same writer with `Upd` or primary-key-only `Del`. |

A field filter selects native values. The declared template still determines
every wire position. On read, advance over unselected fields. On filtered
save, encode an excluded optional fixed member with its wire null and
retain schema constants. If the selection cannot produce a legal message,
report the incompatibility. A facet for a distinct update or deletion
template can supply that operation's wire layout and template ID.
Reuse shared `Deflt`, `Range`, `Enum`, `Flags`, and decimal precision
properties where their semantics match the encoding. SBE metadata supplies
wire-specific facts such as a null code, choice bit position, or exponent.
[Construction and partial updates](../../../docs/adapter_patterns.md#object-construction-persistence-and-partial-updates)

### Explicit null

Required is the default presence. An optional fixed field occupies its
slot and uses the encoding's implicit or declared `nullValue`. Use the
specified floating-point NaN and first-element composite null rules where
applicable. A constant, including an enum constant selected by
`valueRef`, is available on load and consumes zero octets. A field
introduced after the acting version is absent. Apply the binary adapters'
metadata/type defaults to missing selected fields on native construction,
load, and update, including update fields without `Reset`. For example,
when an older template lacks a mutable field declared with a default of 7,
updating a stored value of 9 assigns 7. A present wire null instead applies
the field's null conversion. A truncated active slot is a decode error.
Keep a wire null distinguishable wherever the native
type supports it. A zero count denotes an empty group, and zero-length
variable data carries no separate null indicator. [Field presence](spec.md#field-presence) ·
[Composite null](spec.md#null-value-of-a-composite-type)

## SBE field formatting

| Family | What a mapping must express |
| --- | --- |
| Numeric primitives | Signed and unsigned 8/16/32/64-bit integers, IEEE binary32/binary64, fixed element counts, byte order, valid ranges, and explicit null encodings. Support unaligned input. |
| Decimal | Exact integer mantissa and signed exponent, including decimal32/decimal64 constant-exponent forms and the transmitted-exponent form. Preserve the wire components when the native decimal type cannot represent their full range. |
| Enum and set | Integer or character enumerations, including boolean conventions, enum constants and declared encoding types. For a set, map named choices to their declared bit positions in the unsigned backing type. |
| Text and raw data | Single ASCII characters, NUL-padded fixed character arrays, fixed octet arrays, and length-prefixed text or opaque data. Retain the declared character encoding and support raw octet access. |
| Date and time | MonthYear components and their optional day/week forms, UTC timestamp and time-only, local market date and time, and time-zone-bearing forms. Honor declared epochs, units, widths, and offsets. Expose constituent values where a native time type would lose precision or zone information. |
| Schema attributes | Capture schema and template identifiers, version, byte order, header type, block lengths, ordering, offsets, dimensions, and `sinceVersion`. Support named types and references, including nested composites. Names, field IDs, semantic types, and deprecation are metadata unless their encoding specifies wire bytes. |

## Writer options and schema evolution

The selected schema determines byte order, header layout, and version.
Write zeroes into padding, check count and length representability, and
emit fixed fields, groups, then variable data at every level. Diagnose
static mapping contradictions such as overlapping fixed fields, a short
declared block, or a fixed field following variable data.

Use acting block lengths to skip appended fixed fields. Check the acting
version before reading a member. Walk variable structures whose start and
extent the known layout and wire metadata establish. Counts alone give no
dimensions or length encoding for unknown structures. Report an unsupported
layout at the first unresolved offset. The caller can then discard the
remainder of a bounded frame. Dispatch among known schema/template pairs
from a header in a known layout and report unknown identities to the
caller. [Schema extension mechanism](spec.md#schema-extension-mechanism)

## Byte fields and framing

Carry opaque payloads verbatim, including zero and delimiter-valued
octets. A caller can supply a bounded datagram, record, or externally
framed message. The SBE header's block length covers only the root fixed
block. For a feed that uses FIX Simple Open Framing Header (SOFH), keep
the outer six-byte network-order header and its total length distinct
from the schema's SBE header and byte order. A stream header with neither
`SBE::IncLength` nor `SBE::ExcLength` selects fixed-only messaging. The
header extent plus the transmitted root block length gives the frame size.
Every message on that stream consists of the header and fixed root block.
Exercise bare and SOFH-enclosed bytes. The managed FIXP session owns establishment,
sequencing, and recovery. A venue feed supplies any proprietary packet
envelope. [Message framing](spec.md#message-framing)

## Managed FIXP sessions

Implement FIXP 1.0 client and server behavior in `libZfix`, using
`ZfixSBE` to map the binary session controls and business templates.
Configure schemas before connecting. In-band schema exchange with FIXP
`MessageTemplate` (template 19) is out of scope.
Applications own persistent links for logical FIXP sessions. A server can
preconfigure multiple links and associate a new connection with the
application's chosen link using the UUID in the FIXP handshake. After
admission, bind the accepted native connection directly to that link
using the [TCP](../../ztcp/000_refactor/plan.md) or [TLS](../../ztls/014_refactor/plan.md) binding contract.
Reuse the existing endpoint lifecycle, typed send/receive/reply, pooled
buffer ownership, bounded admission, and backpressure where their
contracts apply. Give FIXP its own typed receive context. The same
application can overload its receive hook for classic FIX and FIXP. A
retained FIXP context must keep the received bytes
alive across disconnect. Identify a business message by its SBE schema and
template. Expose sequence and retransmission information when the flow
provides it. Classic FIX context fields such as `PossDupFlag` have
protocol-specific meanings. [Zfix endpoint contract](../000_session_repair/endpoints.md) ·
[FIXP 1.0 technical standard](https://fixtrading.org/packages/fixp-session-layer-technical-specification-v1-0-technical-standard/)

Model negotiation, establishment and rejection, keepalive and timeout,
transport termination, re-establishment, and logical session finalization.
Track flow type and sequence state independently in each direction across
reconnects. Apply the delivery rules for the negotiated flow.

| Flow | Observable behavior |
| --- | --- |
| Recoverable | Request missing messages and deliver recovered messages in sequence without duplicate application delivery. Report unavailable recovery to the caller. |
| Idempotent | Notify the sender of a gap through `NotApplied`. Let the application decide whether to issue a fresh request. |
| Unsequenced | Deliver application messages without a session sequence or retransmission guarantee. |
| None | Allow session controls and prohibit application messages in that direction. |

Test a client and server with idempotent orders and recoverable reports on
the same session. Disconnect with an order outstanding and a report
missing. On re-establishment, verify the retry decision and report recovery
independently. Also exercise rejected establishment, heartbeat timeout,
and rejection of an attempt to re-establish a finalized session. Check session
control bytes and transitions against the FIXP standard, and exercise an
independent peer for the selected interoperability profile.

## Property precedents

### Relationship to FIX TagValue

One business type can supply both facets. Share its member accessors,
constructor indices, keys, mutability, and native enum or flag maps where
the business values agree. Render the fields in the order each wire
mapping requires. The two representation hooks, `Zfix_Fmt(T *)` and
`ZfixSBE_Fmt(T *)`, can coexist with a single `ZfStruct_Props(T *)`
declaration. Each adapter consumes the applicable property families.

| Mapping | Existing FIX TagValue property | Proposed SBE contract |
| --- | --- | --- |
| Field identity | `FIX::ID<N>` supplies the tag written on the wire. | `SBE::ID<N>` supplies the schema's unsigned 16-bit field ID. Symbol may use 55 in both facets. The SBE template locates the field by layout. |
| Optional scalar | `FIX::Opt` is the shorthand for `FIX::Optional<true>`. It controls omission on save for eligible unset values. Shared `Required` independently checks TagValue input presence. | Use the same spelling convention, `SBE::Opt` for `SBE::Optional<true>`. An active optional fixed slot carries its null indicator on the wire. `SBE::Optional<false>` can override a type default. The schema's version determines whether the slot exists. |
| Opaque bytes | `FIX::ID<95>, FIX::Binary<96>` maps one member to the RawDataLength and RawData tags. | The corresponding SBE data field uses ID 96 and its declared length-prefix encoding, for example `SBE::ID<96>, SBE::VarData<uint16_t>`. The prefix carries the payload length in octets. |
| Number, time, and text | `FIX::NumberFmt`, `FIX::TimeFmt`, `FIX::BytesFmt`, `FIX::Char`, and `FIX::Multiple` control TagValue spelling. | The SBE mapping selects primitive encodings, decimal components, time units, character arrays, and raw bytes. The TagValue formatter settings have no effect on those bytes. |
| Components and groups | A component contributes its tags to the parent scope. A group uses a count tag and entry delimiter. | A composite has its own inline layout. A group declares its dimension encoding and entry layout. Session fields and the TagValue signature rules belong to the TagValue facet. |

Test a dual-facet type with a nullable scalar and an opaque byte member.
Check the omitted FIX tag and the SBE null slot, then load the same
nonempty payload through each facet and compare the native values.
[FIX property declarations](../../../zfix/src/ZfixFmt.hh) ·
[Standalone FIX codec](../../../zfix/README.md#current-standalone-body-api) ·
[SBE data encodings](spec.md#data-encodings)

### Other binary adapters

Use the FlatBuffers and Protobuf adapters as precedents for explicit wire
identity, typed views, borrowed input, and caller-owned output. Use ASN.1
for property-controlled nesting and CBOR for independently selecting a
member's identity and its value encoding. An application must be able to
express every wire construct above with these compile-time mechanisms,
including layouts that differ from both native storage and FIX TagValue.
[Zfb](../../../zfb/README.md) · [Zpb](../../../zpb/README.md) ·
[ZfASN1](../../../zf/src/ZfASN1.hh) · [ZfCBOR](../../../zf/src/ZfCBOR.hh)
