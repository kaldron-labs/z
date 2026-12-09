# Format properties declared by a UDT

**Status** Proposed implementation plan, 2026-12-09

## Mapping to support

A library defining a value type should be able to declare how that value appears
in a format. For example, a CBOR application can assign a semantic tag to
`Amount`. An enclosing invoice should then be able to use two amounts, accept the
usual tag on one and specify a different tag on the other. Today the field can
declare the tag. Selecting `AsObject` for `Amount` does not itself declare it.
Repeating the tag at every use also leaves standalone amounts and collection
items to be handled separately. [CBOR formats and tag handling](../../../zf/src/ZfCBOR.hh)

For JSON, a nullable object can have a default omission policy when used as a
member. The enclosing object owns the decision to print a comma and key. Changing
only the nested object's serializer is too late. For TOML the analogous decision
is whether a table-valued member is written inline at its key or in the table
pass. [JSON object writer](../../../zf/src/ZfJSON.hh) · [TOML table writer](../../../zf/src/ZfTOML.hh)

## Declaration and precedence

1. Add `ZfProps<...>` as an alias for the existing `ZuTypeList<...>` in
   [ZfStruct.hh](../../../zf/src/ZfStruct.hh). A UDT supplies one list by
   declaring `friend Props ZfStruct_Props(T *);`. Resolve it at compile time
   with the unqualified expression `decltype(ZfStruct_Props(ZuDeclVal<T *>()))`,
   with `ZfProps<> ZfStruct_Props(...);` visible as the fallback. The adapter's
   existing `..._Fmt(T *)` hook independently selects its representation.
   Either hook can be used on its own. One list can contain shared and
   adapter-specific properties. Each adapter consumes the families applicable
   to its value and role. [Existing JSON format lookup](../../../zf/src/ZfJSON.hh)
2. Resolve a property family in this order at each use of the value. An explicit
   use-site setting wins, followed by the type's setting, followed by the
   adapter's existing default. Explicit false overrides true. Preserve unrelated
   type defaults. Use presence-aware family lookup before applying a fallback.
   The existing value and type property lookups select the last matching family
   in a list, so assemble the type defaults first and the rendered use-site
   properties last. Normalize aliases and handle marker-only families explicitly.
   [Zu field properties](../../../zu/src/ZuStruct.hh) · [Zf field rendering](../../../zf/src/ZfStruct.hh)
3. Keep the scope of each property. A containing member owns its ID, field number,
   constructor position, mutability, keys and operation filters. A UDT default
   can describe its representation, or a supported policy such as omission
   when it occupies a named member. Its defaults do not become properties of
   its own members. For an array item or map value, use that position's explicitly
   declared properties, then the item's or value's type defaults. Keep the
   container, key, value and union discriminator roles distinct. Positional
   entries retain their positions. At the root, apply properties meaningful to
   a standalone value, with no containing member.
4. Compute effective properties where the decision is made. Apply operation
   filters before emission. Use effective omission and layout before emitting a
   field identifier, separator, count or table header. Use effective tags and
   signatures when matching input and computing output sizes, then pass the
   applicable value properties to the selected handler. Preserve the active
   facet, pointer null semantics, borrowing, and the adapter's existing rules
   for missing, explicit null, construction and update. [Shared adapter contracts](../../../docs/adapter_patterns.md)

For example, these types use their existing object mappings. A single
declaration on `Amount` supplies both JSON and CBOR defaults.

```cpp
struct Price {
  using Props = ZfProps<ZuFieldProp::JSON::Opt>;
  friend Props ZfStruct_Props(Price *);
};

struct Amount {
  using Props = ZfProps<ZuFieldProp::JSON::Opt, ZuFieldProp::CBOR::Tag<60000>>;
  friend Props ZfStruct_Props(Amount *);
};
```

In an invoice with two null `Price` pointers, an unannotated `bid` inherits
omission and an `ask` marked `JSON::Optional<false>` emits `"ask":null`.
Saving that invoice must produce the whole object `{"ask":null}`. A CBOR
field explicitly tagged 60001 overrides the type tag 60000 for that field
alone. Standalone amounts and unannotated amount items still use 60000.

## Implementation sequence

### 1. Shared declaration and dispatch

Implement the shared lookup once for XML and the existing adapters. Look up
properties on the same mapped value type used for format dispatch, including
the pointee of a pointer-backed field. Ordinary overload resolution lets a
derived type inherit a base overload or supply its own list. Use the resulting
list in parent dispatch and built-in handlers that consume effective properties.
Existing custom handlers taking only object and facet retain their calling convention.

Add compile-time cases for neither hook, each hook alone, and both together.
Include a custom format handler, a derived overload, two adapter namespaces
in one list, and two fields overriding different families on the same type.

### 2. JSON and CBOR through the public entry points

- **JSON.** Resolve omission in the enclosing object's field writer before it
  emits the key. Exercise the `Price` example, then a present value through a
  custom facet, constructor, load, update, and filtered save. Check the first,
  middle and last optional field to catch stray separators. Exercise an array
  representation with explicit item formatting to verify that an unrelated
  property of its enclosing field does not change item formatting. Extend
  [ZfStructTest](../../../zf/test/ZfStructTest.cc).
- **CBOR.** Resolve the same semantic tag at the root, nested object, and typed
  collection value. Coordinate the outer writer and child so exactly one tag is
  emitted. Use hand-authored input and check the encoded tag bytes
  `d9 ea 60` and `d9 ea 61` preceding the mapped object. Exercise the existing
  reader's tag handling with both declarations, including its existing behavior
  for mismatches. Verify map lengths when members are omitted. Extend
  [ZfCBORTest](../../../zf/test/ZfCBORTest.cc).

### 3. Configuration formats and file I/O

| Adapter | Change and acceptance |
| --- | --- |
| [TOML](../../../zf/src/ZfTOML.hh) | Give an `Endpoint` object an inline-table default. Resolve it in the parent before choosing the table pass. Let a field request normal table layout where the TOML context permits it. Introduce a boolean family such as `InlineTable<bool>` and retain the existing `Inline` spelling for true. In an already-inline parent, continue to obey TOML's layout constraints. Check an inline `primary = { ... }` and a sibling `[backup]` table in the saved document and load both. |
| [YAML](../../../zf/src/ZfYAML.hh) | Let an `AsString` UDT declare `YAML::DoubleQuoted` and one field override it with `YAML::SingleQuoted`. Apply the effective style at the writer that emits the scalar. Check both spellings and load the same scalar value from each. |
| [Cf](../../../zf/src/ZfCf.hh) | Resolve an eligible UDT member's optional setting before writing the field. Cover an inherited optional member and an explicit override using Cf's existing representation for the destination type. Preserve the shared tree loader's presence and update behavior. |

Use the existing in-memory [configuration](../../../zf/test/ZfConfigTest.cc),
[YAML](../../../zf/test/ZfYAMLTest.cc) and [Cf](../../../zf/test/ZfCfTest.cc)
tests for property selection and exact output. Exercise saved configuration files
through [ZvTOMLTest](../../../zv/test/ZvTOMLTest.cc),
[ZvYAMLTest](../../../zv/test/ZvYAMLTest.cc) and
[ZvCfTest](../../../zv/test/ZvCfTest.cc). Save the containing object in the
suite's temporary directory, read back its bytes to check the inherited and
overridden forms, then load the file through the existing public file entry
point. Use the existing [Zv test registration](../../../zv/test/CMakeLists.txt).

### 4. Binary tags, signatures and container elements

- **ASN.1.** Resolve the outer tag and type (for example a SET) consistently for
  standalone, member and array-element UDTs. Check the parent's tag/length match,
  both save passes, and the child load dispatch. The nested loader and array
  element paths need particular attention where a handler is selected without
  the value's properties or with the container's properties. Use a hand-encoded
  tagged value and an explicitly retagged sibling. Assert identifier and length
  bytes, load both values, and exercise an array of the tagged UDT. Extend
  [ZfASN1Test](../../../zf/test/ZfASN1Test.cc). [ASN.1 handlers](../../../zf/src/ZfASN1.hh)
- **D-Bus.** Reuse the handler's property parameter. An array UDT with string
  elements can declare the element wire type as object path. Check signature
  `ao` for that type and `as` for a field explicitly selecting string elements.
  Verify signature generation, marshalling and loading agree for each, including
  when the array is a struct member. Extend [ZfDBUSTest](../../../zf/test/ZfDBUSTest.cc).
  [D-Bus array and signature handlers](../../../zf/src/ZfDBUS.hh)

### 5. Other adapters and compatibility

| Adapter | Scope and check |
| --- | --- |
| [URI](../../../zf/src/ZfURI.hh) and [CLI](../../../zf/src/ZfCLI.hh) | Preserve the parameter or option's declared name, CLI arity, and the enclosing facet. Exercise a nested value through the existing supported representation, including typed JSON where available. Consume type defaults only at positions where the adapter already interprets that property. Run [URI](../../../zf/test/ZfURITest.cc) and [CLI](../../../zf/test/ZfCLITest.cc) tests. |
| [FIX](../../../zfix/src/ZfixFmt.hh) | Preserve field tags, group count tags and length/data associations on the containing schema. Check existing scalar and multiple-value format selection with the independent property lookup. Apply a supported representation default where both parent and child can honor it. Verify the existing unannotated wire messages, group counts and lengths in the [codec](../../../zfix/test/ZfixCodecTest.cc) and [group](../../../zfix/test/ZfixGroupTest.cc) suites. |
| [CSV](../../../zf/src/ZfCSV.hh) | Preserve the UDT cell's existing string conversion and column position. Verify an empty cell between two populated cells through [ZfCSVTest](../../../zf/test/ZfCSVTest.cc). A column's presence belongs to the row schema. |
| [FlatBuffers](../../../zfb/src/Zfb.hh) and [Protobuf](../../../zpb/src/Zpb.hh) | Reuse the existing table/message and map declarations where they already express the mapping. Preserve member slots, field numbers, and reflection metadata. Check existing nested, map and reflection examples in the [FlatBuffers](../../../zfb/test) and [Protobuf](../../../zpb/test) suites. Extend a declaration only for a demonstrated value-level mapping that those mechanisms cannot express. |

## Completion

Document the supported type defaults per adapter, the legal roles for each, and
one field override in the [adapter conventions](../../../docs/adapter_patterns.md).
The [XML specification](../008_xml/spec.md#properties-of-a-udt-used-as-a-field)
uses the same ADL property declaration alongside its named XML formats.

For each changed adapter, compare a mapping without a property hook against its
existing expectations. Test a standalone value, sibling members of the same
type, and a collection position wherever the property has meaning. Check input
against independently written wire or fixture data and output against expected
bytes or layout before reloading. Run the focused binaries, then
`make -C zf test`, `make -C zv test` and the affected protocol module suites
from the configured build directory. Rebuild dependents and run `make test` and
the source verifier before handoff. [Build workflow](../../../docs/build.md) · [Test workflow](../../../docs/testing.md)
