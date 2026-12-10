# ZfXML implementation plan

**Author** Huw Rogers

**Status** Draft for section review

**Date** 2026-12-09

## Overview

Add a general-purpose XML adapter to `zf`. An application describes its
C++ fields once and uses the XML facet to load a document or save a value.
The [XML specification](spec.md) defines the mappings. The [adapter
conventions](../../../docs/adapter_patterns.md) define how construction, updates, field
filtering, and borrowing work for callers.

## The Problem

Z applications can already use typed mappings for JSON, YAML, and other
formats. A developer working with an XML schema also needs to distinguish
attributes from children, identify names by namespace URI, and retain the
order of children with different tags. A lookup keyed only by local field
name would lose information needed to read an SBE schema.

The original [schema fixture](../../../zv/test/schema-fixture.xml) contains
an `Observations` message with four `field` children, followed by a
`group` and a `data` child. Inside the group, a field has an unqualified
`type` attribute and a qualified `fmt:format` attribute. A typed reader
must recover both attributes and the declaration order.

## Goals

- Use the same XML facet to construct, load, update, and save mapped values.
  Verify the XML forms in the specification against expected input and
  output, including cases where several C++ members share an XML element.
- Load the synthetic schema fixture through the public adapter. Verify ordered
  declarations and qualified names, repeat with different namespace prefixes,
  and check that saving and reloading preserves the mapped values and order.
- Demonstrate the shared lifetime contract with the same input loaded into
  a span and an owning string. The span refers to its backing storage. The
  owning string remains usable after the input is released. Apply the same
  contract to byte fields and captured markup.
- Preserve the specified value when writing text, attributes, and CDATA.
  Include a carriage return in text and a tab in an attribute so the tests
  detect XML normalization. For `XML::Nested`, check the captured inner
  markup byte for byte on save. [Nested markup](spec.md#nested-markup)

## Non-Goals

[ZfixSBE](../../zfix/010_sbe/requirements.md) owns binary message encoding
from C++ field metadata. Generating code from an XML schema is outside its
scope. The same phase covers managed FIXP session recovery in `libZfix`.
Venue adapters own their proprietary packet framing.
An ordinary XML `String` or `Bytes` mapping gives the caller the decoded
text or bytes. The caller can pass those to a second reader. Certificate
interpretation belongs to the certificate reader.

## Technical Plan

Treat XML as a latency-sensitive text format for both schema files and live
messages. Match fields from the caller's buffer, borrow values where the
destination permits, and write directly to the sink. Use the intermediate
representation established by JSON: scan the structure once, then perform
typed conversion only for the fields selected by the handler.

```text
input span -> scan -> owned XML nodes with borrowed source spans
           -> scoped name matching and facet field lookup
           -> typed handler -> constructor arguments or writable members

C++ value -> facet and operation filter -> element, attributes and content
          -> XML escaping or fragment emission -> caller's sink
```

### Code and public entry points

Put the XML facet, properties, ADL format selection, typed handlers, and
caller entry points in `zf/src/ZfXML.hh`. Put type-independent token scanning,
entity processing, and writer routines in `zf/src/ZfXML.cc`. Register both
with the existing [Zf library target](../../../zf/src/CMakeLists.txt).
Register `ZfXMLTest` with the [Zf unit tests](../../../zf/test/CMakeLists.txt).
Register the file-backed `ZvXMLTest` with the [Zv tests](../../../zv/test/CMakeLists.txt),
which already use the Zi file and test support libraries.

Follow the JSON calling sequence. Pass a writable input span to `ZfXML::scan`,
check the consumed offset, and retain the root returned with it. Bind
`ZfXML::handler<Foo>(root.ptr())`, check validity, then call `h.load(foo)`.
The handler borrows the root for the operation. Loaded input spans and owning
members follow the shared lifetime contract. The handler exposes construction, load into an existing object,
and filtered update using the [shared field contract](../../../docs/adapter_patterns.md).
The save family selects full, update, or deletion fields through the same
writer. Select the XML representation with `ZfXML_Fmt(T *)`. Read the
type's defaults independently through the shared `ZfStruct_Props(T *)`
ADL lookup. For each applicable property use the explicit field setting,
then the type setting, then the adapter default. Derive this metadata at the parent field
dispatch point. Build the parent's lookup from the effective expanded
name so construction, load, and update all find the same field. On save,
use that metadata to test omission before committing a wrapper, start tag,
or attribute. Pass the applicable value properties and selected facet to
the child. Resolve collection entry and item properties in their own
scope. [UDT field precedence](spec.md#properties-of-a-udt-used-as-a-field)

Keep the facet in nested conversions. Reuse
the Z byte, number, and time codecs for scalar values. XML supplies the
escaping and unescaping for their location.

### Reading and matching

Give each element an attribute collection, document-ordered text and child
content, and the range of its original inner XML. Own the structure from the
root. Borrow names and lexical values from the input. JSON provides the
precedent for node allocation via `ZmHeap`, inline container capacity, and
heap fallback. Size XML storage for its own node shapes. Scalar conversion
belongs in the typed reader. In particular, retain the original spelling
of entity references during the structural scan so `Nested` can recover
the source markup. [JSON node layout and handler](../../../zf/src/ZfJSON.hh)

Track element boundaries and scoped namespace declarations while scanning.
Resolve an element or attribute name using all declarations on its start tag,
including declarations written after the name's first use. A default
namespace applies to an unprefixed element. An unprefixed attribute has no
namespace. Restore the enclosing bindings on exit. Match the resulting URI
and local name for root elements, fields, and union alternatives.

Use the facet's known names to dispatch to field slots, following the
[JSON lookup pattern](../../../zf/src/ZfJSON.hh). Within a selected child,
apply attribute discriminators or sibling occurrence indexes where declared.
Collect repeated values in input order. For `XML::Text`, take only direct
character data. For `XML::Nested`, record the original inner range before
any in-place decoding could change it. Rely on the application's
disjoint-view precondition. [Nested markup](spec.md#nested-markup)

### Writing

For each retained element, collect its mapped attributes and namespace
declarations before closing the start tag. Emit its direct text and children
in mapped order. Fields sharing `XML::In` contribute to a single wrapper.
Dispatch an array of unions entry by entry so different child types remain
interleaved. Apply the operation filter before deciding whether a field
contributes output.

Ordinary text, attributes, CDATA, and raw nested markup require distinct
writer paths. Preserve an attribute tab with a character reference and a
text carriage return with `&#xD;` where literal XML would normalize it.
Leave CDATA to emit the latter reference and split sections around `]]>`.
Write the stored fragment bytes directly to the sink between the mapped
element's tags. Treat the fragment as opaque during emission.

### Verification

Drive the public entry points with each mapping case from the spec. Check
wire output independently of reloading it. Exercise out-of-order fields,
constructor argument order, updates, borrowed spans, and owning copies.
Run buffer, sink, and lifetime assertions in `zf/test`. In `zv/test`, read the
synthetic schema XML into writable storage, retain it through borrowed reads,
save the mapped value to a temporary file, and reopen it for the reload.
Use that fixture to test qualified declarations and attributes,
sibling order, group nesting, and equivalent prefix spellings. Evaluate the
reader with both a small mapped message and the schema fixture, recording
input passes, temporary allocations, and the cost of skipping unrelated
content. Track node allocation separately from copying source text.

Exercise `AsJSON` through an enclosing XML object: load a typed payload
from escaped element text, CDATA, and a quoted attribute. Save and reload
through a custom facet and verify filtered output. Include a plain string
holding the same JSON, an invalid typed payload, and borrowed and owning
string members inside the typed payload.

### Design decisions

**Q1. Reader representation (resolved).** Align with `ZfJSON`. Scanning
produces a facet-independent structural tree borrowing the caller's input.
A typed handler indexes the fields it needs from that tree. This incurs
structural storage even for unselected branches and avoids reparsing the
document separately for each field.

**Q2a. Namespace identity (resolved).** Give each name-bearing property
an optional second argument for its namespace URI. Apply this to `AsTag`, `AsArray`, `AsMap`,
`Tag`, `Attr`, `In`, `KeyAttr`, and `Nested`. Store the local name and
URI together in handler metadata and use that pair for lookup and output.
The one-argument form selects a name in no namespace. Normalize the
single-name `NS` shorthand from case 11 to the same pair. In case 13,
`Tag<"bar", "urn:elem">` and `Attr<"id", "urn:attr">` each select their
own name. [Qualified names](spec.md#qualified-names)

**Q2b. Standalone collection roots (resolved).** Declare the root with
`AsArray<"book">` or `AsMap<"rates">`. Both accept an optional namespace
URI in the same position as `AsTag`. Reuse the struct root check and
writer for all three formats. Select the format hook on the concrete
collection type. The derived types `Book` and `Bids` each declare their
own `AsArray` root and share one `ZfStruct` mapping for `Level`. Keep array
item and map value type codes and formatting properties available to the
typed handlers, as in [ZfJSON](../../../zf/src/ZfJSON.hh).

**Q2 (resolved).** After the collection root name and URI, use `XML::Tag`
for a scalar array's item tag or a map's entry tag. A map's next selector
is `XML::Attr` for the runtime key. Default these map selectors to
`Tag<"entry">` and `Attr<"key">` and bind the value to the entry content.
For a standalone `AsString` or `AsJSON` value, compose an `AsTag` struct
with one `XML::Text` member. [Collection declarations](spec.md#scalar-array-items-and-runtime-map-entries) · [Standalone documents](spec.md#standalone-text-and-json-documents)

**Q3. Fragment namespaces (resolved).** Write the fragment verbatim.
Any namespace context its contents depend on belongs to the application.

**Q4. Overlapping views (resolved).** Overlapping raw and decoded views
are an application programming error. Omit runtime overlap checks. A
compile-time diagnostic for provable overlap is an optional, low-priority
improvement. Document handler reuse after in-place decoding separately
for valid mappings.

**Q5. Typed embedded JSON (resolved).** Provide the opt-in `ZfXML::AsJSON`
type format. Scan XML-decoded character data with `ZfJSON` and delegate
construction, load, or update to `ZfJSON::As<T>::Handler<T, Facet>`.
Surface inner scan or handler failure through the outer typed operation.
Retain the JSON nodes for as long as a handler or deferred result refers
to them. A borrowed string member needs writable input backing that survives
the operation; a call-local conversion buffer cannot back such a member.
On save, forward the active filter to the JSON handler and let the XML
writer escape its output once for the mapped location. Ordinary `String`
and `Bytes` fields keep their existing contracts.
[URI handler](../../../zf/src/ZfURI.hh) · [CLI handler](../../../zf/src/ZfCLI.hh)

## Alternatives Considered

| Alternative | Benefit | Rejected by author |
| --- | --- | --- |
| Build an owned configuration tree for every XML document, as YAML and TOML do. | Copied keys and scalar text stay available after the caller releases the input. | XML also serves latency-sensitive callers. Copying every scalar would charge that cost even when the caller wants a span. The approved JSON-style reader owns structural nodes, borrows input, and copies a value when the destination owns it. [Adapter conventions](spec.md#adapter-conventions) |
| Interpret a certificate as part of loading a Base64 attachment. | A certificate consumer could obtain the parsed value in one call. | The XML byte mapping delivers the attachment bytes. The caller chooses the certificate reader and when to invoke it. WebAuthn uses this two-step pattern for another binary payload: it decodes an attestation attachment and later loads those bytes with `ZfCBOR`. [Byte fields](spec.md#byte-fields) · [WebAuthn consumer](../../../zum/src/zumd_webauthn.cc) |
| Mirror JSON's field-renaming and quoted-number properties literally. | Callers could reuse the familiar `ID` and numeric `String<Fmt>` spellings. | `Tag` and `Attr` already specify the XML name and its location. A second name would need a precedence rule. Both attribute and element values carry numbers as text, so `Number<Fmt>` determines their spelling. [Field properties](spec.md#field-properties-shared-with-other-adapters) |
| Attach indentation, namespace prefix preferences, and empty-element spelling to each field. | An individual field could override the document's presentation. | Each save operation has one writer that can apply these choices consistently across fields. Field-level formatting remains available where it changes how that value is written, such as `CDATA` for element text. [Writer options](spec.md#writer-options) |

## Detailed Implementation Plan

### File changes

Paths are relative to the repository root. Each slice below includes its reader,
writer, and tests so that the supported mappings can be exercised end to end.

| File | Change and purpose |
| --- | --- |
| [zf/src/ZfStruct.hh](../../../zf/src/ZfStruct.hh) | Provide the shared `ZfProps<...>` list and unevaluated ADL lookup with its empty-list fallback, as specified by [phase 009](../009_udt_props/plan.md#declaration-and-precedence). Reuse this declaration across both phases. |
| `zf/src/ZfXML.hh` | Create the public header. Declare the scan result and node views, XML facet and field properties. Define the typed handlers, field lookup, writer traversal, and top-level API. |
| `zf/src/ZfXML.cc` | Implement the type-independent scanner, namespace scope handling, character and entity decoding, and XML output escaping. Keep these routines in the library so each facet uses the same implementation. |
| [zf/src/CMakeLists.txt](../../../zf/src/CMakeLists.txt) | Register the source under `SOURCES` and the installed header under `HEADERS` on the existing `Zf` library. |
| `zf/test/ZfXMLTest.cc` | Create a TAP test executable using the public installed-style header. Define small facets for cases 1–17 and typed JSON. Check values, wire spelling, failures, and storage lifetimes in memory. |
| [zf/test/CMakeLists.txt](../../../zf/test/CMakeLists.txt) | Register `ZfXMLTest` with `z_add_unit_tests`. |
| `zv/test/ZvXMLTest.cc` | Exercise the exchange schema through the public XML buffer and sink API with real file I/O. Use `ZiFile` and the test directory managed by `ZiTestResidue`, following [ZvYAMLTest](../../../zv/test/ZvYAMLTest.cc). |
| [zv/test/CMakeLists.txt](../../../zv/test/CMakeLists.txt) | Register `ZvXMLTest` alongside the existing adapter file tests with `Zv` and `ZiTest`. Give the target a source fixture directory as in [the TOML test](../../../zv/test/toml-support.cmake). |
| [`zv/test/schema-fixture.xml`](../../../zv/test/schema-fixture.xml) | Include the original synthetic schema with the file-backed tests so they run offline from a source distribution. |
| [zf/README.md](../../../zf/README.md) | Document the public scan/check/bind/load/save sequence with a complete lifetime example. Include captured markup and an opt-in JSON field. |
| [zf/test/README.md](../../../zf/test/README.md) | Document both XML test targets, the schema fixture's location and provenance, and how to run each suite. |

### Implementation slices and acceptance

1. **One struct from input through output.** Register the library and test
   files. Scan a root element, attributes, children, text, and empty-element
   tags. Track consumed input and return an error on truncation before
   giving the caller a usable root. Bind the XML facet using the field ID
   as the default child name. Implement `AsTag`, scalar text, `Tag`,
   `Attr`, and `Text`. Reuse the Z scalar scanners and formatters. Read
   the start tag before performing any in-place conversion of its values.
   Emit attributes before content. **Accept** when cases 1–6 load known wire
   examples and produce independently expected values and XML. Include an
   out-of-order child, both empty-element spellings, and a field value that
   requires escaping. Exercise an element whose binding is declared on
   the same start tag.

2. **Field selection and shared elements.** Build indexed field lookup once
   per object handler. Reuse `ZfFieldFilter` for construction, `load`,
   `update`, `save`, `saveUpd`, and `saveDel`. Apply `In`, `KeyAttr`,
   and `Index` to that lookup. Use document order for indexes among matching
   siblings and facet order for ordinary output. Group fields that share
   a wrapper before emitting its start tag. Add child UDTs and `AsString`.
   Load and save `<ccy>USD</ccy>` through a root struct with one text member.
   **Accept** when cases 7–10, 12, 14, and 17 pass. Check that swapping
   keyed siblings preserves their mapping and swapping positional siblings
   changes it. For case 14, exercise two fields of the same UDT and the
   standalone type. Check that a field tag overrides the type's expanded
   name on load and save, that an unrelated type property is inherited,
   and that a field's explicit `Optional<false>` overrides `XML::Opt`
   declared by `ZfStruct_Props(Party *)` for that member only. Include a
   JSON property in the same list and verify the XML output. Give an unannotated member a C++ ID that
   differs from the type's tag. Load it by the inherited name and URI.
   Save null pointer members of the same type with inherited `Opt` and
   explicit `Optional<false>`. Assert the exact absence of the first
   element and the qualified nil attribute on the second. Exercise
   filtered save so an omitted member alone cannot create a shared wrapper.
   Verify constructor order, getter-only constructor fields,
   partial updates, and absent versus present-empty strings with a
   presence-capable destination. Track a nil element as a present field.
   Compare construction, load, and update against the equivalent JSON
   inputs for an omitted field, an explicit null, and an empty string.
   Start with a populated mutable scalar to distinguish omission from
   assignment of the type's null value on update. Include a reset field.

3. **Namespaces and collections.** Use the Q2a naming contract at root,
   field, wrapper, and alternative selection. Bind by URI and local name.
   Scope declarations through descendants and restore shadowed bindings
   when leaving an element. Wire `AsArray` and `AsUnion` to ordered
   children. For scalar items, use the collection's item tag and the
   scalar codec. For each matching map entry, read or write its runtime
   key through the declared attribute and dispatch its content to the
   mapped value's codec. Keep case 8's fixed field discriminator separate.
   **Accept** when cases 11, 13, 15, and 16 pass, including prefix
   substitution, default namespaces, unqualified attributes, and names
   that share a local part but belong to different namespace URIs. For
   case 13, change only the attribute URI and verify that the field no
   longer matches. Exercise both case 11 declarations against the same
   input and compare their output by expanded name. Check empty and
   repeated collections. For a named array and map, bind the expected
   standalone root and reject a root with the wrong name or URI. Round-trip
   the same levels through `Book` and `Bids`. Assert that each writes its
   declared root, accepts that root on load, and rejects the other's root.
   Check the scalar prices array and both rates map declarations against
   the spec's wire examples. Use two different keys to verify that each
   key stays paired with its value. Exercise independently qualified
   entry and key selectors under an unqualified root.
   In `ZvXMLTest`, load the fixture's `Observations` and assert
   the actual order, attribute values, and nested entries before saving it.

4. **Scalar formats and the writer.** Implement the specified numeric,
   time, and byte properties against existing Z codecs. Implement `BoolFmt`,
   `List`, optional omission, CDATA, and the document writer options.
   Keep attribute normalization and text escaping location-specific.
   **Accept** when the same byte value round-trips through every supported
   encoding, a raw ampersand survives escaping, and integer hex is distinct
   from byte hex. Check list whitespace, all four boolean input spellings,
   timestamp units, prefix preferences, and mixed content with indentation
   enabled. Independently parse output containing an attribute tab, text
   carriage return, and a CDATA terminator. Compare type-specific save
   decisions with JSON for ordinary and optional fields. Check nil output
   on an element, omission for an attribute with no null spelling, and
   empty text for a string that JSON saves as `""`. Read the nil attribute
   with another prefix bound to the same URI and verify that an unqualified
   `nil` attribute does not mark the element nil. [Explicit null](spec.md#explicit-null)

5. **Exact fragments and embedded JSON.** Use a fixture containing entity
   references, an inherited prefix, and text on both sides of a child.
   Compare the emitted wrapper and fragment with expected bytes when the
   destination omits or rebinds that prefix. Add `AsJSON` using the
   selected facet as in the URI adapter. Bind its typed handler only after
   XML character decoding; propagate JSON scan or handler failure. On
   save, pass the active filter to JSON and escape once for the XML location.
   **Accept** when a captured fragment preserves its exact spelling,
   an owning destination survives release of input, and borrowing uses
   caller-backed storage. Exercise disjoint raw and decoded fields, escaped text,
   CDATA, quoted attributes, and invalid typed JSON. Check that the standalone
   payload wrapper loads and saves JSON directly in the root's text.
   A plain string holding
   the same characters must load without invoking JSON.

6. **Integration and handoff.** Finish the module and test documentation.
   Check a custom facet through nested values, parse emitted XML with an
   independent reader, and run the complete fixture test offline. Compare
   the loaded message and group declarations against the synthetic fixture,
   including `fmt:format`. Recheck allocations and input passes on both
   small messages and the full schema. Record the observed results alongside
   build, test, and memory checks.

At slice handoffs review the declarations, Z types, ownership, allocations,
and matching behavior against the repository and adapter guides. Batch the
incremental build and focused tests at major milestones using the current
configured directory. Build and run `bin/ZfXMLTest` and `bin/ZvXMLTest`.
At final integration run `make -C zf test` and `make -C zv test`, rebuild
configured dependents with `make`, run `make test`, run the source verifier
on the changed files, and use Valgrind Memcheck on the XML executable for
the final memory check. [Build workflow](../../../docs/build.md) · [Test workflow](../../../docs/testing.md)

The [existing-adapter plan](../009_udt_props/plan.md) applies the same
ADL property lookup and precedence to existing formats. XML needs only
the shared declaration and lookup from that work.
