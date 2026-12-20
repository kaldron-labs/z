# Runtime dataframe schemas in Zdf

* **Author:** hrogers-kaldron
* **Status:** Approved for implementation
* **Date:** 2026-12-14
* **Revised:** 2026-12-15 · Runtime schema and reader contracts

## Overview

An importer should be able to discover columns in a file, describe them
with a `ZfFactory`, write `ZfVTuple` rows and exit. A second process
needs only the namespace and dataframe name to inspect the schema,
read historical rows and follow new ones. It may require a minimum
version. Neither process needs a C++ row type compiled for that file.

An application that already has a reflected C++ type `X` can write and
receive `X` directly. One reader can follow the frame as `X` while another
receives runtime tuples. They share the stored columns, offsets and writer
claims. Each chooses its own representation of a row.

Zdf keeps one history per namespace and name. A database has one major
version. A later program run can add columns in a minor release. Opening
with that schema updates the catalog even if the application only reads
rows. Earlier rows remain readable with nulls in the new columns. Existing
columns retain their positions, meanings and time origin (epoch).

## The Problem

Today, [opening a dataframe](../../../zdf_db/README.md#opening-a-table)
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

* Use one runtime `DataFrame`. Save the supplied schema directly as JSON.
  Load it into the frame's `ZfFactory` and call `validate()` once before use.
  Bind each reader or writer to the `ZfVSchema` of its actual objects.
  Support native records, compiled tuples and runtime tuples. Use the
  same binding for historical and live delivery.
* Open by namespace and name with an optional minimum version. Keep the
  same key, routing and component names across releases. Isolate
  dataframe columns from standalone series.
* Apply a compatible higher-minor schema at open. Preserve earlier rows,
  series IDs and the epoch. Return nulls before each added series begins.
  A schema with the same major and minor may use any patch.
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
* Recover interrupted creation using the stored definition and existing
  series. A key-only open requires every declared series to exist.

## Non-Goals

* Parquet import and export are separate work.
* This change provides no legacy API adapter, old store migration or
  schema inference from uncatalogued series.
* Major-version migration and live schema changes are out of scope.
  Each run uses a stable application version. Existing test names,
  programs and organization need not be preserved.
* Keep stored null conventions and codec formats. Readers report the
  transition to live delivery explicitly.
* Creation does not guarantee that all records survive a crash together.
  Recreating an empty series cannot restore its historical values.

## Design Questions

### 1. How can writes resume when columns end at different offsets?

**Resolved.** Allow the frame to open. Refuse a dataframe writer while
the series have different next offsets. With 100 prices and 99 quantities,
appending to both would pair the new quantity with the previous price at
offset 99. The caller can supply the missing quantity through the existing
[series writer](../../../zdf_db/test/ZdfTest.cc#L400-L421), stop it and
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

**Resolved.** Keep the existing Zdb failure contract. For an active
application Zdb calls [`downFn(db, true)`](../../../zdb/src/Zdb.cc#L1032-L1117)
before completing the failed query. Stop Zdf admission and drain pending
work. A failed startup cannot publish success, even if the application
never became active. Keep Zdb's public callbacks unchanged. A
[shard mismatch](../../../zdb/src/Zdb.cc#L2188-L2204) is an application
programming error. Use the same shard mapping across opens and restarts.

### 4. Which version changes preserve history?

**Resolved.** Use the repository's 64-bit
[`ZuSemVer`](../../../zu/src/ZuSemVer.hh). Major occupies bits 62–42,
minor bits 41–21 and patch bits 20–0. Bit 63 stays clear. Each part
accepts 0 through 2,097,151. The following rules refine the original
[scope decisions](./decisions.md) about version identity, series count
and historical nulls.

The catalog contains one row per `(namespace, name)`. Store the full
version in that row. Each database uses a single major version. A
schema-supplied open must match the database major, including when
creating another frame. Migration between majors is out of scope.

| Request | Result |
| --- | --- |
| Key only, no version | Return the existing stored version and schema unchanged. |
| Key only, minimum version | Require `stored >= minimum` using the full version, including patch. A lower minimum from another major is valid. |
| Supplied schema, different major | Reject without changes. |
| Supplied schema, lower minor | Reject without changes. |
| Supplied schema, same minor | Require matching series, accept either patch direction and retain the saved schema and version. |
| Supplied schema, higher minor | Require the stored series as an exact ordered prefix. Save the new version, schema JSON and starts on open, even with no appends. |

A key-only request cannot create or extend a frame. For schema-supplied
opens the mode controls creation of an absent dataframe. Both modes
apply the same compatibility and upgrade rules to an existing frame.
Only an append writes a dataframe row.

Choose the application version before starting work and keep it fixed
for the run. Perform upgrades at startup. There is no live schema
replacement or negotiation between applications.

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
  it receives a `ZfVTuple` with the same two values. It writes a second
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
  and exits, a reader starts with just the namespace and name.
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

* **Given** creation stopped after saving the schema, `event` and `price`,
  a key-only open fails and leaves the frame untouched.
* **When** the application retries with the matching schema, Zdf reuses
  the saved epoch and existing series and creates an empty `quantity`.
* **Then** a key-only open succeeds even if the lengths differ. Missing
  values after a column's start still require repair.

### Add a column between runs

* **Given** version `1.0.0` wrote 100 rows of `event, price` and exited,
  the next run opens `1.1.0` with `quantity` appended. It can exit without
  writing any rows. The next process sees the new schema and an empty
  `quantity` starting at 100, then appends one row.
* **When** an upgraded reader selects `quantity, price` from offset 98,
  it receives the following rows, assuming the example prices below.

  | Frame offset | Quantity | Price |
  | --- | --- | --- |
  | 98 | null | 101.0 |
  | 99 | null | 101.5 |
  | 100 | 7 | 102.0 |

* **Then** the batch reports `filled = 3` and `next = 101`. Replay returns
  those same three rows before following new writes. Supplying the
  old `1.0.0` schema now fails. A key-only minimum of `1.0.0` succeeds.
  A minimum of `1.1.1` fails while the stored version is `1.1.0`.

## Technical Plan

### Open a dataframe by key

Replace `DataFrame<O, TimeIndex>` with `DataFrame`. The key consists of
namespace and name. Pass version constraints separately. A caller can
bind a known layout or discover columns through the opened frame.

```text
Importer                                         Reader
key + version + schema + optional epoch          key + optional minimum
                  |                                  |
                  +---------- Store::openDF ---------+
                                   |
                         queue on owning shard
                                   |
                        Zdb dataframe catalog
                     version, schema JSON, epoch, starts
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

Use these operations on [Store](../../../zdf_db/src/ZdfDBStore.hh) and
[DataFrame](../../../zdf_db/src/ZdfDBTable.hh). The argument lists describe the
interface. All open paths retain the existing asynchronous completion
with a frame reference on success and an empty reference on failure.

| Operation | Behavior |
| --- | --- |
| `openDF(key, ready)` | Return the existing frame with its saved schema. Require every declared series. |
| `openDF(key, minimum, ready)` | As above, provided `version() >= minimum`. |
| `openDF(key, version, schema, mode, epoch, ready)` | Check a complete native schema, compiled tuple schema or finished factory. Apply compatible higher minors on open. Only create-if-missing may create an absent frame. The proposed epoch is optional. |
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

Add a Zdf-owned catalog table in [ZdfSchema.hh](../../../zdf_db/src/ZdfDBSchema.hh).
Use namespace and name as the composite primary key. Store the full
version, schema JSON, effective epoch and ordered starting rows in the
same record. Initially all starts are zero. Register, initialize and
release the table alongside the five
existing tables in [ZdfStore.cc](../../../zdf_db/src/ZdfDBStore.cc). Keep the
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
configured shard count. Exclude the entire version from routing,
component names and queue identity. Keep the mapping
and shard count stable across restarts, as required by
[Zdb](../../../zdb/README.md#tables-rows-and-shard-ownership). The catalog,
all components and their callbacks share that owner. Standalone series
retain their existing shard argument.

### Serialize opens and recover interrupted creation

Extend the per-shard open queue to cover every open for the key, including
frames without time columns. Leave unrelated keys free to proceed. Hold
the key through validation, catalog updates, component creation and index
loads. Release it on every exit and complete each request once. A waiting
request checks its own arguments against the state it finds.

1. Look up the catalog. On a hit apply the [version rules](#4-which-version-changes-preserve-history).
   Reuse the active frame. On a cold open load the saved JSON into the
   frame's factory and call `factory.validate()`. Require successful
   validation, a finished factory and a valid series list. Never replace
   damaged metadata with the caller's definition.
2. On a miss require create-if-missing and a schema. Establish the epoch
   from an explicit proposal, including Unix zero, or the earliest effective
   time-field default. Use `DefltEpoch()` for an unspecified default or
   a frame without time fields. Verify the epoch survives storage.
3. Compare any supplied schema with the stored series. Inspect the expected
   and opposite series tables before mutation. Reject orphans and collisions.
   On open, check that every stored time series has the dataframe epoch.
   Log any mismatch as a fatal internal error and fail the open.
4. Create the catalog or apply a higher minor before creating the required
   empty components in order. A key-only open fails on missing components.
   A compatible schema retry uses the saved starts, creates only missing
   components and preserves completed inserts. Check each callback row and
   local commit. On failure stop, release the request and let a later retry
   look up the key afresh. Persistence proceeds asynchronously.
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

For a supplied higher minor, validate every existing descriptor in
order, including type, codec, precision, indexes and map meanings.
Require a complete, aligned prior frame before adding columns. Finish
interrupted setup or repair short series first. Added time series use
the dataframe epoch.

Read the next logical row from the existing series. Keep all earlier
starts and assign that next row to every added series. Check the new
names, catalog size and schema round trip before mutation. Commit the
new version, schema JSON and starts together on open. Keep all starts
when the minor advances without adding columns. Create new components
empty. If creation stops there, a compatible retry uses the saved
starts even if some new components already exist.
Never recompute a boundary from a partially completed upgrade.

The start row is permanent. A later upgrade can introduce another group
at a different row. Recreating a missing component preserves its original
start. Missing values after that start require the same manual repair
as an interrupted append. A caller supplying an older minor cannot
open the upgraded frame, even while a retry is needed.

### Compare the stored series and the supplied schema

Walk the finished [`ZfVSchema`](../../../zf/src/ZfStruct.hh#L4975-L4996)
in declaration order. Keep only fields marked `Series`. Require at least
one and reject unsupported series types or ambiguous primary time roles.
The ordered list supplies the index, field ID, effective type and codec,
precision, index roles and enum or flag mappings. Compare names and numeric
meanings in those mappings. Use the same list for comparison and access.
Schema lookup returns a field slot, so map it to a series position before
giving it to a reader.

Compare these descriptors directly, including on active-frame hits.
A compatibility check needs no temporary factory. For creation and
extension, [save the supplied schema directly](../../../zf/src/ZfJSON.hh#L1383-L1399).
[`ZfSchemaData`](../../../zf/src/ZfStruct.hh#L4963-L4969) reflects `enums`,
`flags`, `udts`, `types`, `fields` and `finished` directly on the JSON root.
Preserve non-series metadata and ignore presentation settings when
comparing columns.

Load the candidate JSON into the frame-owned `ZfFactory`. The decoded
fields stay pending until [`factory.validate()`](../../../zf/src/ZfSchemaData.cc#L857-L865)
consumes them. Call it once per load. Zf resolves type indexes, restores
constants and validates the nested schema DAG, including references from
ignored fields. Only successful validation replaces the live schema.
An already bound factory needs no further validation on an active-frame
hit. Keep the [compiled schema](../../../zf/src/ZfSchemaData.cc#L851-L855)
for native objects.

Require a finished factory and compare the restored series with the
source before mutation. Compare only the storage properties above because
runtime tuple fields are writable even when native fields are getter-only.

| Input | Stored representation and column read type |
| --- | --- |
| Signed and unsigned integers through 64 bits | Existing signed mantissa limits, returned as `ZuFixed` |
| Fixed and decimal | Mantissa at the effective decimal precision, returned as `ZuFixed` |
| Floating point | Existing Chimp codec, returned as `double` |
| Time | Delta-coded nanoseconds from the stored epoch, returned as `ZuFixed` with nine decimal places |

Keep plain, delta and double-delta integer codecs. Reject conflicting
codec settings. Only a stored `Time` field marked `Index` can be primary.
With none, time-based operations fail while ordinary reads remain available.
Null values are data. Both series and dataframe readers report
`caughtUp()` separately from values.

### Bind each row layout once

Keep bindings local to their users. A binding retains the shared frame,
the actual row schema and one entry per mapped series. Each entry holds
the series index, original field slot, field descriptor and conversions.
The shared frame never adopts a caller's row layout.

| Row schema | Object | Schema owner |
| --- | --- | --- |
| `ZfSchema<X, Facet>::instance()` | Native `X` | Schema singleton |
| `ZfSchema<ZfTuple<X, Facet>>::instance()` | Compiled `ZfTuple<X, Facet>` | Tuple schema singleton |
| `df->factory()` | Runtime `ZfVTuple` | Shared frame |
| Application's finished `ZfFactory` | Runtime `ZfVTuple` | Application |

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
when claiming a writer. Once per output binding check `field->writable`
on the actual destination for each selected field before issuing any
I/O. A callable setter can be a no-op on a native getter-only field.
Such a field can supply a write. Leave ignored fields at their defaults.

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
The provider belongs to the writer. Invoke it once per attempted append
after the binding check. Convert its `ZuTime` at the declared position
as the writer reaches that series. Never choose a clock implicitly.
An ordinary binding reads its timestamps from row fields.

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

Determine historical absence from the logical offset and series start.
Deliver the destination type's intrinsic null through its setter, even if
the constructor supplied a different default. Use [`ZuCmp<T>::null()`](../../../zu/src/ZuCmp.hh#L87-L184)
for integers, NaN for floating point, `ZuFixed{}` or `ZuDecimal{}` for
fixed-point values and `ZuTime{}` for timestamps, including external time.
Skip epoch conversion for an absent timestamp. A stored zero remains zero.

### Append and repair

On the owner shard, compare all logical next offsets before claiming any writer.
Report the differing field and offsets through the existing error path.
Keep the current busy result of `false` without callbacks for contention.
Claim every series in order before starting preparation. Release earlier
claims if a later one is busy. Account for both inline completion and
asynchronous block loads. Deliver a ready writer only after all are ready.

After checking the binding, visit each series once in order. Fetch,
convert and append its value immediately through the existing writer.
Use [`TimeSeries::timeOffset`](../../../zdf_db/src/ZdfDBColumn.hh#L1211-L1223)
when reaching a timestamp. Do not prevalidate or stage the whole row.
On conversion or write failure stop at that series, report the field
and offset once and suppress the partial row notification. Earlier
columns can have advanced. On success notify followers only after the
last column. Keep callback values stable across reentrant appends.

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
Reuse the range join in [Zdf.hh](../../../zdf_db/src/ZdfDBTable.hh#L485-L562).
Wait for every started read. Return one `ReadRange` with `filled` and
`next` only if all ranges agree, otherwise return the error. Discard
partial buffer contents on error.

For ordered lookup, validate the index role and key type before searching.
Search only stored values with the existing lower-bound search. Add the
index start to the physical result, including its no-match end. The
caller maintains nondecreasing order. Preserve retention and epoch
boundary rules. Keep the match status separate from the offset.

On no match return a finite range with `filled = 0` and `next` at the
captured logical index end. A subscriber signals `caughtUp()` once and
keeps the lower bound pending. On notification resume searching from
that end, respecting retention. Suppress delivery until a qualifying
value exists. Never deliver a row beyond the available search index,
even if the selection excludes it.

Dataframe `seek` includes a historical null prefix. Dataframe `find`
searches stored values. Translate seek, reposition, stop and resume
positions to logical offsets. Direct series controls use physical offsets.
For both series and dataframe subscriptions, including `seek` and `find`,
deliver `caughtUp()` once at the end of replay before live delivery.
Continue to deliver null and NaN as values. Finite reads complete via
`ReadRange`.

For subscriptions, copy the selection at setup. Return the control
handle before starting callbacks. Reuse the
[follower](../../../zdf_db/src/ZdfDBTable.hh#L575-L745)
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
Zdb processes failure before completing a failed [lookup](../../../zdb/src/Zdb.cc#L2171-L2179)
or [scan](../../../zdb/src/Zdb.hh#L2424-L2442). The terminal callback
allows the outstanding work to retire. An empty result alone cannot
distinguish exhaustion from failure. Keep failure handling in Zdb.

Update [zdfimport.cc](../../../zdf_db/example/zdfimport.cc) to write `event`
and `source` in one tuple, with only `event` indexed. Update
[zdfprojection.cc](../../../zdf_db/example/zdfprojection.cc) to select by
index and receive a mixed row. Migrate the [Zdf tests](../../../zdf/test/README.md)
and [public guide](../../../zdf/README.md) with the API. No codec format,
network protocol, thread pool or timer changes are required.

## Alternatives Considered

### Keep the templated dataframe behind a runtime adapter

An adapter could reuse the existing typed writers and readers for layouts
already compiled into the application.

**Rejected by author:** Each new layout would still need a compiled row
type. An importer has to handle a schema it first sees when it opens a file.

### Compare the entire serialized schema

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

**Rejected by author:** The saved schema would omit a stored column.
Reopening would require a separate rule to reconstruct it and shift
every declared series index. Applications can declare the time series
and bind it to a field or to an explicit provider as in question 6.

### Use data values to signal end of history

A null or NaN sentinel can mark the end of replay only when callers
cannot receive those values as data.

**Rejected by author:** Historical prefixes and stored values can
contain nulls. Use `caughtUp()` for subscriptions and the finite
range completion for batch reads.

### Track interrupted creation with a pending state or recovery saga

A pending marker could record unfinished setup. A recovery saga could
also track and resume individual creation steps.

**Rejected by author:** Both require extra state and recovery rules.
The saved schema lists every required series. A compatible retry can
create the missing ones. A key-only open reports an incomplete frame
without changing it.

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

**Use the existing Zf API.** Follow the [schema JSON contract](../../../zf/README.md#tuple-schemas-and-vector-ownership)
and [factory round trip](../../../zf/test/ZfTupleTest.cc#L1062-L1075).
For native `X`, compiled `ZfTuple<X, Facet>` and runtime `ZfVTuple`, use
the supplied `ZfVSchema *` to inspect fields and the bound schema to
allocate, populate and release that layout. A manually built factory
must be finished before use. No field-span factory builder is required.

Keep isolated memory cases under `zdf/test`. Move end-to-end SQLite
scenarios to `zdf/itest` following the [test layout rules](../../../docs/build.md#module-layout).
The existing test paths below identify coverage to migrate. Reorganize
or rename fixtures as needed, updating registrations and build commands
together.

1. **Define the stored identity.** Modify
   [ZdfTypes.hh](../../../zdf/src/ZdfTypes.hh) to define the owned
   `(namespace, name)` key, find-only and create-if-missing modes and a
   series index. Pass [ZuSemVer](../../../zu/src/ZuSemVer.hh) separately.
   A schema-supplied request carries a version. A key-only request may
   omit the minimum, including when zero is a valid version. Store
   its packed value as `UInt64` without narrowing. Reject bit 63 before
   constructing a version from stored bytes, since the constructor masks it
   off. Validate external numeric components before construction because
   [numeric inputs are masked](../../zu/020_semver_64/index.md). For text,
   require a nonzero scan consuming the entire input. Round-trip `0.0.0`,
   `1.0.0` and `2097151.2097151.2097151` in separate databases. Check
   the full packed value after reopening.
   Keep the key fields separate in [ZdfSchema.hh](../../../zdf_db/src/ZdfDBSchema.hh).
   Declare `DB::Frame` with only namespace and name in primary key 0.
   Store the full version, schema JSON and ordered starting rows
   (`UInt64Vec`) as mutable attributes. Keep the
   `ZuDateTime` epoch stable. Use the same reflected table declaration
   and derived Zdb row types as its neighbors.
   Use an owned, heap-tagged string for JSON. Keep existing fixed,
   floating-point and block records unchanged.

2. **Register the catalog.** Modify
   [ZdfStore.cc](../../../zdf_db/src/ZdfDBStore.cc) to define the native and
   FlatBuffers reflection for the new row, register `zdf.frame` in
   `dbCf`, initialize its table and release it in `final`. Add the table
   reference and runtime open declarations to
   [ZdfStore.hh](../../../zdf_db/src/ZdfDBStore.hh). Keep the startup search
   for the greatest numeric series ID across both series tables. The
   catalog does not consume a series ID. Keep the existing Zdb, Zf and
   Zfb dependencies. Zdb derives the table schema from the row declaration.
   Establish the database major from an existing catalog row at startup.
   In an empty database serialize the first creation across shards until
   the first accepted catalog insert establishes the major. Apply the
   guard to schema-supplied requests for every name. Key-only minimums
   compare directly with the full stored version.

3. **Make naming and routing repeatable.** In `ZdfStore.cc`, format a
   canonical frame key with the reserved prefix `@df/` followed by
   each string's decimal byte length, a colon and its bytes. For
   namespace `foo` and name `bar`, use `@df/3:foo3:bar`.
   Append a slash and the decimal series index only for component lookup.
   Use Z string formatting. Hash the frame part with
   [`ZuCharSpanHash`](../../../zu/src/ZuHash.hh#L262-L327) and mask by
   the shard count minus one. Test known byte strings and shard results
   to catch mapping changes. Compare both key fields in the queue and
   catalog. Changing the version must leave every name and shard unchanged.
   Check the longest component name against `IDSize_` and the encoded
   record including overhead against the
   [Zdb buffer limit](../../../zdb/src/ZdbBuf.hh#L32-L36) before inserts.
   Reject names beginning with `@df/` in the two public standalone
   open paths. Keep the internal component open path private.

4. **Compile the ordered series list once per schema.** Replace the
   field packs, synthetic time field and template-specific aliases in
   [Zdf.hh](../../../zdf_db/src/ZdfDBTable.hh) with the exported runtime frame,
   its writer and column descriptors. Create `../../../zdf/src/Zdf.cc`
   for their non-template definitions and add it to `SOURCES` in
   [src/CMakeLists.txt](../../../zdf/src/CMakeLists.txt) so the library
   owns this code. Update the forward declaration and friend access in
   [ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh) so the frame can still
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
   Accept all supplied layouts through one `ZfVSchema *` argument to the
   Store. Keep schema-specific row access in the binding. Check
   `field->writable` for selected object destinations at bind time.
   A getter-only native field can supply an input.

   Implement finite `binding.read(first, count, row, done)` in this
   milestone. Bound the requested interval by the common retained range.
   Deliver full rows using the [object lifetime rules](#deliver-objects-from-the-existing-read-path).
   Report one final `ReadRange` or error. Keep direct operations alive
   through completion. Support the numeric and time fixtures in step 7,
   including single-pass writes, two-column `readTime`, `followTime`,
   replay and live delivery. Steps 10 and 16 extend these paths to
   additional types and projections. Use the first series for `count()`
   and all relevant series for selection bounds and writer alignment.

5. **Finish each open on its owner shard.** In `ZdfStore.hh` and
   `ZdfStore.cc`, replace the recursive compile-time field walk with a
   per-request cursor through the descriptors. Use the existing per-key
   waiters for all modes. Keep the key and asynchronous state alive
   through completion. Use one exit path to release the claim and post
   the next request on success, rejection or failure. Avoid unbounded
   recursion when cached lookups complete inline.

   Compare the ordered series directly on an ordinary open. On creation
   or extension call [`ZfJSON::save(json, *schema)`](../../../zf/src/ZfJSON.hh#L1383-L1399)
   with the supplied `ZfVSchema` and an empty, heap-tagged string.
   The return value is the output stream. Check the encoded catalog row
   size and load the new JSON through the same path as a cold open.

   [Scan](../../../zf/src/ZfJSON.cc#L594-L632) a writable copy made from
   a `ZuCSpan` of the JSON bytes. The scanner [modifies its input](../../../zf/src/ZfJSON.cc#L30-L40).
   Keep the copy alive through loading. Require a document, complete
   input consumption and exactly one root value before indexing it.
   Build `auto handler = ZfJSON::handler<ZfFactory>((*doc)[0])` and check
   [`handler.valid`](../../../zf/src/ZfJSON.hh#L458-L476) before calling
   [`handler.load(factory)`](../../../zf/src/ZfJSON.hh#L574-L583) on the
   frame-owned factory at its final address.

   Immediately call `auto result = factory.validate()` once. If
   `result.type()` is nonzero, pass the returned `ZeException` to the open
   failure path. [Validation consumes the pending fields](../../../zf/src/ZfSchemaData.cc#L820-L825).
   On failure the previous schema remains intact. Never use it to satisfy
   the failed open.

   After validation succeeds require [`factory.allocFn`](../../../zf/src/ZfTuple.cc#L206-L216).
   Zf also accepts [unfinished builders](../../../zf/src/ZfSchemaData.cc#L524-L529),
   which cannot allocate tuples. Reject those before inspecting series.
   Check the ordered series list and, for new JSON, compare it with the
   supplied definition. Complete these checks before changing storage.

   Read time defaults through the constant getter with the original
   field slot. Check both series tables for each reserved name. Reject
   orphans and opposite-table hits. On open, log a stored time series
   epoch mismatch as a fatal internal error, including the frame key,
   series ID and both epochs. Fail the open. Keep this check off the
   append and read paths.

   For each catalog and component mutation check the callback row,
   commit inside the callback and require local acceptance before
   proceeding. Stop on failure. Follow the [Zdb mutation contract](../../../zdb/README.md#ordinary-operations)
   and reacquire the row by key on retry. Leave rollback to Zdb.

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

7. **Prove persistence and retry behavior.** Adapt
   [ZdfTestCf.hh](../../../zdf_db/test/ZdfTestCf.hh) for multiple logical
   shards. Migrate the isolated cases from [ZdfStoreTest.cc](../../../zdf_db/test/ZdfDBStoreTest.cc)
   to runtime bindings and remove hardcoded shard-zero dispatch. Test
   native and manually built schemas, indexed timestamps, explicit Unix
   zero, absent and earliest defaults, duplicate-time lower bounds,
   rollover and live reads. Keep the date literals in the time fixtures.
   A bad second timestamp can leave the first series advanced. Check
   the error, notification suppression and repair.

   Add a ZuTest TAP driver in `zdf/itest/zdfpersistencetest.cc`. Build and
   register it as `ZdfPersistenceTest` in `zdf/itest/CMakeLists.txt` with
   the required test support and the `ZdbSL` target dependency. Supply the
   [SQLite environment](../../../zdf/test/README.md) through the harness.
   Start a fresh process per phase and one disposable database per
   scenario. Run the complete sequence through the integration suite.

   Seed a numeric column and verify its ID, index and values by key alone.
   On a separate key write `X{1.0, 2.0}` through `ZfSchema<X>::instance()`.
   In a second process open by key alone, inspect `foo` and `bar`, read
   a `ZfVTuple` and append another tuple. In a third process read both
   rows as `X` and compare series IDs, offsets and catalog bytes. Also
   create from a manual factory and read as `X`. Verify a compiled
   `ZfTuple<X>` uses its own schema. Reject a width change on a fresh
   open and while a compatible handle is active.

   Test separators, the name limit and one byte over, the reserved
   prefix and unfinished factories. Exercise the oversized record
   [stress phase](../../../zdf/test/README.md) separately. Require key-only
   failure without mutation for incomplete or trailing JSON, a missing
   root `fields` member, missing or misspelled field type indexes and
   invalid nested references. Explicit type index zero must work.
   Cover a syntactically valid object with an invalid type index that
   [fails validation](../../../zf/test/ZfTupleTest.cc#L1005-L1012) and a
   valid schema with `finished` set to false that fails the allocator
   check. Neither failure may publish a frame.
   Queue compatible and incompatible creates with competing epochs.
   Check one winner, progress on unrelated keys, one callback per
   request and no abandoned waiters. Simulate interrupted
   setup after the catalog and after one populated series. Key-only
   and incompatible attempts leave storage unchanged. A matching schema
   retry creates each missing series once and preserves data and IDs.

8. **First handoff.** Build the initial targets with
   `cmake --build build/clang-debug --target ZfTupleTest ZdfStoreTest ZuSemVerTest ZdbSL ZdfPersistenceTest`.
   Run the [Zf tuple test](../../../zf/test/README.md), version test,
   memory store test and registered persistence driver. Verify that the
   second process in the three-process case has no supplied schema.
   Check mismatch diagnostics for the key, position, field, property
   and expected and supplied values.

### Milestone 2 · Upgrade between runs and write compatible layouts

9. **Extend the stored schema.** In `ZdfStore.cc` apply the
   [version rules](#4-which-version-changes-preserve-history) before
   any mutation. Require one start per series, beginning at zero and
   never decreasing. Reject sums reaching the reserved `MaxOffset`.
   A key-only minimum never changes the saved version. Schema-supplied
   opens at the same minor retain the stored patch and JSON.

   For a higher minor verify the exact ordered prefix in either mode.
   Finish loading the existing block indexes before measuring the
   common end for added series. Check the new component names and encoded
   row size. Use step 5's load and validation sequence for the candidate
   schema. Commit version, JSON and starts together during open using
   step 5's commit checks. Keep all earlier
   starts and assign the common end to each added series. Create the
   empty series using those starts. A retry after interruption must use
   the committed boundaries. No application append is required.

10. **Bind each writer once.** In `Zdf.hh` and `Zdf.cc`, select each
    series' getter, source slot, conversion, precision and codec at
    binding. Use the [row binding rules](#bind-each-row-layout-once)
    for native objects, compiled tuples and runtime tuples. Check the
    actual schema pointer for erased input and tuples before field access.
    Reject invalid time bindings before claiming writers. For `bindTime`
    call the provider once per attempted append after the binding check.

    In a single pass fetch, convert and immediately append each value.
    Use the existing series writers' conversion and range rules. Time
    uses nine places and the time decoder. Fixed and decimal use their
    effective declared scale, defaulting to zero. Floating-point display
    precision does not change Chimp encoding. On the first error stop,
    identify the field and row and suppress live notification. Follow
    [manual repair](#append-and-repair) if earlier series advanced.

    Claim the writers in index order only after the logical ends agree.
    If a claim fails, release earlier claims without invoking callbacks.
    Initialize the pending count before preparation can complete inline.
    On error, stop all acquired writers and signal one error. Ignore late ready
    results after cancellation. When followers need live delivery, reuse
    values produced during that pass. Keep a row under delivery stable
    across reentrant appends with scoped [scratch storage](../../../docs/framework.md#storage-and-lifetime).
    Keep the append path free of ID lookup, object copies and per-row
    heap allocation. Account separately for object construction requested
    by subscribers. Wait for the series stop callbacks before releasing the
    frame at shutdown.

11. **Read across a column's starting row.** In `Zdf.cc`, give the
    ordered read one logical interval. Split each destination at its
    start, clamp the null prefix to the requested length and issue only
    the nonempty physical reads. Count completed null-only spans in the
    same join as asynchronous reads. Check both the returned physical
    length and the translated next offset. Generate historical nulls
    only in output. Skip time conversion for a missing timestamp. Limit
    temporary storage to the current batch. Dataframe `seek` includes
    the historical prefix. `find` searches stored values only. Translate
    all results and reader controls into logical frame offsets.

12. **Test changes across process boundaries.** Extend the registered
    SQLite driver. Run the following steps in fresh processes on one
    database, keeping the requested application version stable in each.

    | Step | Request | Required observation |
    | --- | --- | --- |
    | Seed | Schema `1.0.0` | Write 100 rows of `event, price`. Record IDs and epoch. |
    | Extend | Schema `1.1.0`, find-only | Add `quantity` at 100 and exit without appending. |
    | Inspect | Key only | Read version `1.1.0`, updated JSON, 100 rows and an empty `quantity` starting at 100. |
    | Append | Schema `1.1.0` | Append row 100. Verify the three-row read starting at 98. |
    | Stale schema | Schema `1.0.0` | Both modes fail without changes. |
    | Patch | Schema `1.1.1` | Open the matching layout, retain stored `1.1.0` and append row 101. Reject an extra series. |
    | Minimum | Key only | Accept no minimum, `0.9.0` and `1.1.0`. Reject `1.1.1` and `2.0.0`. Leave the catalog unchanged. |
    | Extend again | Schema `1.2.0`, create-if-missing | Add a floating-point series at 102. Check starts `[0, 0, 100, 102]`. |
    | Different major | Schema `2.0.0` | Reject for both the original key and a new name in the same database. Preserve the original history. |

    In separate scenarios verify that a stored `1.1.1` accepts a matching
    schema at `1.1.0`, and that an unchanged list can advance its minor
    without changing starts. Interrupt an extension after the catalog
    update and after one of two added components. Retry both and verify
    the saved boundaries. Cover batches before, at and across starts,
    an added index and a selection containing only the new column.

    Separately adapt the [retention fixture](../../../zdf_db/test/ZdfTest.cc#L455-L479).
    Generate at least 513 blocks in a series with a nonzero start and
    purge it. Require its physical head to advance while another head
    stays fixed. Check the translated logical head, exclusion of purged
    values from the null prefix and a subsequent aligned append.

13. **Check compatibility and repair.** In `ZdfStoreTest.cc`, vary one
    property at a time. Cover missing, added, renamed, reordered and
    inserted series, width, sign, effective precision, codec, index role,
    primary time role, enum values and flag bits. Accept changes to ignored
    fields, formatting, defaults and ranges. Verify that ordinary opens
    leave the saved JSON byte-for-byte unchanged. Write with an ignored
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
    before the epoch and a writer missing any other series. Check that
    a conversion failure stops the writer without notifying followers.
    Test a stored time series with a mismatched epoch and verify the
    fatal diagnostic at open.

    In [ZdfSeriesTest.cc](../../../zdf_db/test/ZdfColumnTest.cc), migrate
    `FaultFrame` to the runtime factory. Retain the controlled block load,
    failure and retry tests. Check the public key, field ID and offset in
    diagnostics instead of relying on the old slash-joined storage name.
    Open the same frame twice and verify exclusive writer acquisition,
    release after cancellation, and one error on a failed last conversion.

14. **Update the importer.** In
    [zdfimport.cc](../../../zdf_db/example/zdfimport.cc), make the two
    declared timestamps the entire series list. Mark only `event` as
    indexed. Build and finish the factory, bind the tuple's actual schema,
    fill both slots and call the single-argument writer. Keep CSV order
    checks, explicit epoch and minimum-time discovery. Read back by
    resolved index. Cover the same two columns in the persistent fixture
    so a separate process verifies their IDs, order and timestamps.

15. **Second handoff.** Incrementally build `ZdfStoreTest`,
    `ZdfSeriesTest`, `ZdfPersistenceTest` and `zdfimport`. Run the isolated
    tests, integration scenarios and both [CSV example modes](../../../zdf_db/example/README.md).
    Require identical reconstructed timestamps in each mode and unchanged
    storage on incompatible opens. Check the actual tails after a failed
    conversion, then repair any short series. Verify the provider and
    row-field paths produce identical stored time offsets and read results.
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
    pause, resume, stop and explicit notification of direct writes.
    In [ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh#L1441-L1465), replace
    null and NaN completion markers for `seek` and `find` with the same
    explicit `caughtUp()` notification used for frame subscriptions.
    Migrate every caller. Keep direct offsets physical. Test logical
    seeks to 98, 100 and 101 for a column starting at 100, including
    stop and resume. At 98 deliver two nulls before the first stored value.

    Preserve reentrant dispatch. Advance before delivery and extend the
    end during a pending batch without starting another load. Use the
    translated reads for replay and catch-up. Keep an unmatched search
    pending as specified in [ordered selection](#read-and-follow-an-ordered-selection).
    Never forward a partial row through the live path.

    Use the same completed values for object reads, replay and live
    delivery. Bind each selected destination's typed setter and inverse
    conversion once. For example, use
    `field->set.set<ZfFieldTC::Float>(dst, slot, value)` for a double.
    Build the object only after the full row succeeds. Apply the
    [object lifetime and null rules](#deliver-objects-from-the-existing-read-path).
    Deliver `(offset, const Object &)` for ordinary bindings and
    `(offset, eventTime, const Object &)` for external time bindings.
    Use the same intrinsic nulls for historical and live delivery.
    Keep completion, error, pause and stop on the existing control path.

17. **Exercise alignment and cancellation.** In
    [ZdfTest.cc](../../../zdf_db/test/ZdfTest.cc), migrate field-specific
    readers, controllers and callbacks to indexes and row views. Preserve
    busy-prefix release, mismatched buffer capacities, retention on just
    one series, reentrant append, stop during delivery and direct writer
    notifications. Force the second writer to stop mid-row. Check one
    reported failure and no partial live notification. Refuse the next
    frame writer, supply the missing value with the short series writer,
    stop it, then verify an aligned append succeeds. Repeat with a nonzero
    start and verify purging a prefix alone never blocks writes.

    In [ZdfFloatTest.cc](../../../zdf_db/test/ZdfFloatTest.cc), use both a
    known projection and one built by inspecting the saved schema. Read
    quantity then price in reversed index order. Exercise unequal
    capacities, type rejection before I/O, duplicate search keys,
    no match, block rollover, continuation and live delivery. Give an
    unselected search index an end of 100 and selected prices an end of
    102. An unmatched batch returns zero rows and `next = 100`. A follower
    reports `caughtUp()` once without delivering prices 100 or 101. Repair
    the index with a value below the key followed by a match at 101.
    Notify after repair. Require delivery from 101 with no second signal.

    In the persistence driver follow across the extension boundary from
    row 98 through a later append. Verify the nulls count as values,
    one `caughtUp()` and no duplicate offsets. In `ZdfSeriesTest.cc` test
    stored nulls and NaNs during replay and live delivery. Verify a
    single `caughtUp()` even for an empty history. Stop during a held
    load and release it with both success and failure.
    Require no later value callbacks and exactly one stop completion.

    In `ZdfFloatTest.cc`, follow the same key simultaneously as native
    `X` and as a runtime tuple. Compare replay and live offsets, values
    and one caught-up signal per follower. Include a reversed projection
    and a nested append. Confirm that the outer object stays unchanged.
    Test a signed and an unsigned series starting at 100 with stored
    zero at 100 and 42 at 101. In native and runtime objects expect the
    type's null sentinel at 99, zero at 100 and 42 at 101. For external
    time verify `ZuTime{}` before the start and a real Unix zero at the
    boundary with a suitable epoch.

    In `ZdfSeriesTest.cc`, release the last application frame handle
    during a held read. Check cancellation,
    destruction through the allocating schema and release of the frame
    only after the final owned runtime row and callback have gone away.

18. **Exercise application shutdown.** In
    [zdfexample.hh](../../../zdf_db/example/zdfexample.hh) and the affected
    test drivers, use the existing Zdb down callback to stop admission,
    settle waiters once and drain active users before finalization.
    Inject backend errors during startup ID lookup, a catalog lookup and
    a block-index scan after a partial page. Use separate database and
    shard workers. Require failure processing before terminal delivery,
    no startup success or catalog mutation from partial results, no
    restart from a late callback and a clean drain. Check `downFn(db, true)`
    for active applications. Cover ordinary missing data separately.

19. **Update the projection and guides.** In
    [zdfprojection.cc](../../../zdf_db/example/zdfprojection.cc), resolve
    sequence, price and quantity once and follow from sequence 20.
    Check the two output rows in price, quantity order. Update
    [zdf/README.md](../../../zdf/README.md) for the six tables, key-only
    minimums, schema compatibility, row lifetimes, physical and logical
    offsets, intrinsic nulls, `caughtUp()`, failure handling and repair.
    Show native and runtime subscribers sharing one frame.
    Include an unchanged native type using an explicit time provider.
    Replace old template examples.
    Update [example/README.md](../../../zdf_db/example/README.md) with the
    two declared timestamps and projection output. In
    [test/README.md](../../../zdf/test/README.md), document the split
    between isolated tests and the registered SQLite scenarios, including
    the environment, database reuse and expected results.
    Update [zdf/EGM.md](../../../zdf/EGM.md) and
    [src/EGM.md](../../../zdf/src/EGM.md) so future work starts with
    the runtime API, catalog, version and lifetime rules. Remove stale
    references to the synthetic field and old build manifest.

20. **Final handoff.** Use the current build tree throughout. Include
    `zdf/src/Zdf.cc`, the integration driver and its CMake registration.
    Keep Zdf's existing library dependencies. Use the current public
    Zdb and Zf contracts.
    Run these checks after the final batch of source changes.

    * Build the enabled dependents with `make`. Run `make -C zf test`,
      `make -C zdf test` and the registered Zdf integration suite.
      Build `cmake --build build/clang-debug --target zdf-examples ZdbSL`.
      Require all migrated test coverage and documented example outputs
      to pass, including standalone readers.
    * Repeat the persistent fixture runs with fresh databases per
      scenario. Reuse each database only for the related processes.
      Confirm no uncatalogued series are silently adopted, no older
      minor can mutate the frame and no reopened frame loses its starts.
    * Record time to open by key with and without an active frame.
    * Inspect the follower implementation to confirm replay buffers
      hold at most 32 values per selected series per subscriber,
      independent of history length. Inspect the bound append, replay
      and live delivery paths for field-ID searches. All ID resolution
      must finish at binding. Record the relevant source locations.
    * Use existing tagged heap telemetry after warm-up and after repeated
      subscribe, replay, stop and drain cycles with a fixed selection.
      Require the live allocation count to return to its steady-state
      baseline. Record the build and dataset. No new instrumentation
      is required.
    * Reserve Valgrind for corruption diagnosis and this final check.
      Run the affected Zdf tests under
      `valgrind --error-exitcode=99 --leak-check=full --errors-for-leak-kinds=definite,indirect`.
      Investigate invalid access or lost allocations. Include the
      persistent upgrade and native and runtime round trips under the
      same checks. Run `ZfTupleTest` following the
      [Zf Memcheck instructions](../../../zf/test/README.md).
    * Search the live headers, examples, guides and tests for the removed
      templated frame, synthetic field and separate timestamp argument.
      Verify the final diff and document the milestone results in
      [this phase's index](./index.md), including any checks that could
      not run. Keep this plan as the single implementation reference.

## Additional Resources

* [Goal](./goal.md)
* [Implementation readiness decisions](./goldfish_review_report.md)
* [Original concepts brief](./concepts_brief.md)
* [Original scope decisions](./decisions.md)
