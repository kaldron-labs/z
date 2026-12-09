# ZfXML

`ZfXML` is a general-purpose XML adapter in `zf`, alongside `ZfCf`,
`ZfYAML`, and `ZfTOML`. As with the JSON, CSV, URI, CBOR, and ASN.1
adapters, a `ZfStruct` mapping describes how to load a C++ value and
save it again. A user-defined type selects its XML format with
`ZfXML_Fmt`. Field properties on the XML facet describe where each value
appears.

The first intended consumer is a future `zsbe` schema compiler alongside
`zfb` and `zpb`. SBE uses XML for schema definitions and a binary encoding
for messages. The XML adapter comes first. The SBE codec, transport framing,
and exchange session handling are separate work.

## Adapter conventions

`ZfXML` is a latency-sensitive text adapter. Its first consumer reads SBE
schema files, but applications may also load XML on a latency-sensitive
message path. Prioritize speed, efficiency, and resilience on the ordinary
typed load/save path. Minimize copies and per-message heap allocations.
Follow the `ZfJSON` scan/tree/handler model. The scan result owns the
structural nodes, and spans refer to the caller's buffer. An XML element
retains its attributes, ordered content, and original inner range so a
typed handler can match fields and capture nested markup. This permits an
intermediate representation without copying the document into `ZfTree`.

Limit validation on that path to what safe traversal and the requested
mapping require. For example, the reader must find the end of a child
element and resolve the namespace of a mapped name. It can skip an unmapped
subtree without converting each of its scalar values. Apply the same
priorities to XML carried on a connection or read from a file.
See [Latency and wire representation](../../../docs/adapter_patterns.md#latency-and-wire-representation).

`ZfXML` must follow the [Z format adapter conventions](../../../docs/adapter_patterns.md).
Keep the public API and type-dependent mappings in `zf/src/ZfXML.hh` and
the reusable scanner and writer routines in `zf/src/ZfXML.cc`. Use the
canonical XML facet, ADL-selected `As...` handlers, and the shared field
filters for construction, load, update, save, `saveUpd`, and `saveDel`.
Use the shared field-presence model and the JSON object handler's rules
for missing fields on construction, load, and update. Determine presence
from the matched XML location before converting its contents.
[Field presence, null, and defaults](../../../docs/adapter_patterns.md#field-presence-null-and-defaults)

Pass the selected facet through nested values. Field dispatch selects the
XML location, while value dispatch applies the type and formatting properties.

`ZfXML` follows the shared load and save lifetime contract for all fields,
including decoded text, `Bytes`, and `XML::Nested` fragments.
See [Borrowed and owning fields](../../../docs/adapter_patterns.md#borrowed-and-owning-fields).

The load entry point must document input mutability and how the caller
detects failure. Apply the guide's matching, scratch-storage,
and direct-output conventions while preserving XML namespace identity,
ordered children, mixed text, and the serialized fragments specified below.

## Type formats

| Format | Load | Save |
| --- | --- | --- |
| `AsTag<"party">` | Load the element's attributes, text, and children using the type's `ZfStruct` mapping. | Write the mapped fields into one element. The type supplies `party` as its own element name. |
| `AsString` | Give a user-defined scalar's formatter the decoded character data from the mapped text or attribute. | Format the scalar as characters. The XML writer escapes them for their location, so the same currency type can produce `<ccy>USD</ccy>` or `ccy="USD"`. |
| `AsJSON` | For a UDT that opts in, decode the element text or attribute value and pass it to the typed JSON handler using the selected facet. | Serialize the UDT using its JSON handler, then write the resulting characters using XML escaping or the requested element CDATA spelling. |
| `AsArray<"book">` | Load one entry per matching child, in document order. | Write one child per entry, in collection order. A structured item can supply its tag through its type. For scalar items the mapping supplies the item name. |
| `AsUnion` | Select the alternative by the element's namespace URI and local name, then load it using that alternative's mapping. | Write the active alternative with its own tag. An array of unions can therefore preserve interleaved declarations of different types (case 16). |
| `AsMap<"rates">` | Read a runtime key and a value of the map's declared value type from each entry. | Emit each key and value in the locations specified by the entry mapping. For example, `<entry key="EUR">42</entry>` maps the key `EUR` to the integer `42`. Case 8 uses an attribute value to select a statically declared member. |

`AsTag<"party">`, `AsArray<"book">`, and `AsMap<"rates">` each name
the standalone root. Loading checks its local name and namespace URI.
Saving emits it once, including for an empty collection. Case 14 shows
how a containing field can supply the element name for a nested struct.

For case 15, declare the `Level` item's `ZfStruct` once. It uses
`AsTag<"level">` and maps `px` to an attribute. Two types derived from
the same collection can then declare their document names independently:

```cpp
using Levels = ZtArray<Level>;
struct Book : public Levels {
  friend ZfXML::AsArray<"book"> ZfXML_Fmt(Book *);
};
struct Bids : public Levels {
  friend ZfXML::AsArray<"bids"> ZfXML_Fmt(Bids *);
};
```

Given the same level, `Book` saves `<book><level px="41"/></book>` and
`Bids` saves `<bids><level px="41"/></bids>`. Each loads its declared
root using the shared item mapping.

The collection and scalar formats follow Z's existing adapter vocabulary.
[ZfJSON array, map, and string handlers](../../../zf/src/ZfJSON.hh) · [ZfTOML union handler](../../../zf/src/ZfTOML.hh)

### Properties of a UDT used as a field

`ZfXML_Fmt(T *)` selects the XML representation, including its declared
element name and any array item or map entry selectors. A separate ADL hook,
`ZfStruct_Props(T *)`, supplies the UDT's property defaults as
`ZfProps<...>`. A type can declare either hook independently. With no
matching properties overload the list is empty. The list can include defaults
for several adapters. XML consumes the properties applicable to its mapping.

On load and save, an explicit field property overrides the corresponding
type default, even when the field sets it to `false`. Other type defaults
still apply. Use the adapter default for any remaining property. Standalone
use starts with the type's format and applicable properties.

The parent uses those effective properties when it decides whether a
field is present on input or should be emitted on output. On input it
matches the effective local name and URI before testing presence. On
output it applies the operation's field filter, tests omission, and only
then emits the mapped name and value. The nested handler receives the
same effective value properties. Omission applies wherever the mapping
allows an absent member. A standalone document still has one root.

For example, `Party` declares its element name and omission default independently.

```cpp
struct Party {
  using Props = ZfProps<ZuFieldProp::XML::Opt>;
  friend Props ZfStruct_Props(Party *);
  friend ZfXML::AsTag<"party", "urn:party"> ZfXML_Fmt(Party *);
};
```

On a member declared as
`(buyer, (XML::Tag<"buyer">), UDT)`, the field selects the unqualified
name `buyer` and inherits `XML::Opt`. Adding `XML::Optional<false>` to
that field overrides the inherited omission setting for `buyer` alone.
The type's own fields, such as its `id` attribute in case 14, still use
their mappings on the selected facet.

With an unannotated `Party` member, the parent's lookup uses
`{"urn:party", "party"}` as its expanded name even when the C++ field
ID differs. A null value that satisfies the inherited `Opt` omission
rule contributes no element. A member marked `Optional<false>` instead
goes through the ordinary [explicit null](#explicit-null) save rule.

Resolve properties for the same role. A tag names a whole local-name/URI
pair. A field tag on a map member names its enclosing element, while the
tag in `AsMap` names each entry. Both apply at their respective levels.
Declare `XML::Index` and `XML::KeyAttr` on fields in the enclosing schema.

### Scalar array items and runtime map entries

| Type format | Example document | Load and save |
| --- | --- | --- |
| `AsArray<"prices", "", XML::Tag<"price">>` | `<prices><price>41</price><price>42</price></prices>` | Read the matching children's text as scalar items in document order. Write one `price` per item in collection order. |
| `AsMap<"rates">` | `<rates><entry key="EUR">42</entry></rates>` | Each `entry` child carries the runtime key in its `key` attribute and the mapped value in its content. Here the key is `EUR` and the integer value is `42`. |
| `AsMap<"rates", "", XML::Tag<"rate">, XML::Attr<"ccy">>` | `<rates><rate ccy="EUR">42</rate></rates>` | Read and write the same map using `rate` for the entry and `ccy` for the key. |

The second argument names the root namespace URI. Use `""` for an
unqualified root when supplying selectors after it. Each selector can
take its own optional URI. The map defaults are `XML::Tag<"entry">`
and `XML::Attr<"key">`. On save, write the actual key from each map
entry. Case 8's `XML::KeyAttr` writes a statically declared field ID.

### Standalone text and JSON documents

`AsString` and `AsJSON` describe content. For a standalone document,
declare an `AsTag` struct whose single `XML::Text` member uses that
content format. For example, given a `Payload` type that declares
`ZfXML::AsJSON`, this mapping loads and saves `<payload>{"baz":42}</payload>`:

```cpp
struct PayloadDoc {
  Payload value;
  friend ZfXML::AsTag<"payload"> ZfXML_Fmt(PayloadDoc *);
};
ZfStruct(, (PayloadDoc, XML), (value, (XML::Text), UDT));
```

The same mapping with `AsTag<"ccy">` and an `AsString` currency member
loads and saves `<ccy>USD</ccy>`. In both cases the member occupies the
root's direct text.

### Qualified names

`AsTag`, `AsArray`, `AsMap`, `XML::Tag`, `XML::Attr`, `XML::In`, `XML::KeyAttr`, and
`XML::Nested` each take a local name followed by an optional namespace URI.
The URI qualifies only that name. Omitting it selects a name in no
namespace. Case 11's existing `XML::NS<URI>` is shorthand on a field
with a single name to qualify. Use the URI on the selector itself when
a field names both a child and an attribute (case 13).

In a `ZfStruct` property list, parenthesize each property with a comma
in its template arguments. For example, write
`(Mutable, (XML::Attr<"id", "urn:attr">))`.

On load, match the local name and URI after resolving in-scope bindings.
A default namespace applies to unprefixed elements. Unprefixed attributes
always have an empty namespace URI. On save, write a name with the
declared URI and local name, using the writer's prefix preferences.
For example, `AsTag<"messageSchema", "urn:zof:test:schema">`
identifies the root in the test fixture whether its prefix is `doc` or
another prefix bound to the same URI. The same rule identifies a union
alternative declared with `AsTag`. [Synthetic schema](../../../zv/test/schema-fixture.xml)

## Mapping a struct

```cpp
struct Foo {
  const char *bar;
  int baz;

  friend ZfXML::AsTag<"foo"> ZfXML_Fmt(Foo *);
};

ZfStruct(, (Foo, XML),
  (bar, (...), String),
  (baz, (...), UInt32));

auto foo = Foo{"hello", 42};

ZfXML::save(std::cout, foo);
```

The following mappings represent the same `foo` value.

1. Each member is a child element containing text.

   Either:
   ```cpp
   ZfStruct(, (Foo, XML),
     (bar, (XML::Tag<"bar">), String),
     (baz, (XML::Tag<"baz">), UInt32));
   ```
   or:
   ```cpp
   ZfStruct(, (Foo, XML),
     (bar,, String),
     (baz,, UInt32));
   ```

   would print:

   ```xml
   <foo><bar>hello</bar><baz>42</baz></foo>
   ```

2. Both members are attributes of the root element.

   ```cpp
   ZfStruct(, (Foo, XML),
     (bar, (XML::Attr<"bar">), String),
     (baz, (XML::Attr<"baz">), UInt32));
   ```

   would print:

   ```xml
   <foo bar="hello" baz="42"></foo>
   ```

3. The empty-element spelling is equivalent to case 2. The same mapping reads both.

   Use the case 2 declaration unchanged. The writer can use the empty-element spelling whenever an element has no content.

   ```xml
   <foo bar="hello" baz="42"/>
   ```

4. `bar` is an attribute and `baz` is the text of the root element.

   A standalone `XML::Text` binds the field to the direct character data of the current element.

   ```cpp
   ZfStruct(, (Foo, XML),
     (bar, (XML::Attr<"bar">), String),
     (baz, (XML::Text), UInt32));
   ```

   ```xml
   <foo bar="hello">42</foo>
   ```

5. Each child element identifies a member and carries its value in a named attribute.

   Combine `Tag` and `Attr` on the same field. The tag selects a child of the current element, then the attribute supplies the value on that child. A lone `Attr`, as in case 2, selects an attribute on the current element.

   ```cpp
   ZfStruct(, (Foo, XML),
     (bar, (XML::Tag<"bar">, XML::Attr<"id">), String),
     (baz, (XML::Tag<"baz">, XML::Attr<"value">), UInt32));
   ```

   ```xml
   <foo><bar id="hello"/><baz value="42"/></foo>
   ```

6. `bar` is a root attribute and `baz` is a child element containing text.

   An unannotated field keeps its default child tag even when another field uses an attribute.

   ```cpp
   ZfStruct(, (Foo, XML),
     (bar, (XML::Attr<"bar">), String),
     (baz,, UInt32));
   ```

   ```xml
   <foo bar="hello"><baz>42</baz></foo>
   ```

7. `bar` is the direct text of the root element. The child element's text belongs to `baz`.

   On load, `Text` collects only direct character data, in document order. On save, field order puts the text before the child. A single scalar cannot retain where a child split the text on input.

   ```cpp
   ZfStruct(, (Foo, XML),
     (bar, (XML::Text), String),
     (baz,, UInt32));
   ```

   ```xml
   <foo>hello<baz>42</baz></foo>
   ```

8. Each child's `name` attribute identifies the member. Either child can appear first.

   `XML::KeyAttr<"name">` uses the named attribute as a discriminator. Its value defaults to the Z field ID. On save, it writes that ID and puts the member value in the child’s text. The declaration below emits the illustrated order and accepts either order on load.

   ```cpp
   ZfStruct(, (Foo, XML),
     (baz, (XML::Tag<"field">, XML::KeyAttr<"name">), UInt32),
     (bar, (XML::Tag<"field">, XML::KeyAttr<"name">), String));
   ```

   ```xml
   <foo><field name="baz">42</field><field name="bar">hello</field></foo>
   ```

9. Position identifies the member. The first `value` supplies `bar` and the second supplies `baz`.

   `XML::Index<N>` selects the zero-based occurrence among siblings matching the tag. Write the matching children in index order. This follows the explicit positional mapping used by `URI::PathIndex<N>`.

   ```cpp
   ZfStruct(, (Foo, XML),
     (bar, (XML::Tag<"value">, XML::Index<0>), String),
     (baz, (XML::Tag<"value">, XML::Index<1>), UInt32));
   ```

   ```xml
   <foo><value>hello</value><value>42</value></foo>
   ```

10. Both members appear under a shared wrapper that has no corresponding member in `Foo`.

    `XML::In<"details">` selects a wrapper relative to the current element. Inside it, the default child tag is still the field ID. Both fields share one wrapper on load and save.

    ```cpp
    ZfStruct(, (Foo, XML),
      (bar, (XML::In<"details">), String),
      (baz, (XML::In<"details">), UInt32));
    ```

    ```xml
    <foo><details><bar>hello</bar><baz>42</baz></details></foo>
    ```

11. Both attributes have the local name `bar`. The unqualified attribute supplies `bar`, and the one in namespace `urn:quote` supplies `baz`. The prefix can vary.

    `XML::Attr<"bar", "urn:quote">` selects the qualified attribute. The single-name shorthand is `XML::Attr<"bar">, XML::NS<"urn:quote">`. Loading accepts any prefix bound to that URI. To reproduce the spelling shown, the writer can bind the URI to `q`.

    ```cpp
    ZfStruct(, (Foo, XML),
      (bar, (XML::Attr<"bar">), String),
      (baz, ((XML::Attr<"bar", "urn:quote">)), UInt32));
    ```

    ```xml
    <foo xmlns:q="urn:quote" bar="hello" q:bar="42"/>
    ```

## Additional cases for design review

Cases 12–17 were suggested during the brainstorm. Cases 12 and 13 still use
`Foo{"hello", 42}`. The others exercise types beyond two scalar members.

| Case | Example XML | Mapping question or proposed behavior |
| --- | --- | --- |
| 12. Shared child with an attribute and text | `<foo><entry id="hello">42</entry></foo>` | Both fields specify `XML::In<"entry">`. Map `bar` with `XML::Attr<"id">` and `baz` with `XML::Text`. Save one `entry` holding both values. |
| 13. Independently qualified names | `<foo xmlns:e="urn:elem" xmlns:a="urn:attr"><e:bar a:id="hello"/><baz>42</baz></foo>` | Map `bar` with `XML::Tag<"bar", "urn:elem">, XML::Attr<"id", "urn:attr">`. The child and its attribute match independently. The unannotated `baz` selects the child in no namespace. |
| 14. Nested struct with a field-specific tag | `<order><buyer id="7"/><seller id="8"/></order>` | Both members have type `Party`. The containing fields supply `buyer` and `seller`. Each element's contents use the same `Party` mapping. |
| 15. Repeated children in a collection | `<book><level px="41"/><level px="42"/></book>` | `AsArray<"book">` names the root. Items mapped with `AsTag<"level">` consume matching children in order. Exercise zero, one, and several entries and a present but empty wrapper such as `<book><levels/></book>`. |
| 16. Ordered children of different types | `<types><type name="A"/><composite name="B"/><type name="C"/></types>` | `AsArray` retains declaration order. `AsUnion` selects the entry type for each tag and emits that tag on save. SBE schemas contain several kinds of declarations. [Synthetic schema](../../../zv/test/schema-fixture.xml) |
| 17. Absent, empty, and whitespace text | `<foo/>`, `<foo><bar/></foo>`, `<foo><bar> </bar></foo>` | With a C++ field that represents all three states, load and save an absent member, a present empty string, and a present one-space string respectively. |

## Field properties shared with other adapters

| ZfJSON property family | ZfXML contract |
| --- | --- |
| `ID<"name">` | Use the Z field ID as the default child name. Override the name and select its location with `XML::Tag` or `XML::Attr`. These cover renaming without a separate `XML::ID`. |
| `BytesFmt<I>` | Mirror the five byte formats and the Base64 default described in [Byte fields](#byte-fields). |
| `NumberFmt<Fmt>` with `Number<Fmt>` and `String<Fmt>` | Use `XML::Number<Fmt>` for numeric spelling in text or attributes. The default formatter is `ZtFmt::Default`. JSON's numeric `String<Fmt>` selects a quoted token and has no XML counterpart. The type format `AsString` still maps user-defined scalars. |
| `TimeFmt<Fmt>` | Mirror `XML::ISO<Unit,NDP>`, `XML::FIX<Unit,NDP>`, `XML::CSV<Unit,NDP>`, and `XML::Unix<Unit,NDP>` for loading and saving times. Retain the ISO default. Unix uses the selected seconds, milliseconds, microseconds, or nanoseconds unit. FIX output uses `NDP`. ISO and CSV use their existing Z formatters' precision. |
| `Optional<bool>` and `Opt` | `XML::Optional<false>` is the default. `XML::Opt` means `XML::Optional<true>`. Apply ZfJSON's type-specific omission rules on save. Case 17 requires a field representation and output mapping that preserve an empty string as present. |

Reuse the shared `Enum`, `Flags`, numeric `Hex`, and `NDP` properties for
the field types that support them. Shared `Hex` controls integer spelling.
`XML::Hex` encodes a byte sequence. [ZfJSON property definitions and handlers](../../../zf/src/ZfJSON.hh)

### Explicit null

For an element-valued field, `xsi:nil="true"` (also `"1"`) represents
a present field with an explicit null. Match the attribute by local name
`nil` and namespace URI `http://www.w3.org/2001/XMLSchema-instance`.
A nil element has no text or children. It can still carry attributes.
The values `"false"` and `"0"` leave ordinary content handling in effect.
[XML Schema instance nil](https://www.w3.org/TR/xmlschema-1/#xsi_nil)

| XML mapping for `bar` | Field state passed to the typed handler |
| --- | --- |
| No matching child or attribute | Absent. Apply the operation's missing-field rule. |
| `<bar xsi:nil="true"/>` with the namespace in scope | Present with explicit null. Apply the field type's null conversion as for JSON `null`. |
| `<bar/>` or a mapped attribute `bar=""` | Present with empty character data. |
| `<bar> </bar>` | Present with one space for a string field. |

On save, apply the same type-specific decision as `ZfJSON`. If JSON
would omit the member under `Opt`, omit it. If it would emit a null
token for an element-valued field, emit an empty element with the
qualified nil attribute. If it would emit an empty string, emit empty
character data. These rules preserve only the states the C++ field and
its formatter distinguish. [JSON field save and load](../../../zf/src/ZfJSON.hh)

XML attributes have no explicit-null spelling. For a field mapped to an
attribute, omit the attribute when JSON would emit null. An attribute
with value `""` remains present and empty. The nil marker always
describes the element that carries it.

## XML field formatting

- **Booleans.** `XML::BoolFmt` controls output spelling. The default,
  `XML::Bool_true_false`, saves `true` or `false`. `XML::Bool_0_1` saves
  `0` for false and `1` for true. Both load all four spellings, in
  attributes and element text. For example, `active="true"` and
  `active="1"` load the same value. [ZfURI shorthand names](../../../zf/src/ZfURI.hh)
- **CDATA.** `XML::CDATA` requests CDATA sections when saving element text.
  Split a value containing `]]>` across adjacent sections so it reloads
  intact. For example, `a]]>b` saves as
  `<v><![CDATA[a]]]]><![CDATA[>b]]></v>`. Loading accepts escaped text
  and CDATA interchangeably. Attributes use ordinary XML escaping.
- **Lists.** `XML::List` stores a scalar collection in one attribute or
  element's text. Each item must format as one nonempty token without XML
  whitespace. Save the tokens in order with one space between them, as in
  `<book levels="1 2 3"/>`. On load, split on runs of XML whitespace
  (space, tab, carriage return, line feed), ignoring leading and trailing
  whitespace. An empty value yields zero items.

## Writer options

The writer controls indentation, emission of the XML declaration, preferred
namespace prefixes, and the empty-element spelling used in cases 2 and 3.
Indentation must preserve character data in mixed content such as case 7.
Namespace matching on load uses the URI and local name regardless of the
writer's preferred prefix.

## Byte fields

`ZfXML` adopts the [ZfJSON byte-format properties and Base64 default](../../../zf/src/ZfJSON.hh).
For a `Bytes` field, `(payload,, Bytes)` and
`(payload, (XML::Base64), Bytes)` have the same mapping. Saving the three
bytes `00 01 02` produces the following child element. Loading it returns
those same three bytes.

```xml
<payload>AAEC</payload>
```

`XML::Base64`, `XML::Base64URL`, `XML::Base32`, and `XML::Hex` select
the corresponding Z encoder on save and decoder on load. The same formats
apply to element text and attribute values. For example,
`(payload, (XML::Attr<"data">, XML::Hex), Bytes)` saves those three bytes
as `data="000102"`. The caller decides how to interpret the decoded blob.
A certificate attachment, for example, loads as bytes. The caller passes
those bytes to a certificate reader in a second operation.

`XML::Raw` treats the bytes as XML character data. The bytes must represent
valid XML text. Saving applies ordinary XML escaping, and loading returns
the bytes of the decoded text. For example, a raw field containing `A&B`
saves as `<payload>A&amp;B</payload>` and loads back as `A&B`.

## Nested markup

A struct with a `bah` member can capture the complete XML fragment inside
the named child as a `String` or `Bytes` field.

```cpp
(bah, (XML::Nested<"bah">), String)
```

```xml
<foo><bah>before <b>A &amp; B</b><br/> after</bah></foo>
```

Loading sets `bah` to `before <b>A &amp; B</b><br/> after`. The outer
`<bah>` tags belong to the mapping. Saving writes those tags around the
stored fragment and writes its bytes verbatim, including markup, whitespace,
and entity references. The same
mapping with `Bytes` captures the serialized fragment directly, bypassing
the ordinary Base64 default. An empty `<bah/>`
yields an empty fragment. If the fragment contains `<q:item/>`, the writer
emits those exact bytes regardless of the destination's binding for `q`.
The application owns the namespace context for the fragment.

The application must keep raw and decoded views of the input disjoint.
For example, capturing the inner markup of `bah` and also borrowing its
`b` child's decoded text would expose the same bytes as both
`A &amp; B` and `A & B`. Such overlap is an application programming
error. The reader may assume this precondition at runtime. A compiler
diagnostic is optional where the field declarations alone prove overlap.

## Embedded JSON

To load and save a typed JSON payload as part of the outer XML operation,
declare the following hook on the payload type, with its fields available
on the selected facet:

```cpp
friend ZfXML::AsJSON ZfXML_Fmt(Payload *);
```

For a `Payload` with fields `bar` and `baz`, either element below loads
`bar` as `A&B` and `baz` as `42`. XML decoding happens before JSON
parsing. On save, JSON serialization happens before XML escaping. The
formatter follows the same opt-in convention as [URI](../../../zf/src/ZfURI.hh)
and [CLI](../../../zf/src/ZfCLI.hh).

An ordinary `String` field can carry JSON. Both XML spellings below load
the same string, `{"bar":"A&B","baz":42}`. The caller can then load that
string with `ZfJSON`. In the other direction, the caller saves the value
with `ZfJSON` and supplies the resulting string to `ZfXML`. The default
mapping writes the first spelling. Adding `XML::CDATA` writes the second.

```xml
<payload>{"bar":"A&amp;B","baz":42}</payload>
```

```xml
<payload><![CDATA[{"bar":"A&B","baz":42}]]></payload>
```

## Property precedents

These XML properties are proposed for `ZuFieldProp::XML`. The unannotated field name follows [JSON’s field ID default](../../../zf/src/ZfJSON.hh). Combining properties on a field follows [CBOR’s use of `ID` and `IntID`](../../../zf/test/ZfCBORTest.cc). [URI’s `PathIndex`](../../../zf/src/ZfURI.hh) supplies the precedent for an explicit position, and [ASN.1’s `Fmt`](../../../zf/src/ZfASN1.hh) for expressing nesting in field metadata.
