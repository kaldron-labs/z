# ZfXML initial zoom-out review

Stage 5 reviewed the full [feature specification](spec.md). Two independent reviewers read the specification, the five repository references, and a schema example. Their findings are combined below. Both reviewers identified the fragment namespace issue independently.

## Major findings

1. **Give root and union tags a namespace identity.** The architecture reviewer found that [Type formats](spec.md#type-formats) selects union alternatives by namespace URI and local name, but only illustrates a local name on `AsTag`. Case 13 leaves qualification syntax open for fields. The synthetic fixture exercises this at the root and on alternatives. Its `messageSchema` and `message` are qualified, `field` is unqualified, and `fmt:format` is a qualified attribute. Specify how to declare each expanded name and show that changing the prefix while retaining the URI loads the same type.

2. **Define who supplies inherited bindings for a captured fragment.** Both reviewers flagged [Nested markup](spec.md#nested-markup). Capturing `<q:item/>` as the contents of `bah` preserves its spelling. If an ancestor declared `q`, those bytes alone cannot identify its URI. For the existing string and byte mappings, specify who supplies the original bindings at save time and how missing or conflicting bindings are handled. The inventive reviewer also identified a portable alternative: retain the bindings alongside the fragment and emit them where needed. That requires extra storage and conflict handling. Caller-supplied bindings instead constrain where the plain fragment can be moved.

3. **Show one load and establish data lifetimes.** The architecture reviewer found that [Mapping a struct](spec.md#mapping-a-struct) only demonstrates saving, although `Foo::bar` is a `const char *`. Show the public load operation, identify who owns the input or parse storage, and state when a caller must copy borrowed text or nested bytes. The [TOML union](../../../zf/src/ZfTOML.hh) demonstrates why a reader needs to know whether a result depends on a retained parse tree.

4. **Preserve whitespace that XML parsers normalize.** The inventive reviewer found a round-trip gap in [XML field formatting](spec.md#xml-field-formatting) and [Byte fields](spec.md#byte-fields). A carriage return loaded from `&#xD;` reloads as a line feed if written literally inside CDATA. An attribute tab loaded from `&#x9;` reloads as a space if emitted literally. Specify character references where normalization would change the value, leaving and re-entering CDATA as needed. This adds output segments in the affected cases. Both examples were independently checked with an XML parser.

## Minor findings

- **Identify existing conversions.** The architecture reviewer found precedents for reusing JSON property types in [ZfTOML](../../../zf/src/ZfTOML.hh), the five byte modes in [ZtBytesFmt](../../../zt/src/ZtBytesFmt.hh), and scalar conversion in [ZfTreeLoad](../../../zf/src/ZfTreeLoad.hh). Clarify which selectors and conversions can be reused while preserving XML's text and markup behavior.
- **Anchor case 16 to reproducible evidence.** The architecture reviewer recommends identifying the illustrative three-child sequence and testing against a local schema with ordered declarations. The synthetic fixture includes messages containing fields, groups, and data. [Synthetic schema](../../../zv/test/schema-fixture.xml)

The downloaded snapshot has schema ID 1, version 0, and SHA-256 `6ea328467e144311b1f1efff38e9fe613829997f041dd02a3b7077885d10a1f7`.
