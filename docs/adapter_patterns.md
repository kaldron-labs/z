# Z format adapter conventions

Z format adapters bind an existing C++ type to a wire or text format through
`ZfStruct`. The application supplies the storage and accessors. The facet
selects fields, the adapter interprets their representation, and the caller
owns the input and output according to the particular API. JSON is a useful
reference for typed dispatch. CSV rows, ASN.1 elements, and owned configuration
trees illustrate where the same field contract calls for different I/O.
[Zf module guide](../zf/README.md)

## Latency and wire representation

Classify an adapter along two independent dimensions. Its workload determines
the cost it can afford per message. Its wire representation determines how it
finds fields and decodes values.

| Workload | Examples | Design priority |
| --- | --- | --- |
| Latency-sensitive | JSON, URI, FIX, XML, FlatBuffers | Prioritize speed, efficiency, and resilience. Minimize copies, heap allocations, and repeated scans. Check the boundaries and structure needed to decode the requested fields safely and correctly. Accept harmless variation and skip unnecessary conformance checks. |
| Latency-insensitive | YAML and TOML configuration | Prioritize flexibility in parsing and accessing configuration. The parser can allocate an owned intermediate representation such as `ZfTree` to support nested lookup, typed conversion, and useful diagnostics. |

JSON, URI, XML, YAML, TOML, and FIX TagValue all parse text. JSON shows
how an intermediate representation serves a latency-sensitive reader:
the scan result owns its structural nodes, strings and number spellings
borrow input spans, and the typed handler builds a field lookup. XML follows
this pattern. YAML can copy keys and scalars into an owned configuration
tree. Binary formats include CBOR, ASN.1
binary encodings, FlatBuffers, and Protobuf. Their readers use the format's
tags, lengths, offsets, or schema to locate values. FlatBuffers is an example
of a latency-sensitive binary format. The same [borrowing rules](#borrowed-and-owning-fields)
apply across both dimensions. [Zf module guide](../zf/README.md) · [Engineering priorities](guidelines.md)

CSV and CLI have specialized interfaces. CSV processes bounded records,
binds columns from a header, and exposes each row during a callback. CLI
processes an argument vector or command text, binds options and positional
arguments, and reports errors in terms of the offending argument. Use their
field metadata and typed loading as precedents when relevant. Their input
boundaries and lifetimes follow those interfaces. [CSV](../zf/src/ZfCSV.hh) · [CLI](../zf/src/ZfCLI.hh)

## Source layout and parser vocabulary

- Keep the public interface and type-dependent code together in
  `zf/src/Zf<Format>.hh`. Place reusable, type-independent scanning,
  tokenization, escaping, and diagnostics in the companion `.cc` where
  applicable. JSON, URI, CSV, YAML, TOML, Cf, and CBOR use this layout.
  ASN.1 is an example of a predominantly templated header. Follow the
  module's export declarations and installed `<zof/...>` includes.
  [JSON header](../zf/src/ZfJSON.hh) · [JSON implementation](../zf/src/ZfJSON.cc) · [Header layout](style.md#header-layout)
- In the header, introduce the facet, configuration, and properties before
  the handlers that consume them. Keep ordinary caller entry points such as
  typed `handler`, `load` (where supplied), `save`, and filtered save
  wrappers near the bottom. Lexical primitives and `scan` can be declared
  earlier. The public load operation is often a method on a typed handler.
  [URI](../zf/src/ZfURI.hh) · [TOML](../zf/src/ZfTOML.hh)
- Keep scanner names consistent with their grammar. JSON's `bok` finds
  the beginning of a key, `eok` its end, `bov` the beginning of a value,
  and `eov_Float` consumes a floating-point value. URI uses `boq` for the
  beginning of a query. Document the span's mutability, units of each
  returned offset, and how the caller recognizes failure. A routine that
  decodes in place can consume more input than it produces.
  [JSON scanners](../zf/src/ZfJSON.hh) · [URI scanners](../zf/src/ZfURI.hh)

## Facets, properties, and representations

- Declare the canonical facet with `ZuStructFacet`. Use the adapter's named
  facet as the default on its public typed API. Let callers render a custom
  facet with `ZfStructRender` or explicitly select `ZuFacet::Core`.
  Preserve the caller's facet through nested conversions. Runtime clients
  can use the existing virtual-field metadata; the typed codec can dispatch
  from compile-time fields directly. [Metadata and examples](../zf/README.md#zfstruct-and-its-format-bindings)
- Keep wire-specific properties in `ZuFieldProp::<Format>`. JSON, YAML,
  TOML, and Cf use core properties for serialized names, byte, number,
  and time formats, and optionality. `GetName<Field>` falls back to the
  field ID, and `GetBytesFmt<Props>` defaults to Base64. Use shared field
  properties for constructor positions, mutability, keys, ranges, defaults,
  enums, flags, and decimal precision. [JSON](../zf/src/ZfJSON.hh) · [YAML](../zf/src/ZfYAML.hh) · [Metadata](../zf/src/ZfStruct.hh)
- Select a user-defined type's representation with an ADL hook such as
  `ZfJSON_Fmt(T *)`. Its return type supplies the nested
  `Handler<T, Facet>`. A hidden friend can declare the hook on the type.
  JSON defaults a type with fields to an object and falls back to string
  formatting for an unreflected type. ASN.1 defaults to an object and gives
  sequences their own array format. Each format defines its supported shapes
  and fallback. Type-level string formatting can itself delegate to a
  formatter selected by ADL. [JSON handlers](../zf/src/ZfJSON.hh) · [ASN.1 handlers](../zf/src/ZfASN1.hh)
- Keep field selection, type representation, and adapter-wide tuning distinct.
  Field properties describe one member. An `As...` format describes a value
  wherever its type occurs. Where tuning must follow a facet, use the
  established facet configuration hook. ASN.1 stash size, CBOR inline vector
  size, TOML scratch size, and CSV's hard row-size limit illustrate the
  difference between a storage optimization and an input/output limit.
  [Facet configuration](../zf/README.md#zfstruct-and-its-format-bindings)

### Defaults declared by a UDT

Declare format properties with a hidden friend independently of the
adapter's representation hook. One list can contain families from several
adapters. Lookup uses the mapped type, including the pointee when the adapter
maps a pointer as an object. A derived type can inherit a base overload or
declare its own list.

```cpp
struct Amount {
  using Props = ZfProps<ZuFieldProp::Opt, ZuFieldProp::CBOR::Tag<60000>>;
  friend Props ZfStruct_Props(Amount *);
  // Value members and any independent representation hooks go here.
};
```

In the containing schema, `Optional<false>` on one `Amount` field
keeps that member in the output even at its default. `CBOR::Tag<60001>` on a
sibling retags that member and leaves optionality unchanged.

Resolve each family in order of explicit use-site setting, type default,
then adapter default. An explicit false is a setting. Pass the rendered
use-site properties after the mapped type properties so the last matching
family wins. Resolve member omission and placement at the parent before
writing names, separators, counts, or headers. Each item, map value, and
union alternative has its own mapping. Preserve positions and consult
applicable value defaults when encoding or decoding those positions.
Field IDs, indices, constructor positions, mutability, keys, and operation
filters belong to the enclosing schema.

| Adapter | Supported defaults and roles |
| --- | --- |
| JSON | `Optional<bool>` omits a named member when enabled and the value equals its field default. Standalone values and positional entries keep their ordinary null representation. |
| CBOR | `CBOR::Tag<N>` describes the semantic tag of the mapped value, including standalone values, members, and typed collection entries. `CBOR::Optional<bool>` controls omission in an object map. `CBOR::Type<T>` and the `Simple` marker apply to compatible field and item conversions. `CBOR::ElemType<T>` selects an array's element conversion. |
| TOML | `TOML::InlineTable<bool>` controls layout of table-valued members, map values, and array items. `TOML::Inline` selects true. An inline table's descendants follow TOML's inline layout constraints. `TOML::ScalarFmt` controls the spelling of string-mapped values in the document. `Optional<bool>` applies to eligible named members. |
| YAML | `YAML::ScalarFmt` controls the spelling of string-mapped values, including standalone, member, and typed collection output. `Optional<bool>` applies to eligible named members. |
| Cf | `Optional<bool>` controls omission of named members at their field defaults. |
| ASN.1 | `ASN1::Type<T>` and the tag component of `ASN1::Fmt` describe the identifier of standalone values, members, and typed elements. A position-only `Fmt` inherits the type tag. An explicit `tagU()` selects the natural universal tag. The containing schema supplies field positions and grouping. `ASN1::ElemType<T>` selects an array's element type. |
| D-Bus | `DBUS::ElemType<T>` selects the element wire type for typed arrays, including nested array values. `DBUS::Type<T>` selects the wire type in string conversions. Signature generation, save, and load use the same selection. |
| XML | `Tag`, `Attr`, `Nested`, `In`, `NS`, `Text`, `List`, and `Optional` apply to compatible member mappings. `CDATA` applies to embedded JSON elements. The bytes, boolean, number, and time families apply to compatible lexical values. Root and collection names come from their declared formats. Occurrence indices and field key attributes belong to the enclosing schema. |
| CLI | `CLI::AlwaysEmit<bool>` controls emission of an eligible named UDT option. A typed JSON option also uses JSON's rules inside the payload. |
| URI | A typed JSON value uses JSON's rules inside the payload. URI parameter names and path positions come from the enclosing schema. |
| FIX | `FIX::Optional<bool>` applies to eligible scalar UDT fields. `FIX::Number<Fmt>` sets the number format for delimited numeric tokens in an `AsMultiple` value when its element mapping leaves the family open. |
| CSV | UDT cells use their declared string format. Column positions come from the row schema. |
| FlatBuffers and Protobuf | Table and message declarations provide value mappings. Slots, field numbers, and reflection metadata come from the enclosing schema. |

## Field and value dispatch

A text object reader typically scans the input, creates a typed handler,
matches the input fields once, then constructs or updates the destination.
In JSON, the object handler derives field lists from the facet. A
`ZuMatcher` maps each recognized key to its field index. A fixed-size
`lookup[]` records the input position for that index. `loadField` consults
the slot, applies the field's presence rules, and calls `loadValue` with
the facet, filter, field type code, and properties. This keeps name matching
out of individual scalar conversions. For integer keys, CBOR builds a static
hash lookup from field metadata. Apply the format's rule for duplicate
recognized keys. [JSON](../zf/src/ZfJSON.hh) · [CBOR](../zf/src/ZfCBOR.hh) · [Framework matching rules](framework.md#compile-time-data-and-matching)

The output path follows the same division. The object handler iterates the
filtered field list. `saveField` handles naming, omission, and field placement.
`saveValue` handles the scalar, vector element, or nested type. Nested UDTs
dispatch to their selected handler. Use `UDTVec` for a stored vector of records.
The element type comes from the destination array. Its schema uses the selected facet.
For standalone collections, an `AsArray` can supply element properties
and an `AsMap` can supply value properties independently of the enclosing
member. Keep scalar formatting and scanning paired, and let the wire writer
perform any quoting and escaping required at that location. Reuse shared
conversion policies where the input representation fits. For instance, Cf,
TOML, and YAML use `ZfTreeLoad` with their own policies. [JSON](../zf/src/ZfJSON.hh) · [Shared tree loader](../zf/src/ZfTreeLoad.hh)

## Object construction, persistence, and partial updates

Apply the shared `ZfFieldFilter` definitions to active fields of the selected
facet. The filters establish field membership even when the public operation
is specialized, as with a CSV row callback. [Filter definitions](../zf/src/ZfStruct.hh) · [Standard object contract](../zf/README.md#standard-construction-load-and-update-contract)

| Operation | Convention |
| --- | --- |
| `ctor()`, `alloc()`, `new_(storage)` | Where supported, construct by value, allocate, or construct in caller-supplied storage. Pass `Ctor<I>` fields in index order, then initialize the remaining writable `Init` fields. Getter-only fields can supply constructor arguments. |
| `load(o)` | Apply the `Load` filter to an existing object through writable accessors, including writable constructor-bound fields. The existing object's constructor does not run. |
| `update(o)` | Apply the `Upd` filter (mutable fields and primary-key fields) through available setters. Document how missing fields, explicit defaults, and `Reset` affect the destination. |
| `save(out, o)` | Use `Save`: active fields that are writable, constructor-bound, or members of a key. Borrowed field adapters can preserve the original field's save membership via `SourceSave`. |
| `saveUpd(out, o)`, `saveDel(out, o)` | Where exposed, delegate to the ordinary save path with the update filter or the primary-key-only deletion filter. The caller chooses what to do with the resulting payload. |

The shared tree loader's array update touches the common prefix, while its
map update replaces supplied keys. A newly constructed nested field or a
newly selected union alternative has its own construction step.
[Tree load policies](../zf/src/ZfTreeLoad.hh)

## Field presence, null, and defaults

For each field selected by the operation, establish whether its mapped
location occurs in the input. The field type and its properties govern
conversion of a supplied value. The format determines which states have
distinct wire representations. [Standard object contract](../zf/README.md#standard-construction-load-and-update-contract)

| Input state | What the reader knows |
| --- | --- |
| Absent (missing) | Lookup found no mapped field. Apply the operation's missing-field policy. |
| Present with explicit null | The field occurred and the wire value denotes null. Apply the field type's null conversion. A scalar may receive its Z null sentinel and a pointer may receive a null pointer. |
| Present with a value | Decode the supplied value, including an empty string, zero-length bytes, an empty collection, zero, or false wherever the format represents it. Use the matched location to establish presence even when the decoded value has zero length. |

JSON and the shared tree object loader illustrate the presence rules used
by XML. A missing constructor argument receives the field fallback, such
as `Field::deflt()` for a scalar or an empty sequence for a vector.
For remaining writable fields during construction, and for full load,
assign a field if present, marked `Reset`, or explicitly defaulted.
Otherwise retain its initializer or existing value. On partial update,
assign an eligible field if present or marked `Reset`. An explicit
default alone leaves a missing update field untouched. For example, with
a mutable scalar initially set to 7 and no `Reset`, omission preserves 7
on update and a supplied null applies the scalar's null conversion.
[JSON object handler](../zf/src/ZfJSON.hh) · [Shared tree object loader](../zf/src/ZfTreeLoad.hh)

Each adapter applies its own missing-input and validation policy within
the shared field filters. For example, ASN.1 full load assigns the field
fallback for a missing slot. Where required-field checks apply, presence
satisfies the occurrence check and the supplied value still goes through
typed conversion. [ASN.1 object handler](../zf/src/ZfASN1.hh) · [Tree loader required-field check](../zf/src/ZfTreeLoad.hh)

On save, apply the operation's field filter and the format's type-specific
omission rules before encoding the value. For example, JSON's `Opt`
can omit a null numeric member. A retained member can carry an explicit
null where its formatter and wire location support it. Round-tripping
absence, null, and empty as distinct states requires both the destination
type and the wire mapping to preserve the distinction.
[JSON field writer](../zf/src/ZfJSON.hh) · [CBOR field writer](../zf/src/ZfCBOR.hh)

## Borrowed and owning fields

All Z format adapters use the same load and save lifetime contract.
The destination member's C++ type determines ownership on load. A span
loaded from a buffer refers to the bytes in that buffer. Keep the buffer
alive and its storage valid for every use of the span. Reusing the buffer
can change the value seen through the span. Loading the same field into
an owning string such as `ZtString<>` copies the characters into the
string's own storage. The string remains valid after the input is reused
or released. The same rule applies to byte spans and owning byte arrays.
[JSON value loading](../zf/src/ZfJSON.hh)

For a load from a parse tree, identify the storage holding the field's
characters. JSON text can reside in the original input. Cf, YAML, and TOML
can load from characters owned by the tree. A span borrows that backing
storage in either case. An owning string is independent of both tree and
input once loaded. [Shared tree value loading](../zf/src/ZfTreeLoad.hh)

During synchronous save, the source object and the backing bytes of any
span members must remain valid while the adapter reads them. Once save
returns, the serialized bytes written to an owning output buffer have that
buffer's lifetime. The caller can reuse or release the source.

## Scanning and diagnostics by format

| Adapter | Input, result, and lifetime conventions |
| --- | --- |
| [JSON](../zf/src/ZfJSON.hh) | Scan writable text. Unquoting and byte decoding can compact or overwrite input. The tree owns nodes and borrows text. Check consumed length and object-handler validity. Unknown fields can be skipped and duplicate recognized IDs invalidate the object handler. |
| [URI](../zf/src/ZfURI.hh) | General path/query scanning borrows writable input for decoded spans. Direct `loadPath` and `loadPathPrefix` avoid the tree for routing. Path position and query names have distinct mappings. |
| [YAML](../zf/src/ZfYAML.hh), [TOML](../zf/src/ZfTOML.hh), [Cf](../zf/src/ZfCf.hh) | Scan immutable text into owned `ZfTree` keys and scalars. A borrowed result can depend on the tree after the source text is released. YAML and TOML scanners expose location and reason. Configuration convenience APIs can throw `ZeException`. Each grammar defines its limits and supported syntax. |
| [ASN.1](../zf/src/ZfASN1.hh) | Tags, positions, and lengths drive traversal. Size and write passes share encoding decisions. Input handlers use spans and some scalar conversions use writable backing. Retain the encoded storage while borrowed results refer to it. |
| [CBOR](../zf/src/ZfCBOR.hh) | Scan one binary item with an explicit result. Object handlers locate values in input spans and support both text and integer keys. Check consumption when the caller expects exactly one item. |
| [CSV](../zf/src/ZfCSV.hh) | A header maps columns once. The reader offers typed operations during each row callback, backed by writable input and temporary row storage. Copy retained data as needed. The writer emits bounded records and reports overflow. File I/O is handled by ZiCSV. |
| [D-Bus](../zf/src/ZfDBUS.hh) | A view carries bytes, signature, starting offset, and byte order. Checked handlers expose a result with an error and offset. Preserve the bytes and signature for the handler lifetime. Measured output depends on values remaining stable through emission. |
| [CLI](../zf/src/ZfCLI.hh) | Map long and short options and positions through metadata. Parsing can modify argument storage. Borrowed fields need that storage to survive the call. Diagnostics can identify the offending argument. Output supports command text or an argument vector. |

Document which object owns every returned pointer, span, deferred union, or
lazy vector. Distinguish the caller's buffer, an owned tree, and temporary
handler or callback storage. Use in-place decoding where the input contract
allows mutation and it saves a copy. Use stack or inline scratch for common
sizes (`ZtScratch`, `ZtBuiltin`), with the established heap fallback for
larger values. Stream output into the caller's sink. Record whether an error
can leave input mutated, output partially written, or an earlier field
already assigned. Scanning offsets, handler validity, exceptions, and binary
result objects serve different callers. Specify the actual error contract at
each public entry point. [Storage guidelines](framework.md#storage-and-lifetime) · [Zf source contracts](../zf/src/EGM.md)

## SBE layouts and ownership

`ZfixSBE` compiles the active `ZfStruct` facet into a fixed layout
followed by groups and variable data. `SBE::Offset`, `BlockLength`,
`SinceVersion`, `Encoding`, `Count`, `Null`, and `Optional` describe
wire slots. `Group<Entry, Dimensions>` and `VarData<Length>` describe
the variable tail. The raw view preserves wire values. Materialization
reports a conversion error when a native enum, choice, decimal, or time
value cannot represent the wire value.

Views and span fields borrow their bounded input. An owning string or
array copies its bytes on materialization. A FIXP receive context owns
the pooled frame. Keep a context copy alive with any span or iterator
retained beyond the callback. A version-inactive field supplies the
native fallback on a selected load or update. Optional fixed nulls and
present empty variable fields have separate representations.

Each root and group uses its acting block length. Count metadata and
known dimension or length encodings establish variable boundaries. An
uncounted schema can declare `SBE::FixedExtensions` where its venue
guarantees fixed-only evolution. If a newer variable layout is
unresolved, verification reports the first unknown offset and the
caller can use its enclosing frame to continue.
[Standalone SBE API](../zfix/README.md#sbe-and-managed-fixp)

## Checks for an adapter

Use the public entry points in tests. Exercise constructor order, a getter-only
constructor argument, a writable constructor argument, partial update, and the
selected update/delete output fields. Check a custom facet through a nested
value and verify that scalar property overrides survive the trip. Include
missing fields, explicit nulls, and present empty values wherever the format
distinguishes them. Start partial updates with populated fields so omission
and assignment have observably different results. Check repeated fields,
malformed input, and trailing input wherever the format
distinguishes them. Check representative wire text or bytes as well as a
round trip: matching bugs in the writer and reader can otherwise pass.
The metadata, URI, CBOR, and cross-format configuration tests provide examples.
[Metadata tests](../zf/test/ZfStructTest.cc) · [URI tests](../zf/test/ZfURITest.cc) · [CBOR tests](../zf/test/ZfCBORTest.cc) · [Configuration tests](../zf/test/ZfConfigTest.cc)
