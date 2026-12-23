# Zf: Structured metadata and format adapters

`zf` supplies field metadata, serialization, command-line binding, and
configuration parsing. Include the installed headers as `<zof/ZfJSON.hh>`
(and similarly for other components) and link with `libZf` and its framework
dependencies. The library is not header-only.

The [format adapter conventions](../docs/adapter_patterns.md) describe field
dispatch, missing and null values, and ownership of loaded data across adapters.

**JSON and URI are intended for latency-sensitive use cases.** They use
compile-time field dispatch and formatting, decode into mutable input in place,
and support borrowed values to avoid unnecessary copies. FlatBuffers has the
same latency-sensitive intent; its implementation and usage are documented in
[Zfb's README](../zfb/README.md#flatbuffers).

## ZfStruct and its format bindings

### ZfStruct: describe the object first

[ZfStruct.hh](src/ZfStruct.hh) extends `ZuStruct` with field type codes,
defaults, bounds, formatting and [runtime reflection](../docs/framework.md#reflection).
The `ZfStruct` macro describes the fields of an existing C++ type.

```cpp
#include <zof/ZfStruct.hh>

struct Config {
  unsigned value = 4;
  ZtString<ZtStringHeapID<"Config.Role">> role{"server"};
};

ZfStruct(, Config,
  (value, (Mutable, (Range<0U, 8U>)), UInt32),
  (role,  (Mutable),                String));
```

The first macro argument is an export annotation, empty for local types.
Each field is `(accessor, properties, typecode)`; retain the properties position
even when empty. Typecodes include `String`, `Bytes`, `Bool`, sized integers,
`Float`, `Fixed`, `Decimal`, `Time`, `DateTime`, `UDT`, and vector variants.
Accessors can bind members, methods, or lambdas. A `Skip` accessor declares
metadata without requiring a corresponding C++ member.

Common properties include `Ctor<N>` for constructor arguments, `Mutable` for
updates, `Keys<N>` for keys, `Deflt<V>` for a canonical default, `Required`,
`Range<Min, Max>`, and enum/flags maps. Constructor-bound fields are passed in
`Ctor` order; other writable fields are initialized through their accessors.
`load()` and `update()` have different field filters: updates select mutable
fields and primary-key fields, so mark fields deliberately rather than assuming
every field will be overwritten.

A facet is a compile-time view of the fields. `ZfStruct` always defines the
`Core` facet; `(Config, JSON, TOML)` also exposes those format facets. To select,
reorder, rename, or add format properties to a subset, include that format's
header and render a facet explicitly:

```cpp
#include <zof/ZfJSON.hh>

ZfStructRender(, Config, JSON,
  value,
  (role, (Name<"mode">)));
```

Canonical format APIs default to their named facet, such as `ZuFacet::JSON`.
Pass `ZuFacet::Core` explicitly when using the original field list. Define
custom facets with `ZuStructFacet(Name)` and pass `ZuFacet::Name` to the codec.
`ZfStructImpl(Type[, Facet])` supplies the out-of-line field matcher for
`ZfVFieldMatcher`.

Compile-time reflection uses `ZfField(Type, field)` and `ZuFields<Type, Facet>`.
For runtime reflection, `ZfVFields<Type>()` returns a `ZfVFieldSpan` of
field descriptor pointers. `ZfVKeyFields<Type>()` returns a `ZfVKeyFieldSpan`
with one field span per key. Both views borrow their storage. Field access
uses type codes and function pointers.

Two reflection operations obtain writable storage through a getter.
Both require a writable object and access to the actual field.

* For a writable scalar UDT, apply `const_cast<void *>` to the nested
  record pointer returned by `field->get.get<ZfFieldTC::UDT>(o, i)`. Updating
  the record in place preserves omitted fields. A by-value getter
  exposes a thread-local copy and cannot serve this purpose.
* For a vector marked `Mutable`, the getter can cast away const on the
  stored array to bind the returned `ZuVArray`'s `setFn`. Writing index
  `i` assigns an existing element, calls `push` at the current length,
  or grows the array to `i + 1` before assigning beyond the end. Gaps
  follow the backing array's initialization rules. Each gap in a runtime
  UDT vector contains a separate default tuple. The writing view
  tracks the new length.

Use the whole-field setter to replace a record or to replace or clear a
vector. Const objects, read-only fields and constants never supply
mutation targets.

For contiguous native columns and tables, see [Zdf](../zdf/README.md).

### Inheriting reflected fields

Include [ZfDerive.hh](src/ZfDerive.hh) to extend the Core fields of a
reflected base. Declare only the new fields on the derived type.

```cpp
#include <zof/ZfDerive.hh>

struct A { int foo; };
struct B : public A { int bar; };
ZfStruct(, A, (foo,, Int32));
ZfDerive(, B, A, (bar,, Int32));
```

For multiple inheritance, list the bases in reflection order. In this
independent example, Core contains `foo`, `bar`, then `bah`.

```cpp
#include <zof/ZfDerive.hh>

struct A { int foo; };
struct B { int bar; };
ZfStruct(, A, (foo,, Int32));
ZfStruct(, B, (bar,, Int32));
struct C : public A, public B { int bah; };
ZfDerive(, C, (A, B), (bah,, Int32));

ZuStructFacet(Wire);
ZfStructRender(, C, Wire, bar, foo);
ZfStructImpl(C);
ZfStructImpl(C, Wire);
```

Each base must be distinct, public and unambiguous, with its own
`ZfStruct` or `ZfDerive` declaration. Local fields are optional. The
inherited accessors convert the object to the listed base, so a runtime
write to `bar` reaches the same member as `ZfField(C, bar)::set(c, 7)`.
Properties retain their original key IDs and constructor positions.
A constructor used for loading must accept the combined arguments.

Use `(C, JSON)` in place of `C` in the declaration to expose the full list
to JSON. An unregistered facet on a `ZfDerive` type is empty even when a
base registers it. Define each registered matcher once with `ZfStructImpl`
in the object's namespace, usually in a source file.

### Composing a facet

`ZfStructRenderWith` takes a list of fields already bound to the object.
With no trailing IDs it registers exactly that list. Otherwise it appends
the selected Core fields in order. Only those selections receive added
properties. For example, continuing with the multiple inheritance case,

```cpp
ZuStructFacet(Short);
ZuStructFacet(Detail);
using Prefix = ZuTypeList<ZfField(C, bar)>;
ZfStructRenderWith(, C, Short, Prefix);
ZfStructRenderWith(, C, Detail, Prefix, (bah, Hidden), foo);
ZfStructImpl(C, Short);
ZfStructImpl(C, Detail);
```

Parenthesize list expressions containing commas. Both `ZfDerive` and
`ZfStructRenderWith` reject repeated IDs anywhere in the combined list,
including skipped fields. Neither facet changes Core.

**Migration.** Replace generated names and private render helpers with
`ZuFields<C, ZuFacet::Core>`, `ZfField(C, bar)`, `ZfField(C_Wire, bar)`
and the public render macros. Use `ns::ZfField(C, bar)` for qualified
lookup. Field lookup includes skipped metadata. `ZfFieldIndex(C, bar)`
returns a `ZuUnsigned<1>` constant for the active position in the default
facet, while the Wire matcher returns zero. Code that deduced a
`ZuTypeIndex` wrapper must account for this change. Missing names and
skipped active indices fail at compile time. Unknown runtime names yield
a negative match. Rebuild consumers together.

### Tuple schemas and vector ownership

Tuple vector getters can compute elements on demand. For nullable Boolean
vectors use `BoolVec` with byte storage. A byte of 255 denotes null, 0
denotes false, and 1 through 254 denote true. Scanning normalizes true to
1. Use `UInt8Vec` to preserve numeric bytes.

`ZfSchema<Config>::instance()` exposes the schema of `Config` at runtime.
Its `alloc()` default-constructs a `Config`.
Include [ZfTuple.hh](src/ZfTuple.hh) and use `ZfTuple<Config>` to store a
writable value for every active field, including read-only and computed fields.
For `using Tuple = ZfTuple<Config, Facet>`, `ZfSchema<Tuple>::instance()`
uses the selected facet. The tuple's keys use that facet too.

`ZfSchema<Config, Facet>` passes `Facet` to nested records and vector
elements when printing and scanning. Declare or render the same facet on
each nested type to select its fields. For typed printing, use
`ZfStructPrint::print<AppFmt, Facet>(out, config)`.

If the field list itself is determined at runtime, use
`ZfFactory` to add types and fields, then call `finish()` before `alloc()`.

Use `ZfMkFactory<Config, Facet>()` to start with the writable fields of
`ZfTuple<Config, Facet>` in facet order. The facet defaults to `ZuFacet::Core`.
A bare `ZfVFieldSpan` loses the object type and cannot seed a factory.
The factory owns its metadata, accepts more fields until `finish()` and
creates `ZfVTuple` rows. To allocate native records, use the original schema.

```cpp
auto result = ZfMkFactory<Config>();
if (result.type()) return ZuMv(result.p<1>());
auto &factory = result.p<0>();
factory.addField(factory.addType(ZfFieldTC::String), "source");
factory.finish();
auto row = ZfLocal(&factory);
```

Nested schemas must form a directed acyclic graph. For a reflected record
or vector element, `field->type->info.udt->schema` points to its schema
for the selected facet. Unreflected types have a null schema pointer.
`ZfMkFactory` shares one nested factory per source schema. It returns
`ZuUnion<ZfFactory, ZeException>`. Missing schemas, cycles and invalid
fields produce the error alternative. Keep the result alive while borrowing
the factory from it.
A factory can move while being built. Keep its address stable once a tuple
or another schema borrows it.

Register enum maps, flags maps and finished nested schemas with
`addEnum(map)`, `addFlags(map)` and `addUDT(nestedSchema)`. Each call returns
a stable metadata pointer without creating a field type. Pass that pointer
in the appropriate `ZfVFieldType::Info` member to
`addType(code, props, info)`. Register once to reuse metadata across scalar
and vector types. For enum and flags maps, supply the matching property on
an integer scalar or vector element type. Missing required metadata and
conflicting properties abort in all build modes, including conflicts
introduced when adding a field. Use type and field pointers immediately
while building, and publish their views after `finish()`.

`ZfVSchema` exposes field and key views, lookup and object operations.
Compiled schemas borrow static descriptors and leave `data` null. Dynamic
schemas hold a `ZmRef<ZfSchemaData>` in `data`. It owns the descriptors,
maps, nested schemas and indexes behind the views. Copying a metadata
view shares that owner. A factory adds tuple allocation and field offsets.

Use `assign()` for an independent copy of a dynamic graph. A plain
`ZfVSchema` borrows the static views of a compiled source. A factory keeps
its allocator and creates writable tuple fields even for getter-only native
accessors. Compiled schemas reject replacement.

Schema operations return `ZfSchemaResult`, a `ZuUnion<void, ZeException>`.
Alternative 0 means success and alternative 1 carries the error. The examples
propagate errors to a caller returning `ZfSchemaResult`. Failed assignments
and loads leave the destination unchanged. Release all rows before replacing
a factory.

```cpp
const ZfVSchema &native = *ZfSchema<Config>::instance();
ZfFactory factory;
if (auto result = factory.assign(native); result.type()) return result;
ZfVSchema metadata;
if (auto result = metadata.assign(factory); result.type()) return result;
```

For native text, `scanSchema()` checks the complete input, resolves the
graph and installs the result in one operation.

```cpp
ZtString<ZtStringHeapID<"App.Schema">> text;
if (auto result = factory.printSchema(text); result.type()) return result;
ZfFactory restored{MyHeap::alloc, MyHeap::free};
if (auto result = restored.scanSchema(text); result.type()) return result;
```

For adapters, call `saveSchema()` once to collect a portable snapshot.
The live descriptors in `data` contain pointers. The snapshot uses indexes
and reflects `enums`, `flags`, `udts`, `types`, `fields` and `finished`.
Each field must supply its type index explicitly, including index zero.

Decode into a fresh `ZfSchemaData`. After checking the adapter result, pass
ownership to `loadSchema()`. It resolves nested definitions, checks indexes,
restores constants and publishes the views. An unfinished factory accepts
more fields. A finished factory is ready to allocate tuples.

```cpp
ZmRef<ZfSchemaData> snapshot;
if (auto result = factory.saveSchema(snapshot); result.type()) return result;
ZtString<ZtStringHeapID<"App.JSON">> json;
ZfJSON::save<>(json, *snapshot);
auto parsed = ZfJSON::scan(json);
auto &doc = parsed.p<1>();
if (!doc || parsed.p<0>() != json.length() ||
    doc->data<ZfJSON::AnyNode::Array>().length() != 1)
  return ZeEXCEPT(Error, "App", "invalid JSON");
auto handler = ZfJSON::handler<ZfSchemaData>((*doc)[0]);
if (!handler.valid) return ZeEXCEPT(Error, "App", "invalid JSON object");
ZmRef<ZfSchemaData> decoded = new ZfSchemaData{};
handler.load(*decoded);
if (auto result = factory.loadSchema(ZuMv(decoded)); result.type()) return result;
```

For YAML, use `ZfYAML::save<ZuFacet::JSON>(text, *snapshot)` and
`ZfYAML::handler<ZfSchemaData, ZuFacet::JSON>(node)` with the same
snapshot and load sequence. Fields without a precision omit `ndp`.

`ZfSchemaData::UDT`, `Enum`, `Flags`, `Type` and `Field` derive from the
corresponding runtime descriptors. `ZfStruct` describes their persistent
fields. Each entry in `udts` carries its own ID and scan settings. The
first reference to a child includes its `definition`. The `schema` field
within a UDT entry is the child's numeric index. Completed definitions
receive consecutive indexes starting at zero. Later references use the
same index, even when their IDs differ.
Enum and flags maps use `UDTVec` entries
with a name and an ordinal. A flag ordinal is its bit position. The
factory owns the restored maps, nested schemas, field names, explicit
defaults and range bounds. Validation rebuilds the ID index, layout and
field pointer views.

Factory conversion and persistence retain field precision (`ndp`), series
properties and per-field formatting. A field with default settings omits
`fmt`. A custom `fmt` records only the settings that differ from their
defaults, including number formatting and quoting, the flags delimiter,
time format and units, and byte encoding. Default number and time settings
use the format passed to `print` or `scan`, even when explicitly specified.
Schemas saved without `fmt` load with defaults.

Both schema forms expose `ZfVSchema`. Each tuple borrows its schema.
A factory borrows any nested schema registered manually with `addUDT`.
Keep each schema alive for as long as anything borrows it. Release an
allocated runtime tuple through `schema.free()` or let its
`ZuPtr<ZfVTuple>` release it. A tuple destroys inline records in place
and releases owned vector elements through their allocating schema.

Copy and move assignment through `ZfVTuple` require both objects to
have the same schema. Use `tuple.copy()` or `tuple.move()` to obtain a new
owning tuple with storage sized by its schema. Runtime copies own
independent values. Moves transfer owned values and leave the source
valid with the same schema. Concrete `ZfTuple<T>` supports ordinary C++
construction and assignment on the stack and heap.

`schema->copy(src)` and `schema->move(src)` allocate and construct a
complete object. Release that object with `schema->free(p)`.
The two-argument overloads construct in uninitialized, correctly aligned
storage supplied by the caller. They leave that storage uninitialized if
construction throws.

The `ZfLocal` macros default-, copy-, and move-construct objects in the
caller's stack storage when sufficient stack space is available. They
fall back to the schema's heap. Use a stable schema expression. The owner
releases the object on scope exit. With a concrete `ZfSchema<T> *` or
`ZfFactory *`, the owner supports `*`, `->`, and implicit pointer
conversion. With a `ZfVSchema *`, the object type is erased and the
owner provides a `void *` view.
`ptr()` returns the pointer explicitly. Keep the owner in the scope that
invokes the macro.

```cpp
auto value = ZfLocal(schema);
auto copy = ZfLocalCp(schema, value);
auto moved = ZfLocalMv(schema, copy);
```

For a `ZfVTuple *tuple`, `ZfLocalTupleCp(tuple)` and `ZfLocalTupleMv(tuple)`
use `tuple->schema` and provide the same `void *` view. Use a stable pointer
expression because the macros evaluate it more than once. Copy also
accepts a `const ZfVTuple *`.

| Row | Scalar UDT | UDTVec |
| --- | --- | --- |
| Native object or typed tuple | C++ field value | Contiguous C++ elements |
| Runtime tuple | Inline nested tuple | Array of owners, each holding a separately allocated tuple |

All three row forms expose a `UDTVec` as `ZuVArray<const void *>`.
The view borrows existing element addresses without copying or allocating.
Use the field's UDT metadata to interpret those addresses. After indexed
growth, obtain fresh element addresses and reacquire any other views.
Reacquire every view after replacing the vector.

A whole-vector setter copies all input values before replacing the
field. Supply pointers to the declared C++ element type or to non-null
runtime tuples belonging to the registered nested schema. The destination
owns independent copies, even when the input view comes from the
destination itself. Pass an empty view to clear the field.

```cpp
// field describes a writable UDTVec at fieldIndex.
field->set.set<ZfFieldTC::UDTVec>(row, fieldIndex, inputView);
field->set.set<ZfFieldTC::UDTVec>(row, fieldIndex, {});
```

### Printing and scanning records

Use the same format for `schema.print(out, &src, fmt)` and
`schema.scan(&dst, text, fmt)`. Pass a compile-time format object such as
`AppFmt{}` or a runtime format such as a configured `ZtVFmt`. For direct
typed printing, use `ZfStructPrint::print<AppFmt>(out, src)`.
The selected tokens apply to the outer record, nested scalar UDTs
and UDT vector elements. [Record and vector delimiters](../zt/README.md#record-and-vector-delimiters)

The scanner reads the schema printer's field syntax. It applies recognized
writable fields in input order and preserves omitted fields. An in-place
update like `{point:{a:7}}` changes only `a` within `point`.
A successful scan returns an `int` byte count that includes leading
whitespace and the complete outer close. The following bytes remain available
for the next scan. The limit is `INT_MAX` bytes per record and 128
simultaneously open record or vector scopes, including the outer record.
Missing or mismatched scope delimiters, excess depth and a record exceeding
the byte limit return a negative result before field writes.

Scanning a `UDTVec` field requires `Mutable`. Scanning a mutable vector
updates its completed elements starting at index zero. Scanning `[1,2]`
into `[2,3,4]` yields `[1,2,4]`.
Scanning `[]`, input without an opener, or a vector whose element has no
scanner leaves the field untouched. If standalone input ends early, the
completed prefix can still update the vector. A mismatched close or excess
depth prevents every write. Use the whole-vector setter to replace,
shrink or clear the field.

Format-wide tuning follows the facet through nested values. Declare a facet
and bind its configuration at global scope; the macro places the hook in the
facet's namespace so argument-dependent lookup selects it:

```cpp
ZuStructFacet(Wire);
ZfASN1Config(Wire, (
  ZfASN1_StashSize<16, ZfASN1_OIDSize<8, ZfASN1_VecSize<4>>>));
```

Render or reflect the object's fields onto `ZuFacet::Wire`, then pass that
facet to the format API. `Format::Config<Facet>` resolves the configuration.
The defaults and overrides are:

| Format | Configuration macro | Overrides (defaults) |
| --- | --- | --- |
| ASN.1 | `ZfASN1Config` | `ZfASN1_StashSize` (32), `ZfASN1_OIDSize` (16), `ZfASN1_VecSize` (8) |
| CBOR | `ZfCBORConfig` | `ZfCBOR_VecSize` (8) |
| CSV / ZiCSV | `ZfCSVConfig` | `ZfCSV_MaxRowLen` (4096) |
| TOML | `ZfTOMLConfig` | `ZfTOML_ScalarScratchSize` (128), `ZfTOML_PathScratchSize` (128) |

Each override takes its capacity followed by an optional nested configuration.
ASN.1, CBOR, and TOML capacities tune inline scratch storage and permit heap
fallback. CSV's maximum row length is a hard bound: overflow retains the
existing writer failure and reader error behavior. `ZiCSV` shares the CSV
facet configuration for file readers and writers. ASN.1 `save`, CSV `write`,
and ZiCSV file APIs no longer take positional capacity template arguments.

The following formats build on this metadata. Where supported, handlers offer
`ctor()` to construct a value, `alloc()` to allocate one, `load(existing)` to
load writable fields, and `update(existing)` to apply the update filter.
`saveUpd()` and `saveDel()` select update and deletion fields for output.
Check each codec's parse/handler result before accessing data; their error
contracts differ.

### Standard construction, load, and update contract

`ZfStruct` adapters use the shared `ZfFieldFilter` rules, as implemented by
`ZfJSON`, `ZfURI`, and `Zfb`. Apply these rules to the active fields of the
selected facet:

| Operation | Field selection and action |
| --- | --- |
| `ctor()`, `alloc()`, `new_()` | Pass `Ctor<I>` fields to the constructor in index order, then initialize `Init` fields through their setters. `Init` means writable fields without `Ctor<I>`. |
| `load(o)` | Set `Load` fields: all writable fields, including writable `Ctor<I>` fields. Do not rerun the constructor. |
| `update(o)` | Select `Upd` fields: fields marked `Mutable` and primary-key fields (`Keys<0>`). Getter-only fields cannot be written. Do not rerun the constructor. |

`Ctor<I>` selects a construction argument; it does not itself make a field
read-only or mutable. Getter-only accessors (`Rd`, `RdFn`, and their alias or
lambda forms) can supply constructor arguments, but subsequent `load()` or
`update()` calls cannot change those fields. An adapter must not reconstruct
an existing object merely to bypass that restriction. Conversely, a writable
constructor field participates in `load()` and participates in `update()` if
it is mutable or a primary-key field.

Every field to be materialized must either be supplied through `Ctor<I>` or
have a writable accessor for initial loading. Getter-only fields without a
constructor binding are output-only; loading does not write them. Fields
which are writable but neither mutable nor primary keys can be initially
loaded and explicitly reloaded, but ordinary updates leave them alone.

Constructing a nested value or a newly selected union alternative invokes its
constructor and initializes its remaining fields. Loading an existing object
uses setters for the selected fields; constructor-only values stay unchanged.
Replacing a writable containing field with a newly constructed value is a
separate operation from loading the existing nested object.

These rules define field selection and construction, not a universal policy
for missing input. Preserve each format's presence, default, `Reset`, and
container semantics. In particular, do not infer that every field is updated
merely because it is present in an update payload.

### JSON and URI

#### JSON

[ZfJSON.hh](src/ZfJSON.hh) provides structured JSON load/save with compile-time
field matching. For the `Config` and JSON facet above:

```cpp
using ConfigText = ZtString<ZtStringHeapID<"Config.JSON">>;
ConfigText input{"{\"value\":8,\"mode\":\"client\"}"};
auto parsed = ZfJSON::scan(input.span());
if (parsed.p<0>() >= 0) {
  auto h = ZfJSON::handler<Config>(parsed.p<1>().ptr());
  if (h.valid) {
    Config config;
    h.load(config);
    ConfigText output;
    ZfJSON::save(output, config);
  }
}
```

`scan()` returns a consumed offset and a parse tree; a negative offset indicates
failure. Check the consumed length if your application requires exactly one
document. The parser accepts unquoted keys. String unquoting and byte decoding
mutate input; use writable storage and keep it alive while the parse tree or
loaded borrowed spans refer to it. The tree owns nodes, not the underlying
input text. Owning destination strings/arrays can copy values when independent
lifetimes are needed.

Use core `Name<"...">` to override a field's serialized name in a facet.
`ZfVField::name` exposes it at runtime and defaults to the reflected `id`.
The descriptor exposes the resolved formatting properties through `fmt`.
Fields with the same format settings can share one format descriptor.
Reflection print and scan use the field's bytes, number and time settings
for scalar values and vector elements. Select record and vector tokens, flags
delimiters, spacing and key quoting through `ZtFmt` or `ZtVFmt`.

`Opt` is shorthand for `Optional<true>`. Native printing, JSON, Cf, TOML
and YAML omit an optional field when its value equals the field default.
For example, `(port, (Opt, Deflt<8000>), Int32)` omits 8000 and emits 0.
Without `Deflt`, the field type supplies the default. At runtime, test
`field->props & ZfVFieldProp::Optional()` for the resolved setting.
An omitted field leaves its destination unchanged on `ZfVSchema::scan`.

For JSON, use `Opt`, byte encodings (`Base64`, `Base64URL`, `Base32`, `Hex`,
`Raw`), and number/time formatting properties to control fields. UDTs with
fields default to object formatting; other UDTs default to strings. ADL
`ZfJSON_Fmt(T *)` selects `AsArray<typecode>`, `AsMap<typecode>`, `AsString`,
or a custom handler. `ZfJSON::Union<Ts...>` supports discriminated values.

The latency design avoids repeated runtime schema discovery and unnecessary
string copies. `scan()` still allocates parse-tree nodes; it is not an
allocation-free parser. Save directly to the intended output stream/buffer
when an intermediate string would add copying.

#### URI

[ZfURI.hh](src/ZfURI.hh) binds typed fields to URI paths, query strings, and
form bodies. Use `URI::PathIndex<N>` for path positions and `URI::ID<"name">`
for query names. Render the `URI` facet, then call `ZfURI::save(out, object)`
for the combined representation, `savePath()` for path fields, or `saveBody()`
for an encoded query/form body.

For general input, call `ZfURI::scan(mutableSpan)` and pass the returned tree
to `ZfURI::handler<Type>(node)`. Check the consumed offset and handler validity
as for JSON. URI decoding is also in place; borrowed fields require the input
buffer to remain alive. `ZfURIConfig` controls array/object flattening,
delimiters, quoting, and boolean conventions. ADL `ZfURI_Fmt(T *)` can select
`AsObject`, `AsArray`, `AsString`, or `AsJSON` for embedded JSON values.

For latency-sensitive routing, `ZfURI::loadPath(object, mutableSpan)` loads
typed path fields directly without constructing a parse tree and returns
success as `bool`. Supply only the path, excluding any `?query` suffix.
`loadPathPrefix()` loads leading typed fields and returns the remaining path
beginning with `/`; a null span means failure. These direct paths retain the
same writable-buffer and borrowed-value lifetime requirements.

See [ZfURITest.cc](test/ZfURITest.cc) for path, query, and embedded JSON examples.

### CBOR

[ZfCBOR.hh](src/ZfCBOR.hh) provides binary structural load/save. Render a
`CBOR` facet and use `ZfCBOR::save(out, object)`. Validate input with
`ZfCBOR::scan(bytes)` (a `Result` convertible to `bool`), then use
`ZfCBOR::handler<Type>(bytes)` to construct or load the object.

Object fields normally use text keys; `CBOR::ID<"1">` with `CBOR::IntID`
selects an integer key. Properties also support tags and simple values.
ADL `ZfCBOR_Fmt(T *)` selects object, array, map, or string representations.
Input is borrowed binary storage; retain it for borrowed strings/bytes and
views. See [ZfCBORTest.cc](test/ZfCBORTest.cc) for integer keys, tags, vectors,
and round trips.

### ASN.1

[ZfASN1.hh](src/ZfASN1.hh) maps fields to ASN.1 binary encodings. Use
`ASN1::Type<...>` and `ASN1::Fmt<...>` properties with the utilities in
`ZfASN1::Encoding` to specify types, tag classes, tags, and constructed forms.
The facet determines the wire mapping:

```cpp
ZfASN1::save<ZuFacet::Wire>(out, object);
auto h = ZfASN1::handler<Type, ZuFacet::Wire>(input);
auto copy = h.ctor();
```

Here `Wire`, `Type`, `out`, and `input` stand for the application's declared
facet, object type, output buffer, and encoded input. Preserve encoded storage
for any borrowed results. [ZfASN1Test.cc](test/ZfASN1Test.cc) demonstrates
tagging, OIDs, timestamps, vectors, construction, and allocation.

### CSV

[ZfCSV.hh](src/ZfCSV.hh) supplies a streaming row API with metadata-bound
columns. `ZfCSV::Writer<Type, Facet>` writes headers with `saveHdr(out)` and
rows with `save(out, object)`; its column list selects and orders output.
`CSV::ID<"column">` changes a column name, and CSV byte properties select
binary-text encodings.

`Time` and `DateTime` fields use the standard CSV date format by default.
Select a different format per field with a property from `ZuFieldProp::CSV`.
The same property applies to each element of a time or date vector.

```cpp
ZfStruct(, (Sample, CSV),
  (event,  (Ctor<0>, CSV::ISO),               Time),
  (source, (Ctor<1>, CSV::FIX<6>),            DateTime),
  (recv,   (Ctor<2>, CSV::Unix<ZfCSV::NSec>), Time));
```

`CSV::ISO` uses the ISO scanner and printer. `CSV::FIX<NDP>` uses FIX
timestamps with the precision of `ZuDateTimeFmt::FIX<NDP>`.
`CSV::Unix<Unit, NDP>` counts units from the Unix epoch. Units are
`ZfCSV::Sec`, `ZfCSV::MSec`, `ZfCSV::USec` and `ZfCSV::NSec`.
The reader accepts up to 9, 6, 3 or 0 fractional digits respectively.
The writer truncates toward zero to `NDP` fractional digits, defaulting to
integer output. For example, `(CSV::Unix<ZfCSV::MSec, 6>)` preserves
nanoseconds. The parentheses protect the comma in the field macro.

For a custom format, supply `CSV::TimeFmt<Policy>` with static
`save(out, value)` and `load<T>(ZuCSpan)` operations. The reader passes an
unquoted cell. Return the field type's null sentinel for invalid input.

`ZfCSV::Reader<Type, Facet>` binds the input header to fields and invokes a
callback for each row through `read(mutableSpan, callback)`. Inside the callback,
use the row's `ctor()`, `load()`, or `update()` operations. Row scratch storage
is temporary and quoting may mutate input; consume the row during the callback
and retain or copy borrowed cell data as appropriate. See
[ZfCSVTest.cc](test/ZfCSVTest.cc). File/stream integration is in `ZiCSV`.

### D-Bus

[ZfDBUS.hh](src/ZfDBUS.hh) serializes D-Bus structural values and message
bodies. Render a `DBUS` facet; override wire types with `DBUS::Type` and
`DBUS::ElemType` where necessary. `ZfDBUS::save(out, object, context)` uses
the context's byte order and starting offset for wire alignment.

Construct `ZfDBUS::handler<Type>({bytes, signature, offset, order})` and test
the handler before loading. `result()` exposes an error and offset. Both the
encoded bytes and signature must remain immutable for the handler's lifetime;
borrowed results also depend on the encoded storage. `saveMeasured()` supports
output using a previously measured layout. This is a codec; D-Bus connections
and message transport belong to [zdbus](../zdbus/README.md).
See [ZfDBUSTest.cc](test/ZfDBUSTest.cc) for arrays, dictionaries, variants,
signatures, and both byte orders.

### TOML, YAML, and Cf configuration

[ZfTOML.hh](src/ZfTOML.hh), [ZfYAML.hh](src/ZfYAML.hh), and
[ZfCf.hh](src/ZfCf.hh) share the owned configuration tree in
[ZfTree.hh](src/ZfTree.hh) and typed loading policies in
[ZfTreeLoad.hh](src/ZfTreeLoad.hh). Their scanners accept immutable text and
store configuration values in the tree. Borrowed loaded values depend on the
tree's lifetime rather than the original input buffer.

They share the scan, handler, and save pattern. With the original `Config`
metadata above, explicitly select `Core`:

```cpp
#include <zof/ZfTOML.hh>

auto parsed = ZfTOML::scan("value = 8\nrole = 'client'\n");
if (parsed.p<0>() >= 0) {
  Config config;
  ZfTOML::handler<Config, ZuFacet::Core>(parsed.p<1>().ptr()).update(config);
  ZtString<ZtStringHeapID<"Config.TOML">> output;
  ZfTOML::save<ZuFacet::Core>(output, config);
}
```

Use `ZfYAML` with YAML text or `ZfCf` with Cf text for the corresponding
operations. Typed loading reports missing required fields, invalid types,
and range/enum failures through `ZeException`. Updates preserve absent fields.
Use format facets when each representation needs different names or properties.

- **TOML:** tables, arrays of tables, inline tables, typed scalars, and date/time
  values. `TOML::Inline` and scalar styles such as `Basic`, `Literal`, and
  multiline variants control output. `Scan::error()` reports syntax location
  and reason; `Limits` bounds parser depth and node count.
- **YAML:** block/flow mappings and sequences, scalar styles, anchors, and
  aliases composed into an owned tree. Directives, tags, merge/complex keys,
  and shared/cyclic graphs are rejected. Use YAML properties to select
  presentation. `Scan` exposes syntax diagnostics and accepts parsing limits. See
  [ZfYAMLTest.cc](test/ZfYAMLTest.cc) for the supported syntax and formatting.
- **Cf:** the framework's configuration syntax, including nested values,
  definitions, directives, and percent substitution through `PctFn` and
  `Defines`. The free `scan()` function throws on syntax, directive, or
  trailing-input failure. See [ZfCfTest.cc](test/ZfCfTest.cc).

Load known configuration fields through typed handlers and dynamic object
fields through `AsMap`. `ZfTree::AnyNode::path(out)` formats a node's location
for diagnostics, using its zero-based `index` at each level. The root has
index zero and an empty path. When building a tree, pass the parent to
`newNode` and append the child with `Object::push` or `Array::push`. Both
record the child's position. `Object::del` updates shifted fields. Code that
replaces or reorders children directly must maintain both `parent` and `index`.

[ZfConfigTest.cc](test/ZfConfigTest.cc) demonstrates consistent typed updates
and range validation across the three formats and CLI.

## CLI

[ZfCLI.hh](src/ZfCLI.hh) binds options and positional arguments to metadata.
Use `CLI::Long<"value">`, short-option and positional properties to describe
arguments, and select the `CLI` facet or pass another facet explicitly.
For example, add `CLI::Long<"value">` to the `value` field above, then load
the original field list with `ZfCLI::load<ZuFacet::Core>(config, argc, argv)`.

For explicit parsing, create `ZfCLI::Parser<Type, Facet>`, call
`scanArgv(spanArgv)`, then use `ZfCLI::handler<Type, Facet>(parser.root())`.
Errors are reported as `ZeException`. `InArgv` adapts `argc`/`argv`, `InCLI`
parses command text, and `OutArgv` owns generated arguments. `save()` emits
command text; `saveArgv()` emits an argument vector. Include the program name
as argument zero when constructing an argument list.

`ZfCLIConfig` controls array/object flattening and delimiters. ADL
`ZfCLI_Fmt(T *)` selects strings, objects, arrays, or embedded JSON; embedded
JSON uses the selected CLI facet. Input decoding may mutate argument storage;
the default assumes writable `argv`. Build with `ZfCLI_MutableArgv=0` for
platforms with immutable arguments. Preserve the backing storage of borrowed
values. See [ZfCLITest.cc](test/ZfCLITest.cc) for complete examples.

## XML

[ZfXML.hh](src/ZfXML.hh) maps XML tags, attributes, and direct text through
the XML facet. An expanded name consists of a local name and a namespace
URI. The same mapping accepts any prefix bound to that URI.

```cpp
struct BorrowedNote {
  ZuCSpan title;
  friend ZfXML::AsTag<"note"> ZfXML_Fmt(BorrowedNote *);
};
ZfStruct(, (BorrowedNote, XML), (title, (XML::Attr<"title">), String));

using NoteText = ZtString<ZtStringHeapID<"Note.Text">>;

struct OwnedNote {
  NoteText title;
  friend ZfXML::AsTag<"note"> ZfXML_Fmt(OwnedNote *);
};
ZfStruct(, (OwnedNote, XML), (title, (XML::Attr<"title">), String));

NoteText copyNote() {
  OwnedNote owned;
  {
    NoteText input{"<note title='A &amp; B'/>"};
    auto scanned = ZfXML::scan({input.ensure(input.length() + 1), input.length()});
    auto &root = scanned.p<1>();
    if (scanned.p<0>() != input.length() || !root) return {};

    BorrowedNote borrowed;
    auto view = ZfXML::handler<BorrowedNote>(root.ptr());
    auto copy = ZfXML::handler<OwnedNote>(root.ptr());
    if (!view || !copy || !view.load(borrowed) || !copy.load(owned))
      return {};

    // borrowed.title refers to the decoded bytes in input.
    // Use it while input is alive.
  }

  NoteText output;
  ZfXML::save(output, owned);
  return output;
}
```

Scanning owns the structure and borrows the writable input. Check the
consumed length when you expect one complete document. A handler borrows
the root and exposes `ctor`, `alloc`, `new_`, `load`, and `update`.
`load` and `update` report mapping and conversion failures as `false`.
Earlier assignments and in-place changes may already have occurred.
Construction reports these failures with `ZfXML::LoadError`.

Character data and byte decoding can compact input in place. Keep the
input alive for borrowed strings, bytes, and fragments. Direct text on
both sides of a child may need root-owned storage so the child's data
remains available to another field. Keep the root alive for those views
as well. Owning destinations copy their values.

You can reuse a handler on the same scan tree for the same mapping. Decoded
character data, scalar byte fields, and embedded JSON retain their decoded
representation in the tree. Use fresh input and rescan before rereading a
list of C strings or encoded byte sequences because token conversion mutates
the list's backing bytes.

Use `XML::Nested<"body">` on a string or byte field to capture the exact
bytes inside `<body>`. Those bytes are emitted verbatim. Keep captured
markup disjoint from decoded fields and supply any namespace bindings its
contents require. Declare `ZfXML::AsJSON ZfXML_Fmt(Payload *)` to opt a
reflected payload into typed embedded JSON. A member such as
`(payload, (XML::Tag<"payload">), UDT)` then passes its decoded text to
the JSON handler using the selected facet. `XML::CDATA` requests CDATA
for its saved text. Ordinary string fields can carry the same characters.

Use `saveUpd` and `saveDel` for update and primary-key fields. Pass a
`ZfXML::WriterOptions` to choose indentation, an XML declaration,
namespace prefixes, or the empty-element spelling. See the [XML
specification](../arc/zf/008_xml/spec.md) for collection declarations and
the mapping examples.

## Build and tests

Configure through the repository's `zconfig` wrapper and build dependencies
with top-level `make -j4`. The format and metadata tests live in `zf/test`:

```sh
make -C zf/test -j4
make -C zf/test test
```

See [test/README.md](test/README.md) for test scope. FlatBuffers codec,
reflection, and pooled I/O tests live in `zi/test`.
