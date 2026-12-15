# Runtime dataframe schemas in Zdf

* **Author:** hrogers-kaldron
* **Status:** Approved
* **Date:** 2026-12-14
* **Revised:** 2026-12-15 · Native and runtime row bindings

## Overview

An importer should be able to discover columns in a file, describe them
with a `ZfFactory`, write `ZfAnyTuple` rows and exit. A second process
should need only the namespace, dataframe name and version to inspect the
schema, read historical rows and follow new ones. Neither process needs a
C++ row type compiled for that file.

An application that already has a reflected C++ type `X` can write and
receive `X` directly. One reader can follow the frame as `X` while another
receives runtime tuples. They share the stored columns, offsets and writer
claims. Each chooses its own representation of a row.

Zdf keeps one history per namespace, name and major version. A later
program run can add columns in a minor release. Earlier rows remain
readable, with nulls in the new columns. Existing columns retain their
positions, meanings and time origin (epoch). A reader built for an
older minor must upgrade before it can reopen the changed frame.

## The Problem

Today, [opening a dataframe](../../../zdf/README.md#opening-a-dataframe)
requires a compiled row type. An importer only learns the file's columns
after it starts. Even if it writes the columns as standalone series, a
later reader has no saved dataframe definition to tell it which columns
belong together, in what order, or which one represents event time.

For example, a reader might resolve `price` to column 1 and reuse that
position for each read. If a writer could move `quantity` into position 1
under the same version, the reader could silently report quantities as
prices. Inserting an ignored field into the input tuple is harmless as
long as the stored columns keep their positions and meanings.

## Goals

* Use one runtime `DataFrame`. Persist a portable, finished `ZfFactory`.
  Bind each reader or writer to the `ZfVSchema` of its actual objects.
  Support native records, compiled tuples and runtime tuples. Use the
  same binding for historical and live delivery.
* Reopen by namespace, name and semantic version alone. Keep major versions
  0 and 1 independent and isolate dataframe columns from standalone series.
  Preserve the saved factory on ordinary reopens and across patch changes.
* Allow a higher minor to append series at startup. Preserve earlier rows,
  series IDs and the epoch. Return nulls at offsets before each new series
  began. Accept any patch of the same minor with matching series.
* Reject incompatible schemas before changing storage. Compare the ordered
  series by ID, logical type (including width and signedness), effective
  precision and codec, index and primary time roles, and enum and flag
  meanings. Ignore non-series fields, presentation, defaults and ranges.
* Declare every stored timestamp in the catalog. A `Time` field marked
  `Series` and `Index` identifies the primary time series. Take its value
  from a row field or an explicit timestamp provider bound to that series.
  Never insert a synthetic `_time` column.
* Let readers resolve field IDs once per version and select columns by
  index. Preserve the requested order and return values from the same row
  offset across fixed-point and floating-point columns, through both
  historical reads and live delivery.
* Allow a compatible create to finish interrupted setup by creating only
  missing series. Preserve existing IDs and values. A find-only open must
  fail without changes if any declared series is missing.

## Non-Goals

* Parquet import and export are separate work.
* This change provides no legacy API adapter, old store migration or
  schema inference from uncatalogued series.
* Live schema changes are out of scope. Each program run uses a stable
  version for a given dataframe.
* Preserve existing rules for stored nulls and end-of-history signals.
  Only dataframe reads of rows predating a column supply historical nulls.
* Creation does not guarantee that all records survive a crash together.
  Recreating an empty series cannot restore its historical values.

## Design Questions

### 1. How can writes resume when columns end at different offsets?

**Resolved.** Allow the frame to open. Refuse a dataframe writer while
the series have different next offsets. With 100 prices and 99 quantities,
appending to both would pair the new quantity with the previous price at
offset 99. The caller can supply the missing quantity through the existing
[series writer](../../../zdf/test/ZdfTest.cc#L400-L421), stop it and
request a dataframe writer again. The caller must supply the right values
and stop at the intended offset. Equal counts alone cannot prove that the
values belong together.

Compare each series' starting row plus its physical `count()`. Purging a
prefix changes `firstOffset()` independently. Different retention windows
do not block writes. A column added at row 100 with no values yet is
aligned with 100 existing rows. A column present since row 0 with only
99 values still needs repair. Never fill a failed append with a null.

### 2. How do callers receive mixed fixed-point and floating-point columns?

**Resolved.** A caller that knows the version can prepare its typed
destinations directly. A caller that discovers the layout walks the saved
schema and prepares the same destinations from the column types. Both use
one ordered selection. For a batch of 100 quantities and prices, the two
destinations are a span of 100 `ZuFixed` values and a span of 100 doubles.
The same position in each span refers to the same offset. A subscriber
can receive a view of one row in selection order or use the object binding
in question 5.

### 3. How should a pending open handle a backend query failure?

**Resolved.** Keep the existing Zdb and Zdf failure contracts. Zdb reports
database failure to the application through [`downFn(db, true)`](../../../zdb/src/Zdb.cc#L1032-L1117).
The application stops Zdf work and must abandon pending creation on
failure. Do not add a second query error API or retry on the caller's
behalf. A [shard mismatch](../../../zdb/src/Zdb.cc#L2188-L2204) is an
application programming error. Use the same shard mapping across opens
and restarts.

### 4. Which version changes preserve history?

**Resolved during drafting.** Use the repository's 64-bit
[`ZuSemVer`](../../../zu/src/ZuSemVer.hh). Major occupies bits 62–42,
minor bits 41–21 and patch bits 20–0. Bit 63 stays clear. Each part
accepts 0 through 2,097,151. The following rules refine the original
[scope decisions](./decisions.md) about version identity, series count
and historical nulls.

| Requested version relative to storage | Result |
| --- | --- |
| Different major | Independent frame. A find-only open needs an existing catalog for that major. |
| Lower minor in the same major | Fail without changes. The caller must upgrade. |
| Same major and minor, any patch | Accept a matching series list in either patch direction. Retain the saved factory and version. |
| Higher minor, find only | Read the saved schema and history. No new columns exist until a writer upgrades the catalog. |
| Higher minor, create with a new schema | Require the exact existing series as an ordered prefix. Append new series at the common next row. |

The application chooses a version before starting work and keeps it fixed
for that run. Upgrade between runs, after the previous run has stopped.
There is no negotiation, live invalidation or waiting for old handles.
Changing an existing series or inserting a series before it requires a
new major. A patch cannot add a series.

### 5. Can the same frame deliver native objects and runtime tuples?

**Resolved.** Yes. The catalog describes the series and supplies the
default runtime layout. Each binding uses its own schema to access,
construct and destroy rows. A native application supplies
`ZfSchema<X>::instance()`. A dynamic application uses the saved factory
or a finished factory of its own. Compatibility concerns stored series.
Two bindings in the same process can use different layouts for those series.
Zdf never infers a C++ type from saved field names.

### 6. How does a native row without a timestamp support a time index?

**Resolved.** Declare the indexed time column in the catalog and bind
it explicitly outside the native object. The writer supplies a timestamp
provider and the reader receives the stored time as callback metadata.
This refines [decision 11](decisions.md). It keeps the index visible to a
key-only reader and lets the application keep `X` unchanged. A schema
containing only two doubles has no implicit time index.

## Critical User Journeys

### Share history between a native application and a runtime reader

* **Given** `struct X { double foo, bar; };` with both fields reflected
  as `Series` of type `Float`, a writer creates the frame using
  `ZfSchema<X>::instance()` and appends `X{1.0, 2.0}`.
* **When** another process opens by key and binds the saved factory,
  it receives a `ZfAnyTuple` with the same two values. It writes a second
  row using that factory.
* **Then** a native reader receives both rows as `X`. Native and runtime
  followers of the next append see the same offset and values once each.

### Keep an indexed timestamp outside the native object

* **Given** a catalog declaring `event, foo, bar` with `event` as primary
  time, the application binds `X` to `foo, bar` and names `event` separately.
* **When** it writes an `X`, a bound provider supplies the timestamp.
* **Then** a native reader receives that time alongside `X`. A runtime
  reader finds all three fields in the saved order, including `event`
  at index zero. Replay never calls the writer's provider.

### Reopen and follow a selection

* **Given** an importer stores `event`, `price` and `quantity` in that order
  and exits, a reader starts with only the three parts of the identifier.
* **When** the reader opens the frame and selects `quantity` and `price`,
  it resolves them to indexes 2 and 1.
* **Then** it receives quantity first and price second for each complete
  retained row. As a writer appends more rows, the reader receives each
  complete new row once in the same order.

### Reuse a version with a different tuple layout

* **Given** the same frame, a writer adds an ignored `source` field
  between `event` and `price` in its tuple.
* **When** the writer appends the tuple, Zdf takes `price` from tuple
  slot 2 and `quantity` from slot 3.
* **Then** readers still find them at series indexes 1 and 2. If the
  writer instead marks `source` as a series, opening that version fails
  without changing the saved schema or data.

### Retry an interrupted create

* **Given** creation stopped after saving the factory, `event` and `price`,
  a find-only open fails and leaves the frame untouched.
* **When** a caller retries creation with a compatible schema, Zdf reuses
  the saved epoch and both existing series and creates an empty `quantity`.
* **Then** a find-only open succeeds even if the series have different
  lengths. Earlier rows have no recovered quantity values.

### Add a column between runs

* **Given** version `1.0.0` wrote 100 rows of `event, price` and exited,
  the next run opens `1.1.0` with `quantity` appended and writes one row.
* **When** an upgraded reader selects `quantity, price` from offset 98,
  it receives the following rows, assuming the example prices below.

  | Frame offset | Quantity | Price |
  | --- | --- | --- |
  | 98 | null | 101.0 |
  | 99 | null | 101.5 |
  | 100 | 7 | 102.0 |

* **Then** the batch reports `filled = 3` and `next = 101`. Replay returns
  those same three rows before following new writes. A subsequent
  `1.0.0` open fails. A `1.1.1` reader can open the same history.

## Technical Plan

### Open a dataframe by key

Replace `DataFrame<O, TimeIndex>` with `DataFrame`. The caller supplies a
namespace, name and version as separate values. The same application can
use a known layout or discover the columns through the opened frame.

```text
Importer                                         Reader
row schema + key + optional epoch                key alone
                  |                                  |
                  +---------- Store::openDF ---------+
                                   |
                         queue on owning shard
                                   |
                        Zdb dataframe catalog
                  version, factory, epoch, start rows
                                   |
                      series in declaration order
                      /            |            \
                 TimeSeries    float series    fixed series
                      \            |            /
                           shared DataFrame
                           /              \
               row -> bound writer     selected indexes
                                       /              \
                                column buffers     row views
                                        \             /
                                        bound objects
```

Use these operations on [Store](../../../zdf/src/ZdfStore.hh) and
[DataFrame](../../../zdf/src/Zdf.hh). The argument lists describe the
interface. All open paths retain the existing asynchronous completion
with a frame reference on success and an empty reference on failure.

| Operation | Behavior |
| --- | --- |
| `openDF(key, ready)` | Find only. Require the catalog and every declared series. |
| `openDF(key, schema, mode, epoch, ready)` | Check a complete native schema, compiled tuple schema or finished factory. Only create-if-missing may add a catalog or absent series. The epoch is optional. |
| `factory()`, `schema()`, `version()`, `epoch()`, `shard()` | Borrow the frame-owned factory or its base schema view and inspect the stored version, effective time origin and owner. |
| `start(index)` | Return the frame offset of physical value zero for that series. |
| `seriesIndex(id)`, `series(index)` | Resolve a stored field once and obtain its typed series for direct access. An unknown or ignored field has no series index. |
| `bind(rowSchema)` | Bind a full row in stored series order. Pass the saved `factory()` for the default runtime representation. |
| `bindTime(rowSchema, index)` | Map the declared primary time series to callback metadata. Supply its provider when claiming a writer. |
| `project(rowSchema)` | Bind a read-only subset by field ID in the destination's series order. |
| `binding.write(ready, error)`, `binding.write(provider, ready, error)` | Claim all columns. The provider overload serves an external time binding. Both writers accept `write(row)`. |
| `binding.read`, `binding.follow` and their indexed variants | Deliver objects using the bound schema. Keep the same offset, search, error and cancellation rules as column selections. |
| `read`, `readBy`, `readTime` | Read a selection starting at an offset, indexed value or primary timestamp. |
| `follow`, `followBy`, `followTime` | Start a subscription with the corresponding starting rule. |

### Persist the frame and isolate its columns

Add a Zdf-owned catalog table in [ZdfSchema.hh](../../../zdf/src/ZdfSchema.hh).
Use namespace, name and major as the composite primary key. Store the
full version, current finished factory as native Zf text, effective epoch
and ordered starting rows in the same record. Initially all starts are
zero. Register, initialize and release the table alongside the five
existing tables in [ZdfStore.cc](../../../zdf/src/ZdfStore.cc). Keep the
existing numeric series IDs and block tables.

Derive each component name from a reserved prefix, the primary key and the
zero-based series position. Encode the lengths of the variable strings
so punctuation inside a name cannot change the split. Use the same
encoding for every retry. Reject the prefix at both standalone open
entry points. Direct access through an opened frame remains available.
Check lengths before narrowing or copying into a bounded key. Reject
any component name over [48 bytes](../../../zdb/src/ZdbTypes.hh#L53-L56),
any collision or a catalog record too large for Zdb before the first
insert. Never truncate a key.

Route the primary key to one logical shard using a stable hash and the
configured shard count. Exclude minor and patch from routing, component
names and queue identity so upgrades reach the same data. Keep the mapping
and shard count stable across restarts, as required by
[Zdb](../../../zdb/README.md#tables-rows-and-shard-ownership). The catalog,
all components and their callbacks share that owner. Standalone series
retain their existing shard argument.

### Serialize opens and recover interrupted creation

Extend the existing per-shard open queue to cover every open for the key,
including find-only opens and frames without time columns. Leave unrelated
keys free to proceed. Hold the key through validation, inserts and opening
the component indexes. Release it on every exit and complete each request
once. A waiting request checks its own schema and mode when it runs.

1. Look up the catalog. On a hit, restore the factory into frame-owned
   storage using [native Zf scan](../../../zf/README.md#tuple-schemas-and-vector-ownership).
   Require complete input consumption, a finished root and a valid series
   list. Fail on malformed text or a load exception. Never replace damaged
   metadata with a caller's factory.
2. On a miss, fail a find-only request. For creation, validate the input,
   build the portable definition described below, print the finished
   factory and check the encoded record size. Use an
   explicit epoch if provided, including Unix zero. Otherwise take the
   earliest effective time-field default, using `DefltEpoch()` for an
   unspecified default. Check that the chosen time origin survives storage
   and retrieval. A frame without time fields needs no time conversion.
3. Apply the version rules in question 4 to any existing record. Validate
   any supplied schema against the stored series list. Inspect every
   component before inserting anything. Reject a conflicting time origin,
   an unexpected series at a reserved key, or components without a catalog.
   A find-only open fails on any missing component. A compatible create
   uses the stored epoch even if the caller supplied a different one.
4. Insert a new catalog or commit the startup upgrade described below
   before creating any absent components, in order.
   Stop on failure and retain completed inserts. A retry repeats the lookup
   and checks. It reuses IDs and values and leaves freshly created series
   empty. Local commits provide no cross-record crash guarantee.
5. Share the live series, writer claims and follower list across opens of
   the same key. A second handle must see a busy writer and receive rows
   appended through the first. Keep active state alive through direct
   series use and outstanding callbacks. Remove idle entries on the owner
   shard when the last user releases them. Avoid a permanent frame cache.

Use the existing Zdf diagnostic path for a missing component or an
incompatible schema. For a mismatch, report the frame key, first differing
position, field ID, property and expected and supplied values. Database
failure uses the application lifecycle described in question 3.

### Add series at startup

For a higher minor, validate every existing descriptor in order, including
type, codec, precision, indexes and map meanings. Require a complete,
aligned prior frame before extending it. If setup or a write was
interrupted, finish the previous setup or repair the short series first.
Use the saved epoch, including for added time series. Choose and retain
the default epoch at initial creation even for a frame with no time fields
so a future time column has a defined origin.

Read the next logical row from the existing series. Keep all earlier
starts and assign that next row to every added series. Check the new
names, catalog size and factory round trip before mutation. Commit the
new version, factory and starts together in the existing catalog row.
Create the new components empty. If creation stops there, a compatible
retry uses the saved starts even if some new components already exist.
Never recompute a boundary from a partially completed upgrade.

The start row is permanent. A later upgrade can introduce another group
at a different row. Recreating a missing component preserves its original
start. Missing values after that start require the same manual repair
as an interrupted append. An older minor cannot reopen the upgraded
catalog, even while a retry is needed.

### Compare the stored series and the supplied schema

Walk the finished [`ZfVSchema`](../../../zf/src/ZfStruct.hh#L4491-L4533)
in declaration order. Keep only fields marked `Series`. Require at least
one and reject unsupported series types or ambiguous primary time roles.
The ordered list supplies the index, field ID, effective type and codec,
precision, index roles and enum or flag mappings. Compare names and numeric
meanings in those mappings. Use the same list for comparison and access.
Schema lookup returns a field slot, so map it to a series position before
giving it to a reader.

Compare these descriptors directly on ordinary opens, including opens
that reuse active state. Never build a temporary factory just to compare
schemas. On creation or upgrade use a supplied finished factory directly.
For a native or compiled tuple schema, convert the full field span with
`ZfMkFactory(schema->fields)` and call `finish()`. The typed builder
`ZfMkFactory<X, Facet>()` can also supply the definition for the same
facet. Preserve non-series metadata. Before any mutation, save and
restore the definition and compare its series descriptors with the
source. The catalog stores portable metadata only.

| Input | Stored representation and column read type |
| --- | --- |
| Signed and unsigned integers through 64 bits | Existing signed mantissa limits, returned as `ZuFixed` |
| Fixed and decimal | Mantissa at the effective decimal precision, returned as `ZuFixed` |
| Floating point | Existing Chimp codec, returned as `double` |
| Time | Delta-coded nanoseconds from the stored epoch, returned as `ZuFixed` with nine decimal places |

Keep plain, delta and double-delta integer codecs. Reject conflicting
codec settings. Only a stored `Time` field marked `Index` can be primary.
With none, time-based operations fail while ordinary reads remain available.
Preserve null handling, including the existing end-of-history sentinels
for `seek` and `find`.

### Bind each row layout once

Keep bindings local to their users. A binding retains the shared frame,
the actual row schema and one entry per mapped series. Each entry holds
the series index, original field slot, field descriptor and conversions.
The shared frame never adopts a caller's row layout.

| Row schema | Object | Schema owner |
| --- | --- | --- |
| `ZfSchema<X, Facet>::instance()` | Native `X` | Schema singleton |
| `ZfSchema<ZfTuple<X, Facet>>::instance()` | Compiled `ZfTuple<X, Facet>` | Tuple schema singleton |
| `df->factory()` | Runtime `ZfAnyTuple` | Shared frame |
| Application's finished `ZfFactory` | Runtime `ZfAnyTuple` | Application |

For example, two readers of the same two-column frame can bind independently.

```cpp
auto native = df->bind(ZfSchema<X>::instance());
auto runtime = df->bind(df->factory());
```

Use `Schema::Object` in a thin typed wrapper. Native writers accept
`const X &` and native readers deliver `const X &`. Only tuples have a
`row.schema` member. Check it against the bound schema before field access.
For erased access, pair the object pointer with its actual schema and
require identity with the binding. Derive the schema from the concrete
pointer before erasure. Never apply one layout's accessors to another
layout, even if the series match.

A full binding requires an exact series match in order. For an explicit
projection, resolve each requested field by ID once and check its storage
properties. Reject missing or repeated destinations. Validate getters
when claiming a writer and setters before starting a read or subscription.
A computed field can supply a write even when it cannot receive a value.
Leave ignored fields at their constructed defaults.

Return an empty binding on a layout mismatch and report the first
difference through the frame diagnostic path. Reject invalid writer
inputs through the writer error callback before taking any claims.
Reject invalid object reads through their completion callback. For
an invalid subscription, return the control handle first, then post
one error on its owner shard without issuing any reads.

The frame owns its restored factory and nested schemas. Keep application
factories and manually registered schemas at stable addresses through
the last open, binding, callback and row that borrows them. Retain frame
state while a binding or a row allocated through its factory survives.

### Bind an external timestamp

Create or open with the complete declared schema. For `bindTime`, resolve
the primary time index once. Compare the remaining columns with the
native series in order, skipping exactly that index. Reject an absent or
non-primary index, a duplicate source for time or any other missing field.
The provider belongs to the writer. It receives the row and returns a
`ZuTime` once per attempted write after the binding check. Validate it
with the other fields before advancing any tail. Never choose a clock
implicitly. An ordinary binding reads its timestamps from row fields.

Include the time column in the aligned selection for a `bindTime` reader.
Deliver the reconstructed timestamp beside the object on both replay and
live paths. Never invoke the provider when reading. A key-only caller can
bind the complete saved factory and see the timestamp as an ordinary field.

### Deliver objects from the existing read path

Use the same joined columns and live row values as the selection API.
After a complete row is available, construct the destination through the
bound schema, convert values back to their declared types and call the
bound setters. Restore timestamps using the saved epoch. Preserve the
column and row-view APIs for consumers that require no object.

Construct borrowed objects with [`ZfLocal`](../../../zf/README.md#tuple-schemas-and-vector-ownership)
inside the delivery scope. Each nested delivery gets a fresh object.
The reference expires on callback return. For an owning result, pair
`schema->alloc()` with `schema->free()` and retain the schema owner
through destruction. Never keep stack storage across asynchronous work.

For a historical prefix, use null `ZuFixed` or NaN where representable.
For other destinations, including an external timestamp, require a
validity mask when the requested range can include such a prefix.
Reject an unmasked request before object delivery. In masked delivery,
clear the bit for each absent value and skip its setter or time conversion.
Index bits by selection position, including any external time column
at its catalog position for a full binding. Set each bit for a present
row position. Determine historical absence from the logical offset
and column start, never by inspecting a stored value.
A default zero alone cannot distinguish an absent value from a real zero.
Keep stored null and direct-reader end markers unchanged.

### Append and repair

On the owner shard, compare all logical next offsets before claiming any writer.
Report the differing field and offsets through the existing error path.
Keep the current busy result of `false` without callbacks for contention.
Claim every series in order before starting preparation. Release earlier
claims if a later one is busy. Account for both inline completion and
asynchronous block loads. Deliver a ready writer only after all are ready.

Before appending any column of each row, convert the row into reusable writer
storage. Use [`TimeSeries::timeOffset`](../../../zdf/src/ZdfSeries.hh#L1211-L1223)
for every timestamp. A conversion failure leaves all tails unchanged.
Append sequentially with the existing series writers. On failure, stop
the writer, report the field and offset once and suppress the dataframe
notification. Earlier series may already have advanced. On success,
notify followers only after the last column. Keep delivered values stable
if a callback writes another row before returning.

For manual repair, subtract the series start from the target frame offset
to determine the required physical count. Write only the missing suffix
through each shorter series. Preserve its precision, epoch
and any ordering required for lookup. Stop those writers before requesting
a new dataframe writer. Use the existing follower `notify()` control to
forward direct writes. Recheck the common range before delivering rows.
If the caller lacks the original values, the frame remains readable over
the common range and ordinary writes remain blocked.

### Read and follow an ordered selection

A known-schema reader supplies its expected indexes and typed spans. A
discovering reader walks the schema, resolves the selected IDs and builds
the same list. Each entry pairs a series index with a writable span of
`ZuFixed` or `double`. Validate the full selection, types and buffers
before starting any read. Keep the memory borrowed until the single
completion callback. Selection order determines output order.

Direct series operations use physical offsets. Dataframe operations use
logical row offsets. For a series starting at row `s`, the next logical
row is `s + count()`. A physical head of zero permits reads from frame
row zero, including the null prefix. If a purge has advanced the physical
head, the retained head is `s + firstOffset()`. Never turn purged values
into nulls.

Start at the later of the requested offset and the largest selected
retained head. Stop at the smallest selected logical end or the shortest
destination capacity, whichever runs out first. An empty intersection
returns zero values. Preserve `MaxOffset` as the current end.
Fill the part before each start with a null `ZuFixed` or floating-point
NaN. For the remainder subtract the start, read the physical series into
the remaining span and translate the result back to frame offsets. A
range entirely before a column starts needs no series I/O. Historical
nulls count toward `filled` and advance `next`.
Reuse the range join in [Zdf.hh](../../../zdf/src/Zdf.hh#L485-L562).
Wait for every started read. Return one `ReadRange` with `filled` and
`next` only if all ranges agree, otherwise return the error. Discard
partial buffer contents on error.

For ordered lookup, validate the index role and key type before the search.
Search only stored values with the existing lower-bound search. Add the
index's start to the physical result, including its no-match end. The
caller maintains nondecreasing order. Preserve the current retention and
epoch boundary rules.
The search column can be outside the returned selection.

For subscriptions, copy the selection at setup. Replay through the same
logical read path, including nulls. Row delivery and the separate
`caughtUp()` callback distinguish missing values from the end of history.
Keep [direct series callbacks](../../../zdf/src/ZdfSeries.hh#L1441-L1465)
on physical values so their existing end markers remain unambiguous.
Return the control handle before starting callbacks. Reuse the
[follower](../../../zdf/src/Zdf.hh#L575-L745)
with space for 32 values per selected column. Replay the retained range,
advance the next offset before each callback and signal caught-up once.
Each callback receives a borrowed row view with typed access by selection
position, valid through that callback. A following reader at the exact
next offset can consume a completed append directly. During replay, pause
or a pending load, extend the known end and resume at the saved offset.
Skip purged offsets. Never deliver the same offset twice.

Stop detaches the follower immediately, including from inside a callback.
Complete stop after outstanding lookups, reads and deliveries settle.
Release temporary buffers and references at that point.

### Application lifecycle and callers

Keep the [Zdb activation contract](../../../zdb/README.md#replication-and-activation).
The application admits work while active. On deactivation it stops new
requests, stops its readers and writers and drains outstanding work before
releasing the store. A late completion must not restart application work.
The [lookup](../../../zdb/src/Zdb.cc#L2154-L2181) and
[scan](../../../zdb/src/Zdb.hh#L2408-L2427) callbacks have different timing
relative to deactivation. Their empty results alone do not diagnose a
backend error. Keep failure notification in Zdb and test application
shutdown with outstanding work.

Update [zdfimport.cc](../../../zdf/example/zdfimport.cc) to write `event`
and `source` in one tuple, with only `event` indexed. Update
[zdfprojection.cc](../../../zdf/example/zdfprojection.cc) to select by
index and receive a mixed row. Migrate the [Zdf tests](../../../zdf/test/README.md)
and [public guide](../../../zdf/README.md) with the API. No codec format,
network protocol, thread pool or timer changes are required.

## Alternatives Considered

### Keep the templated dataframe behind a runtime adapter

An adapter could reuse the existing typed writers and readers for layouts
already compiled into the application.

**Rejected by author:** Each new layout would still need a compiled row
type. An importer has to handle a schema it first sees when it opens a file.

### Compare the entire serialized factory

Comparing the saved bytes would make an exact match easy to detect.

**Rejected by author:** Adding an ignored field or changing a display
format can change the text without changing any stored column. A writer
with either change can still supply every series in the original order.

### Compare an unordered set of field IDs

Matching by ID would let writers supply stored columns in any order.

**Rejected by author:** Swapping `price` and `quantity` preserves the set
of IDs but changes what a cached series index means. IDs alone also miss
changes to precision, codec and index roles. Comparing the ordered series
keeps indexes stable while allowing ignored tuple fields to move.

### Keep the automatic `_time` column

Zdf could continue recording ingestion time for applications that omit
it from their input.

**Rejected by author:** The saved factory would omit a stored column.
Reopening would require a separate rule to reconstruct it and shift
every declared series index. Applications can declare the time series
and bind it to a field or to an explicit provider as in question 6.

### Tighten null handling during migration

Rejecting nullable schemas or reserved values could prevent some data
values from being confused with end-of-history signals.

**Rejected by author:** New checks would change which schemas or values
existing callers can use. Changing null handling also requires a decision
about the `seek` and `find` callbacks. This migration preserves those rules.

### Track interrupted creation with a pending state or recovery saga

A pending marker could record unfinished setup. A recovery saga could
also track and resume individual creation steps.

**Rejected by author:** Both require extra state and recovery rules.
The stored factory already lists every required series. A compatible
create can find the absent ones and create just those. A find-only open
can report an incomplete frame without changing it.

### Add a dedicated repair operation

A repair call could check an expected offset and limit writes to the
missing suffix of a short series.

**Rejected by author:** The caller already has to identify the missing
values and can append them with the existing series writer. Checking all
next offsets when granting a dataframe writer prevents ordinary writes
from resuming too early. The caller remains responsible for stopping the
repair at the intended offset.

### Join independent subscriptions in each application

Applications could reuse the existing series subscriptions and buffer
values until all selected columns reach the same offset.

**Rejected by author:** Every caller would need to handle partial writes,
different retention windows and new arrivals during replay. A shared
dataframe follower can track the next common offset once per selection
and deliver each complete row once.

### Change Zdb query callbacks to report database failure

Adding checked queries or changing the existing callbacks would let an
individual open distinguish a backend error from an empty result.

**Rejected by author:** The application must already handle database
failure through `downFn(db, true)` and stop all Zdf work. A second error
path would duplicate that responsibility. Changing the current callbacks
would also affect unrelated Zdb callers.

## Detailed Implementation Plan

Work through the list in order on the current branch. Each milestone ends
with a working path from application input to an observable result. Keep
the first two builds limited to the targets named below. Removing the
template breaks callers that the later steps migrate. Do not add shims,
disable tests or merge an intermediate state as a finished migration.

Use the existing Clang Debug build in `build/clang-debug`, selected by
`build/.z-build-dir`. Batch changes before each incremental build. Follow
the [build and test constraints](../../../skills/build-and-test/SKILL.md)
and [test guide](../../../docs/testing.md#build-and-run). At **each**
milestone, verify the changed files with `scripts/zverify` and inspect
the diff against the [project constraints](../../../skills/project-constraints/SKILL.md),
[engineering guidelines](../../../docs/guidelines.md),
[C++ rules](../../../docs/cpp.md) and [naming rules](../../../docs/style.md).
Review ownership, callback lifetime, allocation and shard access against
the [framework](../../../docs/framework.md) and
[I/O rules](../../../docs/io.md#lifetime). Fix findings and rerun affected
checks before advancing.

### Milestone 1 · Create, write and reopen by key

**Prepare the Zf conversion used by steps 4 and 5.** In
[`zf/src/ZfTuple.hh`](../../../zf/src/ZfTuple.hh), declare the exported
`ZfFactory ZfMkFactory(ZfVFieldSpan fields)` before its templated caller.
Implement it in [`zf/src/ZfTuple.cc`](../../../zf/src/ZfTuple.cc).
Construct the factory locally. Iterate fields by their original slot
and dispatch on runtime type codes and properties. Keep the typed
builder for facet-specific information unavailable from a span. Both
paths return an extensible factory. Call `finish()` after adding any
extra fields and before publishing, saving or allocating.

Use `addType` and `addField` to install runtime tuple accessors. Keep
field IDs, names, keys, ordering, precision, defaults, ranges, formats,
series roles and enum and flag meanings. Copy constants using
`Field::constants(*src, slot)`. Own metadata borrowed from a transient
source. In [`zf/src/ZfFactoryData.cc`](../../../zf/src/ZfFactoryData.cc),
share format and nested schema conversion logic with the span builder
through `ZfFactory` helpers declared in `ZfTuple.hh`. Never copy an omission
predicate or getter that casts its input to a native type. Obtain each
nested schema through its field metadata. Build it once per conversion
and finish it before registering it. Throw `ZeException` for unavailable
or cyclic nested schemas before writing the catalog. Keep the existing
serialized format.

Extend [`zf/test/ZfTupleTest.cc`](../../../zf/test/ZfTupleTest.cc).
Compare typed and span builders for the same facet, including renamed
and computed fields, defaults, enum and flag maps and nested records.
Extend the result before finishing. After destroying a temporary source,
allocate, set, print, scan and free runtime rows through the new factory.
Check rejection of unsupported nested schemas and a save/load round trip.
Document both paths in [`zf/README.md`](../../../zf/README.md).

1. **Define the stored identity.** Modify
   [ZdfTypes.hh](../../../zdf/src/ZdfTypes.hh) to define the owned frame
   key, the find-only and create-if-missing modes, and a series index.
   Use [ZuSemVer](../../../zu/src/ZuSemVer.hh) for the request. Store
   its packed value as `UInt64` without narrowing. Reject bit 63 before
   constructing a version from stored bytes, since the constructor masks it
   off. Validate external numeric components before construction because
   [numeric inputs are masked](../../zu/020_semver_64/index.md). For text,
   require a nonzero scan consuming the entire input. Round-trip `0.0.0`,
   `1.0.0` and `2097151.2097151.2097151` through the catalog. Check for
   truncation by comparing the full packed value after reopening.
   Keep the key fields separate in [ZdfSchema.hh](../../../zdf/src/ZdfSchema.hh).
   Declare `DB::Frame` with namespace, name and major in primary key 0.
   Store the accepted full version, factory text and one starting row per
   series (`UInt64Vec`) as mutable fields for startup upgrades. Keep the
   `ZuDateTime` epoch stable. Use the same reflected table declaration
   and derived Zdb row types as its neighbors.
   Use an owned, heap-tagged string for factory text. Keep the existing
   fixed, floating-point and block records unchanged.

2. **Register the catalog.** Modify
   [ZdfStore.cc](../../../zdf/src/ZdfStore.cc) to define the native and
   FlatBuffers reflection for the new row, register `zdf.frame` in
   `dbCf`, initialize its table and release it in `final`. Add the table
   reference and runtime open declarations to
   [ZdfStore.hh](../../../zdf/src/ZdfStore.hh). Keep the startup search
   for the greatest numeric series ID across both series tables. The
   catalog does not consume a series ID. Keep the existing Zdb, Zf and
   Zfb dependencies. Zdb derives the table schema from the row declaration.

3. **Make naming and routing repeatable.** In `ZdfStore.cc`, format a
   canonical frame key with the reserved prefix `@df/`, each string's
   decimal byte length followed by a colon and its bytes, then a slash
   and the major.
   For namespace `foo`, name `bar` and version `1.1.0`, use
   `@df/3:foo3:bar/1`.
   Append a slash and the decimal series index only for component lookup.
   Use Z string formatting. Hash the frame part with
   [`ZuCharSpanHash`](../../../zu/src/ZuHash.hh#L262-L327) and mask by
   the shard count minus one. Test known byte strings and shard results
   to catch mapping changes. Compare all three identity fields in
   the queue and catalog.
   Check the longest component name against `IDSize_` and the encoded
   record including overhead against the
   [Zdb buffer limit](../../../zdb/src/ZdbBuf.hh#L32-L36) before inserts.
   Reject `@df/` in the two public standalone open paths. Keep the
   internal component open path private.

4. **Compile the ordered series list once per schema.** Replace the
   field packs, synthetic time field and template-specific aliases in
   [Zdf.hh](../../../zdf/src/Zdf.hh) with the exported runtime frame,
   its writer and column descriptors. Create `../../../zdf/src/Zdf.cc`
   for their non-template definitions and add it to `SOURCES` in
   [src/CMakeLists.txt](../../../zdf/src/CMakeLists.txt) so the library
   owns this code. Update the forward declaration and friend access in
   [ZdfSeries.hh](../../../zdf/src/ZdfSeries.hh) so the frame can still
   claim and prepare individual writers.

   Use a common descriptor builder for `ZfVSchema::fields` and a
   slot-to-series map for each layout. Mark ignored slots as absent.
   Resolve an ID with `ZfVSchema::lookup` and
   translate its result before exposing the index. Each descriptor records
   the source slot, field metadata and effective storage properties. Bind
   the matching `Decoder`, single or double delta decoder, `FloatDecoder`
   or `TimeSeries` once. Keep typed series references in a `ZuUnion`.
   Use the bound operations for direct access, reads and writer setup.
   Keep bound accessors out of the shared catalog descriptors. In
   `Zdf.hh`, infer `Schema::Object` from the concrete pointer passed
   to `bind`. Forward row operations to one implementation in `Zdf.cc`.
   Keep separate overloads for a supplied factory and a general schema
   so the Store never downcasts an arbitrary schema to `ZfFactory`.
   Start with one numeric series, then support native and runtime
   objects and the time fixtures in step 7. Implement whole-row
   validation, two-column `readTime`, `followTime`, replay and live
   delivery for these fixtures before the first handoff. Steps 10
   and 16 extend these paths to additional types and projections.
   Use the frame's first series for `count()` as today. Compute
   projection bounds and writer alignment from all relevant series.

5. **Finish each open on its owner shard.** In `ZdfStore.hh` and
   `ZdfStore.cc`, replace the recursive compile-time field walk with a
   per-request cursor through the descriptors. Use the existing per-key
   waiters for all modes. Keep the key and asynchronous state alive
   through completion. Use one exit path to release the claim and post
   the next request on success, rejection or failure. Avoid unbounded
   recursion when cached lookups complete inline.

   Load native text into a fresh factory at its final address. Catch
   `ZeException`, reject partial scans and check the finished state
   [saved by Zf](../../../zf/src/ZfFactoryData.cc#L265). Compare each
   supplied schema directly with the stored descriptors on a hit.
   For a new frame or upgrade, obtain the finished portable factory
   as specified in [schema comparison](#compare-the-stored-series-and-the-supplied-schema).
   Verify the restored descriptors before mutation. Read each time
   default through the field's constant getter with its original slot.
   Check the expected and opposite series tables for every reserved
   name before writes.
   Reject orphans, opposite-table hits and conflicting epochs. Complete
   validation before saving the catalog and creating missing series. On a reopen
   without an upgrade, retain the factory, epoch, IDs and data.

6. **Share active state without retaining idle frames.** Keep one active
   entry per key on its shard alongside the open queue. Each returned
   frame handle retains the shared state. Direct series access must keep
   its owning frame alive for the duration of the borrow. Hold the frame
   through callbacks, bindings, active writers, pending reads and owned
   rows that borrow the saved factory. On the last handle
   release, retire its use on the owner shard. Erase the entry only when
   no uses, opens or waiters remain. Do not leave a strong reference from
   the entry back to an application handle. Drain pending releases before
   `Store::final`. Use tagged `ZmHeap` objects, `ZmRef`, `ZmFn` and
   heap-tagged `ZtArray` storage for work that crosses callbacks.

7. **Prove persistence and retry behavior.** Modify
   [ZdfTestCf.hh](../../../zdf/test/ZdfTestCf.hh) so the fixture can
   exercise multiple logical shards while retaining its single-shard
   default. In [ZdfStoreTest.cc](../../../zdf/test/ZdfStoreTest.cc)
   replace the templated open helpers and hardcoded shard-zero dispatch.
   Migrate all cases in this executable together. Start with a scalar,
   then carry the two time columns through the same runtime writer,
   read and follow paths so the time tests still build. Use the existing
   seed and reopen modes. Seed a single numeric column, close its writer
   and exit. The reopen process receives just the key
   and checks the saved field ID, type, index zero and values. Build
   factories both manually and through `ZfMkFactory` followed by `finish()`.

   In the same persistent fixture, use a separate key to seed native
   `X{1.0, 2.0}` through `ZfSchema<X>::instance()`. Reopen by key alone,
   inspect `foo` and `bar`, read a `ZfAnyTuple` and append another tuple.
   Add a third process mode `native_reopen` that reads both rows as `X`
   and checks the same series IDs, offsets and catalog bytes. Also create
   a frame from a manually finished factory and read it as native `X`.
   Verify a compiled `ZfTuple<X>` uses its own schema. Reject a width
   change on a fresh open and while a compatible handle remains active.

   Verify that a declared indexed time field survives native save and load.
   Replace synthetic event time with an explicit first field. Preserve the
   explicit Unix zero and earliest default cases. Replace the old
   `epochOnReopen` extension with a rejected same-minor change. Require
   one winner for conflicting layouts in `concurrentEpoch`. In `timeFloor`,
   a bad second timestamp must leave both counts at one. Keep the
   duplicate-time lower bound, rollover and live checks in `sourceTimestamps`.

   Exercise independent majors 0 and 1, separators in names, the exact byte limit
   and one byte over, reserved names, oversized records, corrupt text and
   unfinished factories. Queue competing compatible and incompatible
   creates with and without time fields. Check that unrelated opens finish
   while the first key waits. Seed interrupted states through the fixture
   tables after the catalog alone and after one populated series. Compare
   catalog bytes, IDs, epochs, counts and values before and after find-only
   and incompatible attempts. A compatible retry creates each missing
   series once. A later find-only open must succeed.

8. **First handoff.** Build the initial targets with
   `cmake --build build/clang-debug --target ZfTupleTest ZdfStoreTest ZuSemVerTest ZdbSL`.
   Run [ZfTupleTest](../../../zf/test/README.md), the version test and
   the memory store test from `build/clang-debug/bin`. Using the
   [SQLite environment](../../../zdf/test/README.md), run `ZdfStoreTest -q`
   in three processes on one fresh database with `ZDF_TEST_PERSISTENCE`
   set to `seed`, `reopen` and `native_reopen` in order. Require all
   three to pass with no source schema provided to the second. Record
   the key, differing field, property and both values for each mismatch.
   Verify one callback per open and no leftover waiters after failed opens.

### Milestone 2 · Upgrade between runs and write compatible layouts

9. **Extend the stored schema.** In `ZdfStore.cc`, check the packed
   version against the key's major and apply question 4 before collecting
   any inserts. Check that the starts vector has one entry per series,
   begins at zero and never decreases. Reject an invalid start, an offset
   sum that would reach the reserved `MaxOffset`, or a mismatched version.
   A supplied find-only schema must describe the series actually stored.
   It cannot declare future columns. A matching patch open never rewrites
   the catalog. An older minor fails even when no schema is supplied.

   On an upgrade, finish loading every old block index before measuring
   the common end. Verify the old ordered prefix, preflight all new keys
   and validate the larger record. Use the existing Zdb row update to
   replace the version, native factory text and starts together. Check the
   update callback before committing. Leave existing series rows alone.
   On retry, use the recorded starts from the committed row. A missing
   component with a nonzero start still begins at that recorded boundary.

10. **Bind and validate each writer.** In `Zdf.hh` and `Zdf.cc`, build
    one input binding per series. Use the input field's
    [typed getter](../../../zf/src/ZfStruct.hh#L925-L936) with its original
    layout slot. Implement the [row binding rules](#bind-each-row-layout-once)
    for native objects, compiled tuples and runtime tuples. Only inspect
    `row.schema` for tuples. Validate erased schema identity before access.
    For `bindTime`, keep the provider with the writer, invoke it once
    and place its converted value at the declared primary index. Reject
    invalid time bindings before claiming writers. Reject invalid
    provider values before appending any field.
    Compare normalized enum names and values and flag names and bit
    positions. Time always uses nine places and the time decoder. For
    fixed and decimal values use the effective declared scale, defaulting
    to zero. Floating-point presentation precision does not alter Chimp
    encoding. Validate conversions and integer bounds under existing
    series rules before advancing any column.

    Claim the writers in index order only after the logical ends agree.
    If a claim fails, release earlier claims without invoking callbacks. Initialize
    the pending count before preparation can complete inline. On error,
    stop all acquired writers and signal one error. Ignore late ready
    results after cancellation. Reuse converted values for notification.
    Preserve a row under delivery across a nested append using scoped
    [scratch storage](../../../docs/framework.md#storage-and-lifetime).
    Keep the append path free of ID lookup, object copies and per-row
    heap allocation. Account separately for object construction requested
    by subscribers. Wait for the series stop callbacks before releasing the
    frame at shutdown.

11. **Read across a column's starting row.** In `Zdf.cc`, give the
    ordered read one logical interval. Split each destination at its
    start, clamp the null prefix to the requested length and issue only
    the nonempty physical reads. Count completed null-only spans in the
    same join as asynchronous reads. Check both the returned physical
    length and the translated next offset. Keep the null fixed-point
    value and NaN in output memory only. Never encode a null time offset,
    call the timestamp conversion on a null, or allocate a buffer as
    large as the entire history. Map each indexed search result back to
    the same frame coordinate system.

12. **Test changes across process boundaries.** Extend `ZdfStoreTest.cc`
    with separate fixture modes for the following sequence. Start a
    fresh process for each row on one disposable SQLite database. Keep
    the original seed and reopen checks. No process changes its frame
    version while running.

    | Fixture mode | Version | Required observation |
    | --- | --- | --- |
    | `base` | `1.0.0` | Write 100 rows. Save known prices and check the original series IDs and epoch. |
    | `extend` | `1.1.0` | Add `quantity` at 100. Verify the two historical nulls and the real value in the three-row example. |
    | `stale` | `1.0.0` | Both open modes fail and leave the catalog and data unchanged. |
    | `patch` | `1.1.1` | Open the matching layout and append another row. An extra series at this patch fails. |
    | `prior_patch` | `1.1.0` | Read all 102 rows with the same starts and IDs. |
    | `extend_again` | `1.2.0` | Add a floating-point series at 102. Check its NaN prefix and the unchanged quantity start at 100. |
    | `new_major` | `2.0.0` | Use an incompatible layout with separate IDs. |
    | `check_major` | `1.2.0` | Confirm the original history and starts `[0, 0, 100, 102]` survived the independent major. |

    Pass each mode in `ZDF_TEST_PERSISTENCE` to `ZdfStoreTest -q`.
    Also seed a catalog initially at `1.1.1` and open it at `1.1.0` to
    exercise a lower patch against a higher **stored** patch. Interrupt
    an upgrade after the catalog update and after one of two new series.
    Reopen and verify the saved boundaries survive both retries.
    Check a full batch before a start, exactly at a start, across two
    starts and after a purge. Exercise a selection containing only the
    new column and a lookup on an added index.

13. **Check compatibility and repair.** In `ZdfStoreTest.cc`, vary one
    property at a time. Cover missing, added, renamed, reordered and
    inserted series, width, sign, effective precision, codec, index role,
    primary time role, enum values and flag bits. Accept changes to ignored
    fields, formatting, defaults and ranges. Verify the saved factory
    stays byte-for-byte unchanged on ordinary opens. Write with an ignored
    field between `event` and `price`. Read back the expected quantity
    and price. Reject a tuple with a different schema pointer before
    using its slots. Accept it across bindings of the same schema.

    Use a native layout with an ignored field between two series. Verify
    the same stored order and untouched defaults on read. Confirm a
    getter-only series can supply a write and fails as an output before
    I/O. Bind unchanged `X` against a catalog declaring `event, foo, bar`.
    Check the provider call count, timestamp metadata and key-only
    three-field read. Repeat with a non-leading primary time column.
    Reject duplicate, missing and non-primary time sources, a timestamp
    before the epoch and a writer missing any other series. Verify
    unchanged counts and no notification on conversion failure.

    In [ZdfSeriesTest.cc](../../../zdf/test/ZdfSeriesTest.cc), migrate
    `FaultFrame` to the runtime factory. Retain the controlled block load,
    failure and retry tests. Check the public key, field ID and offset in
    diagnostics instead of relying on the old slash-joined storage name.
    Open the same frame twice and verify exclusive writer acquisition,
    release after cancellation, and one error on a failed last conversion.

14. **Update the importer.** In
    [zdfimport.cc](../../../zdf/example/zdfimport.cc), make the two
    declared timestamps the entire series list. Mark only `event` as
    indexed. Build and finish the factory, bind the tuple's actual schema,
    fill both slots and call the single-argument writer. Keep CSV order
    checks, explicit epoch and minimum-time discovery. Read back by
    resolved index. Cover the same two columns in the persistent fixture
    so a separate process verifies their IDs, order and timestamps.

15. **Second handoff.** Incrementally build `ZdfStoreTest`,
    `ZdfSeriesTest` and `zdfimport` together. Run both memory tests,
    the version sequence and both [CSV example modes](../../../zdf/example/README.md).
    Require identical reconstructed timestamps in each mode, unchanged
    storage on incompatible opens and unchanged counts on conversion
    failure. Verify the provider and row-field paths produce the same
    stored time offsets and read results for identical timestamps.
    A new column with zero physical values must accept the next aligned
    append immediately. A real missing suffix must still block it.

### Milestone 3 · Read and follow mixed columns

16. **Complete the runtime selection API.** In `Zdf.hh` and `Zdf.cc`,
    use an ordered span of index and typed destination pairs for reads.
    Represent each destination as a `ZuUnion` of the two writable span
    types. Expose the corresponding selection of indexes for followers.
    The row view provides a size, type and typed value by selection
    position. A view expires on callback return. Reject empty selections,
    out-of-range indexes, wrong buffer or key types and missing time
    indexes before starting loads. A zero-capacity destination returns
    an empty range. Retain the owned selection across asynchronous
    lookup. Keep caller buffers borrowed until all work settles.

    Replace field-pack dispatch in the range join and follower with the
    bound column operations. Check and translate offsets before indexing
    spans. Preserve single-column reads, typed direct series access,
    `seek`, `find`, pause, resume, stop, and explicit notification of
    direct writes. Use the existing follower control and reentrant
    dispatch traversal. Advance before delivery. While a batch is
    outstanding, extend the logical end without starting another load.
    Use the same translated read for replay and catch-up after a pause.
    Never forward a partial row through the live path.

    Use the same completed values for object reads, replay and live
    delivery. Bind the destination's [typed setter](../../../zf/src/ZfStruct.hh#L1001-L1006)
    and inverse conversion once per selected field. For example, use
    `field->set.set<ZfFieldTC::Float>(dst, slot, value)` for a double.
    Build the object only after the full row succeeds. Apply the
    [object lifetime and validity rules](#deliver-objects-from-the-existing-read-path).
    Deliver `(offset, const Object &)` for ordinary bindings and
    `(offset, eventTime, const Object &)` for external time bindings.
    In masked mode append the borrowed validity mask to the arguments.
    Keep completion, error, pause and stop on the existing control path.

17. **Exercise alignment and cancellation.** In
    [ZdfTest.cc](../../../zdf/test/ZdfTest.cc), migrate field-specific
    readers, controllers and callbacks to indexes and row views. Preserve
    busy-prefix release, mismatched buffer capacities, retention on just
    one series, reentrant append, stop during delivery and direct writer
    notifications. Force the second writer to stop mid-row. Check one
    reported failure and no partial live notification. Refuse the next
    frame writer, supply the missing value with the short series writer,
    stop it, then verify an aligned append succeeds. Repeat with a nonzero
    start and verify purging a prefix alone never blocks writes.

    In [ZdfFloatTest.cc](../../../zdf/test/ZdfFloatTest.cc), use both a
    known projection and one built by inspecting the saved schema. Read
    quantity then price in reversed index order. Exercise unequal
    capacities, type rejection before I/O, duplicate search keys,
    no match, block rollover, continuation and live delivery. In
    `ZdfStoreTest.cc`, follow across the upgrade boundary from row 98
    through a later append. Verify the nulls count as values, one
    caught-up signal and no duplicate offsets. In `ZdfSeriesTest.cc`,
    stop during a held load and release it with both success and failure.
    Require no later value callbacks and exactly one stop completion.

    In `ZdfFloatTest.cc`, follow the same key simultaneously as native
    `X` and as a runtime tuple. Compare replay and live offsets, values
    and one caught-up signal per follower. Include a reversed projection
    and a nested append. Confirm that the outer object stays unchanged.
    In `ZdfStoreTest.cc`, read across a nonzero start into both layouts.
    Distinguish historical absence from a real integer zero with the
    validity mask and reject an unmasked, unrepresentable prefix.
    Repeat for external time. In `ZdfSeriesTest.cc`, release the last
    application frame handle during a held read. Check cancellation,
    destruction through the allocating schema and release of the frame
    only after the final owned runtime row and callback have gone away.

18. **Exercise application shutdown.** In
    [zdfexample.hh](../../../zdf/example/zdfexample.hh) and the affected
    test drivers, use the existing Zdb down callback to stop admission,
    settle waiters once and drain active users before finalization.
    Reuse the memory-store fault fixture in `ZdfSeriesTest.cc` to return
    a backend error during a pending request. Verify failure reaches the
    application, late completions cannot resume its work and teardown
    finishes. Test ordinary missing data separately. Keep Zdb's public
    callbacks and failure handling unchanged.

19. **Update the projection and guides.** In
    [zdfprojection.cc](../../../zdf/example/zdfprojection.cc), resolve
    sequence, price and quantity once and follow from sequence 20.
    Check the existing two output rows in price, quantity order. Update
    [zdf/README.md](../../../zdf/README.md) for the six tables, version
    rules, binding and row lifetimes, physical and logical offsets,
    historical nulls, validity masks, indexes, failure handling and
    repair. Show native and runtime subscribers sharing one frame.
    Include an unchanged native type using an explicit time provider.
    Replace old template examples.
    Update [example/README.md](../../../zdf/example/README.md) with the
    two declared timestamps and projection output. In
    [test/README.md](../../../zdf/test/README.md), document the new
    fixture modes, environment, database reuse and expected results.
    Update [zdf/EGM.md](../../../zdf/EGM.md) and
    [src/EGM.md](../../../zdf/src/EGM.md) so future work starts with
    the runtime API, catalog, version and lifetime rules. Remove stale
    references to the synthetic field and old build manifest.

20. **Final handoff.** Use the current build tree throughout. The only
    new source file is `../../../zdf/src/Zdf.cc`. No file deletions,
    additional dependencies or changes to Zdb or Zu are planned.
    Limit Zf changes to the field-span builder, its metadata conversion,
    tests and documentation in milestone 1.
    Run these checks after the final batch of source changes.

    * Build the enabled dependents with `make`. Run `make -C zf test`
      and `make -C zdf test`. Build
      `cmake --build build/clang-debug --target zdf-examples ZdbSL`.
      Run all four examples, including the two unchanged standalone
      callers. Require all six registered Zdf tests and the documented
      example outputs to pass.
    * Repeat the persistent fixture runs with fresh databases per
      scenario. Reuse each database only for the related processes.
      Confirm no uncatalogued series are silently adopted, no older
      minor can mutate the frame and no reopened frame loses its starts.
    * In `ZdfStoreTest.cc` record time to open by key with and without
      an active frame. In `ZdfTest.cc` repeat subscribe, replay and stop
      with a fixed selection. Compare tagged heap counts after warm-up
      and after draining. Require bounded storage per subscriber, no
      accumulating live allocations and no field-ID searches per row.
      Record the build and dataset with the measurements.
    * Reserve Valgrind for corruption diagnosis and this final check.
      Run the four changed Zdf test binaries under
      `valgrind --error-exitcode=99 --leak-check=full --errors-for-leak-kinds=definite,indirect`.
      Investigate any invalid access or lost allocation. Repeat the
      persistent upgrade and the seed, reopen and native reopen modes under the
      same checks. Run `ZfTupleTest` following the
      [Zf Memcheck instructions](../../../zf/test/README.md).
    * Search the live headers, examples, guides and tests for the removed
      templated frame, synthetic field and separate timestamp argument.
      Verify the final diff and document the milestone results in
      [this phase's index](./index.md), including any checks that could
      not run. Keep this plan as the single implementation reference.

## Additional Resources

* [Concepts brief](./concepts_brief.md)
* [Scope decisions](./decisions.md)

*Drafted with EGM*
