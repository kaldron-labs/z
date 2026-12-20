# Z framework facilities

Part of the repository guidance mapped in [AGENTS.md](../AGENTS.md).

## Non-C++ scripts and programs

Use the [Node.js scripting guidelines](node.md) when adding or maintaining
Z-owned non-C++ scripts and programs.

### Third-party interoperability programs

The [interoperability rule](node.md#runtime-and-source-layout) covers on-demand
acquisition and the upstream runtime exemption.

## Leveraging Key Z Framework Capabilities

### Assertions
- Assertions:
  - compile-time assertions: use `ZuAssert` (NOT `static_assert`)
  - run-time fatal internal integrity violations that should always abort in both debug and release builds: use `ZmAssert_`
  - run-time assertions that should abort in debug builds but be elided (skipped) in release builds: use `ZmAssert` (1-arg version)
  - run-time assertions with graceful fallback behavior for resilience in release builds:
    - below `zi`: use `ZmAssert` (2-arg version, second arg is fallback code)
    - at or above `zi`: use `ZiAssert` (logs via `ZiLog` in addition to release build fallback)

### Type mechanics
- Use the framework's `...Derive` macros to give complex template
  instantiations concrete type IDs. A `using` alias keeps the original type
  identity, so its full template arguments can appear in mangled symbols and
  debugger output wherever the type is used.
- Prefer the component macro when it exists. For example,
  `ZmHashDerive(Orders, Order, ZmHash_Defaults)` declares concrete
  `Orders`, `Orders_NTP`, and `Orders_Node` types. The hash uses
  `Orders_Node` for storage and exposes it as `Orders::Node`.
  `ZmCacheDerive`, `ZmPolyCacheDerive`, and `ZmLHashDerive` apply the
  same pattern to cache nodes, per-index nodes, and table slots.
  `ZdbTableDerive(OrderTable, Order)` gives the table and its stored row
  concrete names, with `ZdbRow<Order>` resolving to `OrderTable_Row`.
- Use `ZuDerive(Name, (Base<Args...>))` for other template-heavy types,
  or `ZuDerive_` in a class that needs additional members. Pass the
  concrete types to backing containers and callbacks so the short type IDs
  carry through to their symbols. [ZuDerive.hh](../zu/src/ZuDerive.hh)
- Comparisons and sentinels: use `operator *` to detect sentinel null, use `ZuCmp` sentinel logic, and prefer `ZuCmp::cmp` over `operator <=>` because it returns plain `int`.
  - some types have two different sentinel values: zero, and a default-constructed null value
    - `bool operator !()` evaluates "is this false/zero": `!(T(0))` should be `true`
    - `bool operator *()` evaluates "is this non-null": `*(T{})` should be `false`
  - Use `ZuOpBool` to add boolean evaluation to a type with `bool operator !()`
- Traits: `ZuTraits` provides the type traits used to distinguish string types, etc.

### Strings
- Z string types:
  - always cache length
  - all these types normally inter-convert without explicit casts
    - they will automatically `strlen` a passed value if the value is a C string
  - compile-time strings: `ZuString`
  - string spans: `ZuSpan<const char>` aka `ZuCSpan`
    - mutable spans are often used in Z: `ZuSpan<char>`
  - fixed-width strings: `ZuArray<char, N>` aka `ZuCArray<N>`
  - heap-allocated strings:
    - `ZtString`: builtin size, null-terminated
    - `ZtArray`: no builtin size, usually not null-terminated
    - `ZtBuiltin`: `ZtArray` with builtin size
  - bytes:
    - spans: `ZuSpan<const uint8_t>` aka `ZuBSpan`.
    - fixed-width: `ZuArray<uint8_t, N>` aka `ZuBArray<N>`
    - heap-allocated: `ZtArray<uint8_t>` aka `ZtBArray`
  - scratch strings/buffers:
    - `ZtScratch` (macro) - scratch on-stack `ZtArray`/`ZtString` with heap fallback
  - specific-purpose strings:
    - `ZtString` and `ZtArray` can be tagged with a compile-time `ZmHeapID`
    - certain types with specific heap IDs are re-used throughout the framework:
      - `ZeString`: `ZtString` with heap ID for error messages, logs and diagnostics
- Reserve `ZuString` and the `_z` suffix for compile-time operations such as
  template arguments, metadata and compile-time matching. Pass plain string
  literals to run-time APIs and comparisons, for example `name == "_loop"`.
  Use a `constexpr char name[]` for a named literal used at run time, and use
  the appropriate span when a view or an explicit byte count is required.

### Errors and events

- Use `ZiLOG` to format and dispatch diagnostics through the configured
  logger. Use `ZeEVENT` for a diagnostic that needs formatting only, for
  example `std::cerr << ZeEVENT(Error, "component", "message") << '\n';`.
  Both macros capture the caller's file and line in the event metadata.
  Stream insertion of a `ZeEVENT` writes its message. A message lambda can
  take a second parameter of type `const ZeEventInfo &` to show file and
  line when the output requires them. Use a custom diagnostic format when
  an external consumer requires it.
- At `ze` and above, errors must be represented by low-level OS `ZeError`
  values or structured `ZeEvent`-derived events, including typed events and
  the type-erased `ZeException`.
- Initialization and configuration functions called only during program startup
  may throw `ZeException` to report failure.
  - use `ZeEXCEPT(...)`, e.g. `throw ZeEXCEPT`
- Higher-level fallible functions that might be called during steady operation
  return `ZuUnion<T, ZeException>` instead of throwing, where `T` is the normal
  result type. Use `ZuUnion<void, ZeException>` when successful completion has
  no value. This also applies to initialization or configuration functions that
  support use during steady operation; the function's name does not determine
  its error contract. Low-level OS wrappers may instead report a `ZeError`
  through an output parameter.
- Never return, store, or propagate an error as a plain string. This includes
  returning strings by value, writing errors through mutable string references
  or pointers, retaining error-string members, and passing strings as the error
  result of a callback. Changing the string type or assigning it a named heap
  does not make such an error contract valid.
- Preserve OS error identity in `ZeError` and retain structured events through
  propagation. Do not stringify an error for transport and reconstruct an
  event at the receiving end.
- `ZeString` is appropriate for capturing owned message text in an event or
  logging lambda, for example
  `ZeLOG(..., ([text = ZeString(message)](auto &s) { s << text; }));`.
  The captured text will eventually form part of a logged error message;
  `ZeString` itself is not an error representation. Formatting a structured
  error at its final logging or presentation boundary is permitted.
- for performance-sensitive low-level system functions such as system call wrappers, align with OS conventions:
  - return `int` (negative means error)
  - use `Zi::IOError`, etc. for I/O functions
  - provide an optional `ZeError *e = nullptr` parameter to provide the error to the caller if needed

### Fixed and floating point
- use CPU/GPU device-native types for quantitative analysis
- use `ZuDecimal` for exact decimal arithmetic, parsing, and formatting
- use decimal formatting metadata for display precision

### Compile-time data and matching
- Use `ZuTypeList` and `ZuSeq` for compile-time tables, associative containers, and sequences.
- Use `ZuSwitch` instead of static lookup tables.
- Use `ZuUnroll` to iterate compile-time type lists and sequences.
- Use `ZuType`, `ZuTypeIndex`, `ZuTypeMap`, `ZuTypeSlice`, etc. to transform type lists and sequences.
- Use `ZuString`/`ZuStringT` for compile-time strings and `ZuStringTL` for compile-time string lists.
- Use `ZuMatcher` for token matching among multiple possibilities; use `==` for a single possibility.
- Do not use linear or quadratic searches that repeatedly compare strings or integers,
  in order to match a candidate against a set of possible values: this includes
  loops, `ZuUnroll`, and chains of comparisons.
  - For fixed string field IDs, map each parsed name to its field index with a
    compile-time `ZuMatcher`, then record the input position in a run-time
    fixed-size primitive `lookup[]` indexed by field. Load fields through
    `lookup[]`, following `ZfJSON` as the canonical control-flow example.
    Put `ZuMatcher` implementations in `.cc` files.
  - For integer field IDs, follow the same field-indexed `lookup[]` flow, but
    use a `ZmLHash<..., ZmLHashStatic<...>>` populated once from compile-time
    field metadata instead of `ZuMatcher`. Do not construct the map per parsed
    object or on another hot path.
  - A one-time linear search during program startup, initialization or initial
    configuration is acceptable
- Apply the format's duplicate rule to recognized fields. Detecting duplicate
  unrecognized keys is a non-goal.

### Storage and lifetime
- Use `ZmHeap` and `ZmVHeap` to adopt a recycling zero-overhead block allocator, with heap identification, telemetry and configurable tuning
  - Use `ZmHeap` for fixed-size concrete types, except objects managed by
    `ZmSingleton` or `ZmSpecific`, which do not require heap identification
    - Inherit the heap directly with the concrete type and tag its ID with ADL:
    ```
    class X : public ZmHeap<X> {
    friend inline ZuStringT<"X"> ZmHeapID(X *);
      ...
    };
    ```
    - Declare `friend inline ZuTrue ZmHeapSharded(X *);` for sharded heaps.
    - An omitted or empty ID disables recycling.
  - Use `ZmVHeap` for variable-sized dynamic allocations (strings, etc.)
- Use `ZtScratch` for stack scratch with heap fallback; ensure the underlying array has appropriate heap identification.
- Dependents of `ZmHeap`, `ZmVHeap`, `ZmScratch`, `ZtScratch`, and related
  heap or scratch allocators must not check allocation results for `nullptr`
  or use `if (!result)` failure branches. `ZmHeapFail` handles allocation
  failure; it is not a caller concern.
- Use `ZtBuiltin` for builtin arrays with heap-allocation fallback.
- Use `ZmAlloc` for large single-object stack allocations with heap fallback.
- Use `ZmSpecific` instead of `thread_local`.
- Use `ZmSingleton` for global singletons.
  Keep the `ZmSingleton<T, ...>` lookup, constructor policy, and cleanup level
  in one accessor in the owning component's `.cc`, normally `T::instance()`.
  For a type defined and used only in one `.cc`, a file-local function
  returning its singleton directly can own the lookup, as in `ZiLog.cc`.
  For an accessor shared across files, declare it in the header and call it from dependents, examples,
  and tests. A singleton whose type depends on an open set of template
  arguments may keep the lookup in its own templated accessor in the header.
- Follow the [base class order](cpp.md#base-class-order): `ZmHeap` first,
  then the intrusive reference-counted base, then other bases.
- Intrusive reference-counting:
  - Non-atomic reference-counted thread-affined objects:
    - Use `ZuObject` for non-polymorphic types (no vtbl)
    - Use `ZuPolymorph` for polymorphic types (with vtbl)
  - Atomic reference-counted shared objects:
    - Use `ZmObject` for non-polymorphic types (no vtbl)
    - Use `ZmPolymorph` for polymorphic types (with vtbl)
- Smart pointers:
  - use `ZmRef` for potentially shared objects
  - use `ZuRef` for thread-affined objects

### Formatting
- Use `ZuBox`, `ZuFmt`, and `ZuPrint` for printing.
- Stream directly to `Z*String`, `Z*Array`, and `std::cout`-style outputs.

### Metadata

#### Reflection

**Reflection** uses metadata to examine structures and to construct, read or
update values. **Introspection** is the part of reflection that examines the
metadata, such as listing fields or looking up a field's type.

- **Native reflection** operates on C++ objects and tuples.
  [`ZuStruct`](../zu/src/ZuStruct.hh) provides compile-time reflection through
  typed field lists and accessors. [`ZfStruct`](../zf/src/ZfStruct.hh) extends
  that metadata and provides runtime reflection through `ZfVField` and `ZfVSchema`.
- **Wire reflection** uses a format's schema to interpret or construct encoded
  data. [`Zfb::Reflect`](../zfb/src/ZfbReflect.hh) uses FlatBuffers binary
  schemas (BFBS). [`Zpb::Reflect`](../zpb/src/ZpbReflect.hh) uses Protobuf
  descriptor sets.

| Term | Meaning |
| --- | --- |
| Metadata | Information about a structure, including fields, types, properties and keys. |
| Descriptor | Metadata for one item, such as a field (`ZfVField`) or its type (`ZfVFieldType`). |
| Schema | The descriptors and relationships that describe a structure as a whole. |
| Facet | A compile-time selection, ordering and rendering of a structure's fields. |
| Type erasure | A common interface hides the concrete implementation type. For example, `ZfVField` lets a caller access a field without knowing the object's C++ type. |
| View | Borrowed access to existing storage. The backing storage must remain valid while the view is used. |
| Storage | The concrete memory and representation used to hold a value. |

#### Native schemas and writable tuples

[ZfVSchema](../zf/src/ZfStruct.hh) is the common runtime interface for
native records and tuples. A consumer can inspect `fields`, resolve an ID
with `lookup()` or a name with `lookupName()`, and use the field descriptors
to access a row. Choose the schema that matches the row's storage.

| What the application needs | What to use |
| --- | --- |
| The original C++ object | `ZfSchema<O, Facet>::instance()` exposes the selected facet as a singleton schema. Its `alloc()` constructs an `O`. |
| Writable values for a known facet | [`ZfTuple<O, Facet>`](../zf/src/ZfTuple.hh) stores one value per active field in facet order, including computed and read-only fields. For this tuple type `T`, use `ZfSchema<T>::instance()`. |
| A field list chosen at runtime | [`ZfFactory`](../zf/src/ZfTuple.hh) is itself a `ZfVSchema`. Build it with `addType()` and `addField()`, then call `finish()` before creating `ZfVTuple` rows. |

To extend a known facet, check the result of `ZfMkFactory<O, Facet>()` for
`ZeException` before adding fields to the returned factory. A `ZfVTuple`
borrows its schema, so keep the finished factory alive at a stable address
until all its rows are gone. Use `ZfLocal(&factory)` for a scoped row.
Pair heap allocation through `alloc()` with the same schema's `free()`.
See [tuple construction and ownership](../zf/README.md#tuple-schemas-and-vector-ownership).

#### Format adapters

- Use `ZuStruct` and `ZfStruct` for compile-time extract/transform metadata.
- Follow the [format adapter conventions](adapter_patterns.md) when binding
  that metadata to a wire or text format.
- For CLI and configuration (`ZfCLI`, `ZfCf`, `ZfTOML`, `ZfYAML`), keep
  defaults in C++ constructors/member initializers. Apply configuration with
  `update()` to fields marked `Mutable`, preserving omitted values. Do not
  duplicate these defaults with `Deflt<>` or add `Ctor<>` unless a consumer
  actually constructs the object from field arguments.
- `Range<Min, Max>` bounds may have different types; do not cast bounds merely
  to make their types match. Use representation limits such as `INT_MAX`
  rather than arbitrary powers of two for maxima unless a protocol or
  implementation imposes a smaller bound.
- Use metadata integrations instead of ad hoc parsing: JSON `ZfJSON`, ASN.1 `ZfASN1`, CLI `ZfCLI`, CSV `ZfCSV`, URI query `ZfURI`, and FlatBuffers `Zfb`.
- Use `Zfb::save`, `Zfb::load`, typed views, and `Zfb::handler` for
  object construction, loading and updates from `ZfStruct` metadata.
  Use `Zfb::IOBuilder` for pooled I/O buffers. Already serialized nested
  roots are copied as byte spans, preserving field presence and defaults.
- Canonical FlatBuffers APIs and generated schemas belong only in explicit
  interoperability fixtures. FlatBuffers wire reflection uses in-memory BFBS spans
  generated by `Zfb`; verify external data at ingress, without re-verifying
  trusted spans generated or handed off within the process.

### Concurrency and sharding
- Use `ZmScheduler` for thread pools.
- Use `ZmScheduler` `isolated` threads for sharding: associate data with specific threads to minimize sharing, locking, and atomics.
- Dedicate threads and their data to independent Rx and Tx in I/O.
- Use `ZmRing` and `ZiRing` for inter-thread and inter-process communication.

### Timers
- Schedule every timer event with an absolute time, never a relative interval.
- Calculate an absolute deadline by adding the interval to the current time on
  the timer's clock, then pass that deadline to the scheduler.
- `ZmScheduler::Timer` is used for timers
  - each `Timer` instance should be used for a separate individual timer/timeout
  - `Timer`s are intended to be contained by value as data members in owning structs/classes
    - they are referenced by raw pointer from the scheduler
  - `Timer`s must be cancelled with `del` before owner destruction during close/shutdown/stop to prevent stale pointer dereference
#### Timer Teardown
- timer teardown requires a 3-phase process, similar to [I/O teardown](io.md#teardown)
  1. cancel the timer (`ZmScheduler::del`) and set a flag preventing timer callbacks from doing further work
  2. post a teardown continuation on the thread to drain any late callbacks
  3. (in the continuation) complete the teardown with late callbacks drained
- the continuation needs to be posted on the same thread the timer callback would run on
- do NOT block except in the main thread
- as with I/O buffers, timer callbacks are short-lived objects owned by longer-lived objects
  - short-lived objects should hold reference counts back to their owners, this anti-pattern:
    - causes reference-count churn in the owner
    - risks ownership cycles
  - such back-pointers should be raw pointers
  - owners are responsible for draining all activity using orderly teardown as described above, ensuring that objects with stale backpointers cannot outlive their owners

### I/O and system integration
- Use `ZiIOBuf` for buffer management.
- I/O buffers are the exception to "prefer stack over heap": pooled heap buffers are preferred, move between threads by reference without copying, and allow run-time pool tuning.
- Use `ZiLog` for logging.
- Use `ZiFile` for file I/O, `ZiMMapFile` for memory-mapped I/O, and `ZiMultiplex` for network I/O multiplexing.
- Use `ZiEventLoop` for interoperability with other event loops and handle types.

### Tx streams
- Expose `failed()` as the stream's failure status. Failure is sticky for the
  current output operation; subsequent appends must not resume output or clear
  the failure.
- Retain the last error for diagnostics, on the stream or its existing owning
  file/link as appropriate. Keep stream failure independent of later changes
  to the owner's error state.
- Report capacity-limit, write, and send/admission failures through state and
  return values; do not throw framework exceptions. Allocation and growth use
  the Z heap/scratch failure path; do not check for nullable allocation/growth
  results. This does not require catching arbitrary exceptions from
  application printers or callbacks, or declaring the stream interface
  `noexcept`.
- `flush()` returns `bool ok`. An earlier valid prefix may flush once after a
  rejected printable, but failure remains set and `flush()` returns false.
  Check explicit flush at the operation's completion boundary; destructor
  flushing is best effort.
- Propagate synchronous rejection to the producing stream. Asynchronous
  transport errors remain with the owning link/request on its owning shard.

### Dynamic modules
- `ZiModule` loadable Z components use the canonical factory/interface pattern;
  `Zdb_::Store` and `ZdbStore` are the reference implementation.
- Define the component's abstract interface as a `ZmPolymorph` base in its
  installed interface header. The base owns the virtual initialization and
  operational functions that a concrete module implementation fulfills.
- In the interface namespace, declare the factory type as
  `using FactoryFn = Base *(*)()`. In an `extern "C"` block, declare
  the alias used by the exported entry point, and
  define a fixed `...FnSym` string for the well-known exported symbol:
  ```cpp
  namespace Component_ {
  class Base : public ZmPolymorph { /* virtual interface */ };
  using FactoryFn = Base *(*)();
  }
  extern "C" { using ComponentFactoryFn = Component_::FactoryFn; }
  #define ComponentFactoryFnSym "ComponentFactory"
  ```
- A module declares and exports `ComponentFactory` with `extern "C"`; it
  returns a concrete `Component_::Base` instance. Do not expose function
  tables, opaque contexts, host-mutation callbacks, or bespoke callback
  protocols as a Z component's module interface.
- The host loads the module with `ZiModule`, resolves `...FnSym`,
  `reinterpret_cast`s the result to `FactoryFn`, checks both factory and result,
  then invokes the returned base's virtual initialization and operational
  interface. Module and host consequently share the same compatible Z headers,
  compiler, and C++ runtime ABI.
- Load the module without `ZiModule::GC`. After the factory is invoked, neither
  unload the module nor permit its code to be unloaded: its returned object,
  vtable, or framework-owned callbacks can remain reachable. A local
  `ZiModule` may leave scope because its default finalization drops the handle
  without unloading it. Explicit unloading is allowed only before invoking the
  factory, for example when resolution fails.
- Generic `ZiModule` loader tests that resolve ordinary system-library symbols
  are infrastructure tests, not loadable Z components, and are outside this
  component contract.

### Containers and intrusion
- Use appropriate containers: `ZmHash`, `ZmLHash`, `ZmList`, `ZmRBTree`, `ZmPQueue`, etc.
- Z iterators are usually optionally mutable and can delete while iterating.
- `del()`/`delNode()` usually returns a movable reference to the deleted node/value.
- Stack container intrusions when one application node participates in multiple containers, example: `ZmCache` has nodes that participate in both an LRU `ZmList` and `ZmHash`.
- Use `HeapID<"">` to disable inner-container `ZmHeap` allocation when the full node size is only available at the outermost container.

### Callbacks
- Use `ZmFn` for type-erased lambdas.
- Use `ZmFn`'s built-in capture when the callback needs only an object pointer
  (including `this`) or a `ZmRef`. Pass the object as the first argument and
  take it as the first parameter of a captureless lambda. This keeps the
  context in `ZmFn` and avoids allocating a closure.
  `ZmFn<>{ZuMv(obj), [](Obj *obj) { obj->run(); }}` retains the `ZmRef`
  in the callback and borrows its pointee on each invocation.
- For a one-shot callback that consumes the reference, use
  `ZmFn<>::mvFn(ZuMv(obj), [](ZmRef<Obj> obj) { obj->run(); })`.
  This transfers the stored reference into the invocation without incrementing
  its count. Choose the retaining form for callbacks that can run repeatedly.
  See the [single-capture examples](../zm/src/ZmFn.hh#L73-L77).
- Use `ZiRxFn`/`ZiRxContext` for receive callbacks and
  `ZiTxFn`/`ZiTxContext` for transmit callbacks; both retain `ZmAnyFn` storage.

### Tests
- C++ TAP emitters use `ZuTestUtil`, or underlying `ZuTest` when the utilities
  are not a fit. Use `log` or `log_` for diagnostics on stderr in
  `ZuTestUtil` dependents. Record asynchronous failures on the worker, then
  report the TAP verdict on the owning test thread after cleanup. Reserve
  process aborts for failures that make continued execution unsafe.
  Initialize verbosity through `ZuTestUtil::parse`, which honors
  `HARNESS_ACTIVE`; do not duplicate that environment check in callers.
- Intentional whole-program skips may emit their TAP skip plan manually.
  Non-C++ test programs may emit TAP manually.
- Use `ZmBlock` or (if not a good fit) `ZmSemaphore` to block on concurrent work
  - do not rely on polling or time intervals

### Tracing and debug logging
- use `ZmBackTrace` for backtracing
  - use `ZmBackTracer` to efficiently capture/log a ring of backtraces
- demangling: below `zm`, use `ZuDemangle`, otherwise use `ZmDemangle`
  - demangling post-processing can be extended with `ZtDemangle`
- use `ZiLOG(Debug, ...)` for debug text logging
- keep module-specific structured trace guidance in module docs

### Persistence
Use [Zdb](../zdb/README.md) for keyed records and secondary indices.
Use sagas for recoverable workflows.

#### Embedded time-series database

[ZdfDB](../zdf_db/README.md) embeds a low-latency, real-time time-series database
in the application. It uses Zdb for persistence and caching. Its series and
dataframes follow a model familiar to NumPy users. A series is a homogeneous
one-dimensional sequence. A dataframe is a collection of named series.
A tuple combines the selected series values at one logical offset.
For example, the timestamp, price and size at offset `i` describe one tick.

Individual series deliver values. Dataframes read and write tuples
with the declared field types. Bulk reads and
[subscriptions](../zdf_db/README.md#following-batches) use aligned
`int128_t`, `ZuDecimal`, `double`, `ZuCSpan` and `ZuBSpan` buffers.
Integer fields retain their width and sign
in the schema and use `int128_t` for searches. Time series store decimal
seconds relative to an epoch and expose `ZuDateTime` in tuples.
Use `ZuTime` for signed intervals. For native bulk transfers use
[`Zdf::Table`](../zdf/src/ZdfTable.hh) and owned typed spans. Bind input
slots to series with `WriteColumn`, then write at absolute offsets.
Batch reads publish one common length in frame order. Reserve
`ZuVArray` for computed tuple reflection views.

For repeated labels, open a [`SymColumn`](../zdf_db/src/ZdfDBString.hh) with
`Store::openSymColumn` or declare a reflected `String` series field in
any key. Use `Store::openStrColumn` or an unkeyed `String` series field
for direct text, and `Store::openByteColumn` or a `Bytes` series field
for arbitrary bytes. Supply UTF-8 without a BOM for text. Zdf compares
labels byte for byte and treats zero length as null.

Direct values have a 4,093-byte input limit. Standalone direct writes can
use LZ4, Snappy or Zstandard through the plugins in the optional
`Store::init` library directory. Standalone and dataframe callbacks borrow
`ZuCSpan` or `ZuBSpan` through callback return. Copy retained payloads
during delivery. Set `readBytes` and `readFills` to limit the storage
and concurrent fills used by reads on each shard.

Select tuples by time or a numeric index. Each open symbol series keeps
all its distinct labels, including those from purged tuples. Set `dictEntries` and
`dictBytes` on the node passed to `Store::dbCf` and pass its return value
to `Store::init` with the database. Size these limits for the lifetime
of the series.

- Open a standalone series for one measurement. For a dataframe, mark each
  persisted field with `Series`. Call `df->read<Tick>()` and `df->write<Tick>()`
  for native objects. Omit the type for the dataframe's `ZfVTuple` layout.
  Pass a `ZfVSchema *` for an explicit object schema.
- Use [`read()`](../zdf_db/README.md#reading-rows-and-columns) to fill typed
  spans for selected series. Use `follow()` to replay history and receive
  live tuples on the same subscription. `caughtUp()` marks the end of replay.
- Start at a tuple offset, an indexed value in a nondecreasing series or
  the primary timestamp. Series added later return nulls before their
  starting offsets. Prefix purging limits the retained history.

See the [field and codec mapping](../zdf_db/README.md#field-and-codec-mapping)
for the distinction between a tuple field's type and its stored series type.
