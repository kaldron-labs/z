# UDT vectors and reusable field metadata

* **Author** hrogers-kaldron
* **Status** Ready for implementation
* **Date** 2026-12-13

## Overview

A JSON writer needs to enumerate a row’s children whether the row holds
native C++ values or tuples described by a runtime schema. An importer
can scan into a mutable vector one element at a time or replace a
writable field with a complete vector. Both operations leave the
destination owning its values. This plan extends the [concepts brief](concepts_brief.md)
with indexed updates through the getter.

## The Problem

Reflection can describe a collection as one user-defined type (UDT), but
that leaves a generic writer unable to discover its length or visit each
child. Native arrays store values side by side. Runtime vectors need to own
separately allocated child tuples. Requiring writers to understand both
layouts would spread storage and lifetime rules into each adapter.

The [current vector getters](../../../zf/src/ZfStruct.hh#L649-L667)
return a view by value. A caller using plain `auto` can attempt indexed
assignment even when the view has no setter. Mutable fields need a real
setter bound to the stored array. It must handle growth and keep the
view's length current.

Schema authors face a separate obstacle. Registering an enum map, flags
map or child schema also creates a field type. A scalar field and a vector
of the same elements need different types but share the same description
of each value.

The [schema printer](../../../zf/src/ZfStruct.hh#L3669-L3684) writes a
complete record, but the current scanner accepts only one field value
at a time. Callers cannot feed the printed record back to the schema.
Both whole-record printers also write literal braces, so a custom format
cannot select matching record and element delimiters. Both also fix
the separator after a field name to `:` and the separator between
key/value pairs to `,`.

## Goals

* Let a mutable vector getter update existing elements, append at the
  end and grow the array for a write beyond the end. Restrict writes
  to mutable fields on writable objects.
* Let one reader enumerate `UDTVec` fields on native objects, typed tuples
  and runtime tuples without allocating or copying elements on read.
  Keep native elements contiguous and runtime scalar children inline.
* Deep-copy runtime children on replacement, even when the input view
  refers to the destination. Releasing the source must leave the copy
  usable. Growth must preserve parent field sizes and offsets. Clearing or
  destroying the vector must return each child block to its allocating
  heap exactly once.
* Let scalar and vector fields reuse the same registered metadata for the
  schema’s lifetime. Reject conflicting properties and missing required
  metadata in both debug and release builds.
* Support printing and scanning where the element type supplies those
  operations. Scan each complete element into its index in a mutable
  vector. Preserve the remaining elements. A missing opener, an empty
  input vector or an unsupported scanner leaves the vector unchanged.
* Add `ZfAnySchema::scan()` as the counterpart to `print()`. With the
  same format, scan a printed record back into its writable fields.
  Use the configured UDT pair for the outer record, nested scalar UDTs
  and UDT vector elements.
* Let an application select a compile-time format type or supply a
  runtime format object for both printing and scanning. Apply that
  selection to the entire record, including every nested field.
  Let the application choose the delimiter after a key independently
  of the delimiter between key/value pairs and the vector separator.
* Extend existing scanners only where they need to recognize nested
  vector and UDT scopes. Retain whitespace handling and field conversions.
  Align the default delimiter in both formats so `[1,2]` and `[1, 2]`
  both scan and print as `[1, 2]`.
* Migrate affected callers, tests and documentation together.

## Non-Goals

* Cross-format round trips are outside the test scope.
* Indexed assignment can grow the vector. Shrinking or clearing it
  remains a whole-vector operation.
* The shared view will not convert native objects into runtime tuples or
  perform the reverse conversion.
* Limit record scanning to the schema printer's field syntax. This work
  excludes a general nested text parser, wire format changes
  and changes to existing FlatBuffers and Protobuf declarations that
  describe collections as scalar UDTs.
* The migration excludes compatibility shims. All operations remain
  synchronous and in process.

## Design decisions

1. **Who releases an owned tuple?** The schema does. When
   [ZuPtr](../../../zu/src/ZuPtr.hh#L83) deletes a runtime child, the
   destroying delete on `ZfAnyTuple` calls `o->schema->free(o)` while the
   header is live. The [runtime release function](../../../zf/src/ZfTuple.cc#L111-L116)
   retains the schema, invokes the destructor once, then returns the
   block using the schema's heap and size. An inline child runs its
   destructor in place and its parent keeps the storage. Typed tuples
   explicitly select the inherited
   [ZmHeap deletion operator](../../../zm/src/ZmHeap.hh#L383-L420) so
   [typed schema release](../../../zf/src/ZfStruct.hh#L3689-L3693)
   continues to delete the concrete type.

2. **How does reflection isolate a UDT body?** Match one configured
   UDT pair, tracking nested vector and UDT scopes. Skip whitespace
   immediately after `udtOpen`. Pass the remaining body to the
   [scalar scanner](../../../zf/src/ZfStruct.hh#L590-L591) or, for a
   schema-backed value, to the schema's field reader.

3. **What encloses the outermost record?** The same `udtOpen` and
   `udtClose` as every nested UDT. Whole-record scanning requires the
   pair that whole-record printing emits. Only the defaults define
   literal braces.

4. **What can an application override?** `ZtFmt::Default` and
   `ZtVFmt` specify the compile-time and runtime formatting contracts
   and supply their defaults. Applications can override either format
   for both printing and scanning. Apply defaults only where the caller
   leaves the choice open.

5. **Which round trips are required?** Applications use the same
   configuration to print and scan a round trip. Test this independently
   for compile-time and runtime formats. Accept any input the selected
   scanner can parse.

6. **How deep can input nest?** Accept up to 128 simultaneously open
   scopes, counting the outermost record or vector as level one. A
   mismatched close or a 129th opener is an input error.

7. **What does a record scan return?** Return an `int` counting bytes
   through the matching outer close, including any leading whitespace.
   The maximum is `INT_MAX` bytes (2,147,483,647 on Z's targets).
   Return a negative value on overflow or other scan errors. Leave
   following bytes for the caller so it can scan consecutive records.

## Critical user journeys

### Export a vector

An adapter has a live, unchanged row and a field descriptor. It gets
the view once, reads the length and visits each element using the
descriptor's UDT metadata. Each address refers to an existing value.
The adapter finishes before the row changes or goes away.

### Update a mutable vector

Scanning `[1,2]` into `[2,3,4]` produces `[1,2,4]`. Scanning `[]`
leaves all three elements intact. Scanning `[5,6,7,8]` next assigns
the first three elements and appends the fourth.

### Replace a vector

An importer has a populated writable field. It collects values in
temporary storage, calls the setter once and releases that storage.
The next read sees independent values. In particular, freeing the
source runtime tuple leaves the destination's nested children usable.

### Read back a printed record

A caller prints a row, then scans the text into a second row with empty
vectors using the same schema and format. The second row reproduces the
visible, writable values, including nested tuples and vectors.
Printing it again produces the same text for those values. Repeat with
non-default delimiters to catch hard-coded braces and accidental
resets to the default format.

## Technical Plan

### Formatting and scope matching

[`VSet::scan`](../../../zf/src/ZfStruct.hh#L1231-L1234) receives one
field value. The new `ZfAnySchema::scan()` receives a whole record.
For example, [ZfTupleTest](../../../zf/test/ZfTupleTest.cc#L182-L190)
scans `Sell` and `Read+Admin` separately today. The new entry point
accepts the complete printed `{side:Sell,access:Read+Admin}` with
the same flags delimiter.

Define the following accessors on `ZtFmt::Default` in
[ZtFmt.hh](../../../zt/src/ZtFmt.hh). Default construction of `ZtVFmt`
and construction from `ZtFmt::Default` must give the same seven tokens.

| Runtime member | Compile-time accessor | Default | Role |
| --- | --- | --- | --- |
| `vecOpen` | `VecOpen()` | `"["` | Start a vector |
| `vecDelim` | `VecDelim()` | `","` | Separate sibling elements |
| `vecClose` | `VecClose()` | `"]"` | End a vector |
| `udtOpen` | `UDTOpen()` | `"{"` | Start a UDT |
| `keyDelim` | `KeyDelim()` | `":"` | Separate a key from its value |
| `kvDelim` | `KVDelim()` | `","` | Separate consecutive key/value pairs |
| `udtClose` | `UDTClose()` | `"}"` | End a UDT |

The application chooses delimiters compatible with its unquoted values.
Leaving `KVDelim()` or `kvDelim` at `","` while selecting comma
grouping with [`ZtFmt::Comma<>`](../../../zt/test/ZtFmtTest.cc#L82-L87)
is an application error. In `{id:1,234,567,count:2}` the reader sees
the first comma as a pair separator. Choosing `";"` for `KVDelim()`
instead gives `{id:1,234,567;count:2}`. The reader passes the complete
`1,234,567` span to the existing integer scanner. Scalar conversion
rules are unchanged. Do not validate the application's choice, guess
which commas it meant or silently change the format.

The same rule applies to a vector of flags. Using `|` for both
`flagsDelim` and `vecDelim` in `[Read|Admin| Write]` is an application
error. With `+` between flags and `|` between elements, the scanner
reads `[Read+Admin| Write]` as two masks. Reusing a delimiter at
different nesting depths is valid. The scanner follows the configured
tokens without checking for conflicts in unquoted values.

Rename `vecPrefix` and `vecSuffix` throughout the runtime path and
`VecPrefix` and `VecSuffix` in the compile-time formats and printers.
Keep the argument order of `ZtFmt::Vec`. Project custom UDT tokens in
the same way. Keep `ZtFmt::Default::VecDelim()` at `","` and change
`ZtVFmt::vecDelim` from `", "` to `","`. Remove the embedded space from
the [vector test format](../../../zf/test/ZfVectorTest.cc#L100-L102).

Both the [runtime](../../../zf/src/ZfStruct.hh#L994-L1154) and
[compile-time](../../../zf/src/ZfStruct.hh#L2584-L2593) field printers
emit the configured vector delimiter followed by exactly one ASCII space
between elements, including for `UDTVec`. Supply custom delimiters
without padding. For example, `";"` prints as `[1; 2]`. Empty and
single-element vectors have no separator or added space. The
[bytes vector](../../../zf/test/ZfStructTest.cc#L756) now prints
`[eHh4, eXl5eQ==, enp6eno=]`. Emit the key and pair delimiters verbatim
without added padding. The [CSV writer](../../../zf/src/ZfCSV.hh#L443-L450) retains
its own wire syntax, as do JSON and the other format adapters.

### Select a format for each call

The compile-time contract describes the static accessors a format type
such as `AppFmt` supplies. Inheriting from `ZtFmt::Default` lets an
application override individual accessors and reuse the rest. The
runtime contract describes the corresponding members of a format
object such as `fmt`. Applications can supply their own runtime format
or customize a `ZtVFmt` instance. Two callers can use different formats
with the same schema without changing shared state.

Follow [Postel's law](../../../docs/guidelines.md#no-dogma). Print
consistently and accept the variations the scanner understands. For
example, the default printer emits `[1, 2]` and the scanner also accepts
`[1,2]` and `[ 1,   2]`.

The following API examples use a schema reference, a source row and a
writable destination of that schema's type.

| Application choice | Print | Scan |
| --- | --- | --- |
| Compile-time format | `schema.print(out, &src, AppFmt{})` | `schema.scan(&dst, text, AppFmt{})` |
| Runtime format | `schema.print(out, &src, fmt)` | `schema.scan(&dst, text, fmt)` |

The [existing converting constructor](../../../zt/src/ZtFmt.hh#L105-L113)
maps compile-time accessors to runtime settings. Extend it to carry the
vector tokens, UDT pair, `Fmt::KeyDelim()` and `Fmt::KVDelim()` alongside
the scalar, date and flags settings. An application-defined runtime
object can supply `operator ZtVFmt() const` using its instance settings.
The schema takes `const ZtVFmt &`. Keep the token storage alive through
the call because the format holds borrowed spans.

The [flags and UDT callbacks](../../../zf/src/ZfStruct.hh#L568-L600)
must see the selected settings on both calls, including inside nested
records. Check each formatter against its own configured tokens so a
printer and scanner that both accidentally fall back to the defaults
cannot pass the test.

For direct typed printing, expose `ZfStructPrint::print<AppFmt>(out, src)`.
Make the first template parameter the format, defaulted to
`ZtFmt::Default`, and continue to deduce the stream and object types.
Existing two-argument calls and normal stream insertion keep the default.
Carry `Fmt` into [`ZfFieldPrint_`](../../../zf/src/ZfStruct.hh#L3493-L3501)
and select `Field::Type::Print<Fmt>` there. For a nested reflected
object, call its formatted printer with the same `Fmt`. Falling back
to ordinary insertion on that object would silently restore the default.
The [native UDT adapter](../../../zf/src/ZfStruct.hh#L2391-L2418)
must also forward the format to a type's own `fmt<Fmt>()` when supplied.

### Print and scan a complete record

Replace the literal braces in
[`ZfStructPrint`](../../../zf/src/ZfStruct.hh#L3503-L3517) with
`Fmt::UDTOpen()` and `Fmt::UDTClose()`. Emit `Fmt::KVDelim()` between
visible fields and `Fmt::KeyDelim()` after each name in
[`ZfFieldPrint_`](../../../zf/src/ZfStruct.hh#L3493-L3501).
In `ZfAnySchema::print()`, use `fmt.udtOpen`, `fmt.kvDelim`,
`fmt.keyDelim` and `fmt.udtClose` in the corresponding positions.
Preserve field order and hidden-field filtering. Forward the same
settings through nested calls.

| Format | Whole record | Vector field alone |
| --- | --- | --- |
| Default | `{id:7,items:[{v:1}, {v:2}]}` | `[{v:1}, {v:2}]` |
| UDT `< >`, key `=`, pairs `;`, vector `( )` with `;` | `<id=7;items=(<v=1>; <v=2>)>` | `(<v=1>; <v=2>)` |

Run two independent checks on the same source values.

* **Compile time.** Select `AppFmt` with the overrides shown above.
  Print with `AppFmt` and scan with `AppFmt`. The two uses of `;`
  occur at different depths.
  Exercise both direct typed printing and schema printing with that type.
* **Runtime.** Configure `fmt` to use parentheses for UDTs, square
  brackets for vectors and a vertical bar between elements. Set
  `fmt.keyDelim` to `"=>"` and `fmt.kvDelim` to `";;"`. Expect
  `(id=>7;;items=>[(v=>1)| (v=>2)])`. Scan that text with the same `fmt`.

For each check, compare the destination fields with the source and
reprint with the same formatter. Compare the result only with that
formatter's original output. Then print with the default again to
catch a leaked override.
The runtime [native UDT printer](../../../zf/src/ZfStruct.hh#L2431-L2437)
currently ignores its format argument. Route reflected children through
their schema with the supplied format so this test covers nested values.

Export `struct ZfAPI ZfAnySchema` in
[ZfStruct.hh](../../../zf/src/ZfStruct.hh#L3652-L3686). Declare `scan()`
beside `print()` and implement the record reader in
[ZfStruct.cc](../../../zf/src/ZfStruct.cc) with the signature
`int ZfAnySchema::scan(void *, ZuCSpan, const ZtVFmt &) const`.
It takes a destination object, an input span and the same format as
the printer. The schema supplies field names, type codes and setters.
Measure the result from the original span through the outer close.
For example, scanning `{id:7}{id:8}` with two leading spaces returns
8 and leaves `{id:8}` for the next call. A structural error or a record exceeding `INT_MAX`
bytes returns a negative result before any field setter runs.

```text
record text -> match udtOpen ... udtClose -> record body
                                                 |
                              field name -> schema.lookup()
                                                 |
                              field span -> VSet::scan<Code>()
                                                 |
                                      destination field
```

1. Require the configured opening token and its matching close before
   dispatching fields. An empty schema prints and scans one empty
   pair. A bare field list or a missing outer close leaves the target
   untouched. With custom angle brackets, literal outer braces fail.
2. Read a field name up to `fmt.keyDelim` and resolve the name alone
   through [`lookup()`](../../../zf/src/ZfStruct.hh#L3666). Advance by
   the full token length. End the value at the next `fmt.kvDelim`
   at the current record depth or the end of the body. Skip quoted
   strings, escapes and nested scopes. In `(s=>"a;;b";;n=>2)` only
   the second `;;` separates pairs. Consume it in full before reading
   the next key.
3. Dispatch the field's code with its index, descriptor, original value
   span and format. Include a compound value's own delimiters in that
   span so its field reader consumes them exactly once. The existing
   scalar and vector readers retain their conversion rules.
4. For schema-backed children, reuse the record body reader after
   matching the child scope. A nested scan must never require a second
   opening token. Use the registered child schema for the child fields.

Scalar UDTs and mutable vectors are the two exceptions to read-only
use of a reflected getter. For a scalar UDT on a writable destination,
use the getter to reach the existing child and scan its body in place.

```cpp
auto child = const_cast<void *>(field->get.get<ZfFieldTC::UDT>(o, i));
```

The getter must return the address of the actual writable UDT instance.
The [address-returning getter](../../../zf/src/ZfStruct.hh#L2513-L2523)
and [tuple getter](../../../zf/src/ZfTuple.hh#L53-L60) can supply it.
Exclude read-only fields, constants and the [by-value getter](../../../zf/src/ZfStruct.hh#L2500-L2512)
that stores a temporary in thread-local storage. Keep the public result
type `const void *`. Cast only a pointer to actual writable storage.

Apply only the child fields present in the input. For example,
`{child:{a:7}}` changes `a` and preserves `b`, and `{child:{}}` leaves
the child untouched. This path neither copies the child nor invokes the
parent's whole-child setter. For a mutable vector, use the
[indexed write path](#mutable-vector-getters) on the borrowed array.

Leave value conversion to the existing field scanners. In round-trip
tests, compare writable field values as well as printed text. Hidden
values have no printed representation, and a read-only field has no
writable destination.

### Match nested vector and UDT scopes

Extend [VecScan::scan](../../../zf/src/ZfStruct.hh#L1164-L1175) and the
field readers only where nesting affects a value boundary. Retain the
existing [`trim()`](../../../zu/src/ZuSpan.hh#L807-L830) calls before
the vector opener, after it, after an element and after the delimiter.
Use [`match()`](../../../zu/src/ZuSpan.hh#L760-L763) for each configured
token and `offset()` to advance by its full length. Apply the same
opener sequence to `udtOpen`, including the following `trim()`.

Use a finite state machine in [ZfStruct.cc](../../../zf/src/ZfStruct.cc).
An integer `nest` counts open scopes. One `uint128_t` stores one bit per
scope, with the current scope in the low bit. A set bit means vector
and a clear bit means UDT. The fixed limit is 128. Scope matching uses
no allocation, recursion or regular expressions.

1. Start with both values zero before the first opener. Count the outer
   scope and all nested scopes together, including the enclosing vector
   when matching a UDT element. Sibling elements reuse the same depth.
2. Follow the existing [string rules](../../../zf/src/ZfStruct.cc#L44-L68).
   An unescaped double quote switches between plain and quoted text.
   A backslash escapes the next character in either state. Quoted and
   escaped tokens have no structural effect. Keep their original bytes.
3. On an opener in plain text, report an input error if `nest` is
   already 128. Otherwise shift the bits left by one, set the low bit
   for a vector and increment `nest`.
4. On a close, require an open scope and the closing token selected
   by the low bit. A mismatch is an input error. On a match, shift
   right by one and decrement `nest`. This restores the parent kind
   even after several changes between vectors and UDTs.
5. Recognize separators only at the caller's current depth. A record
   reader matches `keyDelim` while reading a key and `kvDelim` while
   reading its value. A vector reader matches `vecDelim`.
   A reader extracting one UDT body stops at its matching `udtClose`,
   so `{a,b}` delivers the complete body `a,b`.

Check the structure before the first write. The outer record match
already covers its nested vectors. For standalone vector input, use the
same scope matcher to detect a mismatched close or excess depth before
dispatch. At ordinary end of input, scan only complete elements.

The [scalar UDT branch](../../../zf/src/ZfStruct.hh#L1289-L1290) and
the new `UDTVec` element reader pass the body up to `udtClose` to the
registered scanner. Preserve nested text and whitespace before the
close. Advance past the close before resuming the surrounding scan.
An incomplete UDT yields no value. A standalone vector still updates
the completed prefix if input ends early. Direct unwrapped scalar input
still goes to the native scanner as before.

For example, the following two callbacks receive exactly the spans
shown, including the inner brackets and the quoted closing brace.

```text
input       [ {  a:[{b:1}, {b:2}],s:"}"},{ x,y}]
               |
               +-- first body    a:[{b:1}, {b:2}],s:"}"
               +-- second body   x,y
```

The UDT printer produces one pair per value. Schema and struct printers
already supply the pair. A vector printer emits only its own vector
tokens and calls the element printer. Wrap a custom body-only printer
in the configured UDT pair. Record this distinction in the printer
adapter. A body can itself begin and end with a nested UDT, so looking
at its first and last bytes cannot establish who supplied the pair.

### Scanning into owned values

Keep the [native scalar scanner](../../../zf/src/ZfStruct.hh#L2440-L2467)
and its no-op fallback intact. A non-null scalar callback alone cannot
establish support. Use the native scanner specialization when available.
For a reflected child with writable fields and no native scanner, use
its schema's body reader. Check support before the first write.

For a mutable vector, obtain the view once through
`field->get.get<Code>(o, i)`. Start the output index at zero. Write
each completed value through the view and advance the index. Keep the
field index separate from the element index. Leave the tail alone and
never clear the destination on entry. Apply this rule to existing
vector codes and `UDTVec`, in standalone scans and inside records.

For a native UDT conversion, reuse [ZfVFieldScan](../../../zf/src/ZfStruct.hh#L589-L591).
Pass the view and its `uint64_t` output index in the callback context.
Keep the callback's unsigned field index. Its setter assigns the pointer
to that slot synchronously. The view copies the value before the
scanner's local object dies. No vector scan callback is needed.

For a schema-backed element, scan directly into the stored child.
At an existing index, cast the returned `const void *` to `void *`
only for a mutable field on a writable row. At the end, append a
default child through the same storage adapter used for indexed growth,
then fetch its address. The native adapter constructs the concrete
element. The [runtime adapter](../../../zf/src/ZfTuple.hh#L179-L185)
allocates through the registered child schema and transfers the owner
directly into the array. Apply the matched body there. Omitted fields
survive in existing children and retain defaults in new children.

Keep whole-vector setters for explicit replacement and for loading a
writable field that lacks `Mutable`. Such a load can build a separate
array in the typed field adapter. Use only the setter to update that field.

| Input with default tokens | Result for a populated mutable vector |
| --- | --- |
| Scanner unavailable, including for `[]` | Keep the field without calling its setter |
| Missing `vecOpen` | Keep the field without calling its setter |
| `[]` | Leave every element unchanged |
| `[{}]` or `[{   }]` | Give the scanner one empty body |
| `[ { a},{ b}]` or `[{a}, {b}]` | Scan `a` and `b` into the first two positions and retain any remaining elements |
| `[{a}, {b:[{c}]` | Scan only `a` at index zero and preserve the tail |
| `[{a:[{b:1}, {b:2}]}, {c}]` | Deliver `a:[{b:1}, {b:2}]` and `c` as two complete bodies |
| `[{a}, {b]]` | Report a mismatched close before writing either element |

Test the scope matcher with `{{]}` and `{[{}}}`. The second case checks
that closing the innermost UDT restores the enclosing vector. Accept
128 alternating scopes, reject opener 129 before shifting, and repeat
with 128 UDTs so depth is checked even when all bits are zero. Verify
that quoted openers do not count and that more than 128 siblings at
one depth still scan.

Use a recording scanner to verify that scalar `{ a}` and vector
`[{ a}]` each deliver `a` once. Scalar `{{a}}` and vector `[{{a}}]`
must each deliver `{a}` once. Repeat with custom scope tokens. Check
that bare scalar `a` still reaches the scanner and an incomplete
scalar `{ a` never calls it. Run the existing vector cases with both
default formats and with an explicit custom separator. Include spaces,
tabs and newlines at the existing trim points, quoted delimiters and
escaped quotes. Verify that only separators at the current depth split
values.

### Reflection and storage

Append `UDTVec` after `DateTimeVec` in
[ZfStruct.hh](../../../zf/src/ZfStruct.hh#L205-L226). Preserve every
existing numeric code. Map its element to `UDT` and extend the field
code list, getter and setter unions, constants, typed field adapters
and printing and scanning dispatch. Handle the new code before any
generic branch that needs a concrete type from `Type<UDT>`.

### Mutable vector getters

Keep the named vector types based on `ZuVArray<T>`. A mutable field
on a writable row supplies a view with a bound `setFn`. The getter
returns the view by value. Apply `const_cast` to the actual array
reference or pointer returned by the underlying getter when binding
the writer. Casting a copy of a getter-only view cannot install a
missing callback. A stable view returned by value can carry its own
binding. Reject accessors that borrow an owning temporary.

Keep const rows, read-only fields, constants and mapped input read-only.
A writable field without `Mutable` still accepts whole-field assignment.
Use getter-only bindings for reads and guard against a missing `setFn`
before dispatch. An absent vector constant gives an empty view.

For each indexed write, consult the backing array's current length
`n`. Convert the input to an owned element before any growth that
could invalidate it.

| Index | Operation |
| --- | --- |
| `i < n` | Assign to `array[i]`. |
| `i == n` | Call `array.push(value)`. |
| `i > n` | Set the array length to `i + 1`, then assign to `array[i]`. |

Use the backing array's initialization rules for skipped slots.
For runtime UDTs, give each skipped slot a default child of the
registered schema so every element remains readable. After a write,
refresh the writing view's cached length from the backing array.
Use that length for subsequent indexing, iteration and scans.

### UDT element ownership

```text
native row or typed tuple -> contiguous values -> address of value i --+
                                                                       |
runtime tuple -> array of owners -> child pointer i --------------------+
                                                                       v
                                                    ZuVArray<const void *>
```

The indexed getter captures the length and borrows the array. It
allocates no pointer table. Reacquire other views after growth and all
views after whole-vector replacement. Fetch element addresses again
after growth. The descriptor determines how to interpret each address.
A native caller must supply the declared C++ element type. A runtime
caller must supply tuples belonging to the registered schema.

In [ZfTuple.hh](../../../zf/src/ZfTuple.hh), derive typed tuple storage
from the field's concrete element type. Native and typed setters copy
the pointed-to values into a contiguous replacement before updating
the field. The runtime layout uses a fixed-size
`ZtArray<ZuPtr<ZfAnyTuple>>` member. Use its size and alignment in
layout queries, construction and destruction. Scalar children still
occupy their full inline size.

An indexed UDT assignment copies just the supplied child. For a
runtime child, check its schema and clone it before overwriting a slot
or growing the array. A self-reference must survive reallocation.
For a runtime replacement reserve the owner array once. For each input,
use `ZmAssert_` to require a non-null child with the registered schema
before [assignment](../../../zf/src/ZfTuple.cc#L203-L215), which otherwise
silently skips a schema mismatch. Allocate through that schema, put the
new child under ownership immediately and copy its fields recursively.
Move the finished array into place once. This keeps a self-assignment
source alive and lets unwinding release partially copied children.
Peak storage includes the old vector, the new owner array, all new child
blocks and their nested payloads. Empty replacement releases all owners.

### Schema construction

Separate registration from type creation in the
[tuple builder](../../../zf/src/ZfTuple.cc#L23-L88).

| Operation | Result |
| --- | --- |
| `addEnum(map)` | Stable pointer to the stored enum map |
| `addFlags(map)` | Stable pointer to the stored flags map |
| `addUDT(childSchema)` | Stable pointer to a descriptor borrowing the finished child schema |
| `addType(code, props, info)` | Type descriptor with `Info` passed by value, defaulting to null |

Use the existing schema lists. The caller selects the union member.
Require explicit `Enum()` or `Flags()` for the corresponding integer
map. Use `info.udt` for `UDT` and `UDTVec`. Validate the type properties
and repeat validation on merged field properties before changing the
field list. In every build, `ZmAssert_` rejects both map properties
together, either on a non-integer scalar or element, and missing
required metadata. Keep the builder's existing rejection of additions
after `finish()` and duplicate field IDs.

For both `UDT` and `UDTVec`, a runtime tuple needs a descriptor with
a registered child schema. After checking for missing metadata, apply
the [existing scalar check](../../../zf/src/ZfTuple.cc#L60-L65) in
`addType` and `addField`. If `info.udt->print` differs from
`ZfTupleSchema::UDT::print`, return `nullptr` before downcasting the
descriptor or mutating the builder.

Only registration pointers stay stable across growth. Consume type
and field pointers immediately. Publish views after `finish()`. Free
tuples before releasing the parent schema and keep the child schema
alive for the parent's entire lifetime.

### Destruction and failed construction

[`ZfAnyTuple`](../../../zf/src/ZfTuple.hh#L39-L44) is non-copyable and
non-movable. Its schema describes the payload at the header's address.
Use `ZfAnyTuple::assign()` to copy fields between existing runtime tuples
of the same schema. Moving a `ZuPtr<ZfAnyTuple>` transfers ownership
without relocating the tuple.

A typed `ZfTuple` constructs its own header and copies or moves only
its `Values` base. Both headers retain their schema through assignment
and destruction. The `ZfAnyTuple` destructor calls `schema->final(this)`
once, unconditionally.

* `ZfSchema<T>::final` does nothing. C++ already destroys the typed values.
* `ZfTupleSchema::final` destroys each field in reverse order. An inline
  child runs its destructor in place. A vector destroys its owners.
  Only `schema.free()` releases a heap tuple's storage.

Run the [runtime field initialization loop](../../../zf/src/ZfTuple.cc#L158-L170)
inside the runtime tuple constructor. If initialization throws, unwind
only the completed fields in reverse order and rethrow. C++ skips the
destructor of the incomplete tuple. The [allocating schema](../../../zf/src/ZfTuple.cc#L101-L110)
returns the block.

## Alternatives Considered

### Vector access and ownership

The [concepts brief](concepts_brief.md#alternatives-weighed) distinguishes
the lifetime of an export from that of an import. A writer can finish
before the source changes. A reader must be able to discard its input as
soon as the setter returns.

| Alternative | Benefit | Rejected by author |
| --- | --- | --- |
| Require whole-vector replacement for every scan | The destination changes only once. | A short input would discard untouched elements and require a temporary vector. Indexed writes preserve the tail and allow direct updates to existing children. |
| Describe the collection as one scalar UDT | An adapter that knows the collection type can reuse its existing scalar handler. | A generic reader cannot discover the length or visit each child. Existing FlatBuffers and Protobuf declarations can keep this approach where their adapters already understand it. |
| Allocate each native element separately | Native and runtime vectors could share a single storage layout. | Native arrays would lose contiguous storage and pay for an allocation per child. An indexed getter accommodates both layouts at the cost of one indirect call per read. |
| Borrow runtime children on assignment | Replacement would avoid cloning the children and their nested values. | Freeing the source or reusing scratch would invalidate the destination. The deep copy costs extra peak memory but gives the destination independent ownership. |
| Release runtime blocks directly in the tuple's deletion operator | An owned child could skip the call through `schema.free()`. | The tuple would have to duplicate the schema's heap and size handling and distinguish runtime from typed allocation. The schema already knows how to release its own objects. |

### Metadata registration

| Alternative | Benefit | Rejected by author |
| --- | --- | --- |
| Share a global metadata registry | Unrelated schemas could reuse a single registration. | Global lookup and lifetime management add work to solve a local need. The [schema lists](../../../zf/src/ZfTuple.hh#L175-L201) already keep each registration in a [separate node](../../../zm/src/ZmList.hh#L534-L538). |
| Infer the map kind from `Info` | Callers could omit the enum or flags property. | The type code selects `info.udt` for `UDT` and `UDTVec`. An integer code such as `Int32` supports either map. The existing [scalar](../../../zf/src/ZfStruct.hh#L1182-L1190) and [vector](../../../zf/src/ZfStruct.hh#L1207-L1226) readers use `Enum()` or `Flags()` to select the map. |

### Text formatting and scanning

| Alternative | Benefit | Rejected by author |
| --- | --- | --- |
| Split UDT text at the next vector delimiter | A flat list of simple values needs only a delimiter search. | The first comma in `[{a,b}, {c}]` belongs to the first UDT. Matching scopes also handles vectors nested inside that UDT. |
| Track only depth and the current scope kind | One counter and a flag can detect an immediate mismatch such as `{{]}`. | In `{[{}}}`, closing the inner UDT loses the information that its parent expects `]`. One bit per open scope preserves that information. |
| Grow a stack of expected closing tokens | The scanner could handle arbitrary nesting until storage runs out. | The input limit is 128 open scopes. A single `uint128_t` holds all 128 scope kinds without allocation. The scanner rejects a 129th opener before shifting. |
| Quote each UDT as a string | The existing string reader could locate and decode each element. | Quoting adds an encoding layer around structured text. Configured UDT delimiters already mark the body that the scalar scanner should receive. |
| Require each UDT scanner to report a consumed length | Each type could determine its own boundary. | Existing callbacks accept a complete span and return `void`. Reflection can isolate that span using the configured tokens and leave those callbacks unchanged. |
| Include a space in the default `vecDelim` | Printers could emit the separator and padding in one operation. | Exact token matching would require the space before the scanner could skip whitespace. A comma token accepts both `[1,2]` and `[1, 2]`. The printer adds one space. |
| Keep literal braces around the outer record | The whole-record printers could retain their current punctuation. | An application selecting another UDT pair would need a special rule for the root. One configured pair lets the same formatter read back outer and nested records. |

## Detailed Implementation

Work through the following changes in order. Each numbered step ends
with an observable result and focused checks. All listed files already
exist. The [Zu](../../../zu/test/CMakeLists.txt),
[Zt](../../../zt/test/CMakeLists.txt) and [Zf](../../../zf/test/CMakeLists.txt)
test targets and the [Zf library targets](../../../zf/src/CMakeLists.txt)
already cover the files. No new source files, build targets, generated
schemas or file deletions are planned.

**Modify** only the files named at the start of the step bullets.
The phase index is `arc/zf/020_udt_vec/index.md`. Other links identify
reference material and build checks.

Use the directory selected by `build/.z-build-dir`, currently
`build/clang-debug`. In the commands below, `$B` denotes that directory.
Batch edits for each step. Build its named targets together with
`cmake --build "$B" --target` followed by the target names. Run the
corresponding executables together under `zprove` from `$B/bin`.
Keep the current configuration and defer dependent builds until step 6.
At each handoff run `scripts/zverify` on the changed files, review the
diff against the [Z guidelines](../../../docs/guidelines.md),
[C++ rules](../../../docs/cpp.md), [style](../../../docs/style.md),
[framework guidance](../../../docs/framework.md) and
[audit flags](../../../skills/audit/SKILL.md). Repair findings and rerun
the affected checks before proceeding.

### 1. Support mutable vector getters and indexed growth

* [zu/src/ZuVArray.hh](../../../zu/src/ZuVArray.hh) — Constrain the
  setter constructors to mutable views over writable backing. Keep
  `ZuVArray<T, false>` available over both const and writable arrays.
  Copy a view's backing pointer, length and callbacks when copying
  the view. Exclude view copies from the array constructor overloads.
  In `ZuVArray_::Array`, declare the private alias
  `using Ptr = ZuIf<Mutable, void *, const void *>;` beside `GetFn`
  and store the backing address as `Ptr m_ptr = nullptr;`.
  For read-only views, initialize `m_ptr` directly from `&array` in
  both the array and indexed getter constructors, preserving const.
  Extend [`setFn`](../../../zu/src/ZuVArray.hh#L105-L114) to implement
  the [three index cases](#mutable-vector-getters). Have the ordinary
  and custom indexed setters return the resulting backing length as
  `uint64_t`. Store it in `m_length` in `Array::set`. Keep the getter's
  `const void *` signature. Never dispatch through a null setter.
  Respect [fixed capacity](../../../zu/src/ZuArray.hh#L618-L659)
  and check that growth actually reached the slot before assignment.
  Avoid overflow or narrowing in `i + 1`. For [ZtArray](../../../zt/src/ZtArray.hh#L1118-L1142)
  use the initializing length overload for gaps.
* [zf/src/ZfStruct.hh](../../../zf/src/ZfStruct.hh) — Retain the 18
  named vector types in the dispatch unions. Bind the
  writer to actual storage only for a mutable field on a writable row.
  Preserve the caller's object qualification in `VGet::get` and pass
  write access to the vector binding only for a non-const object.
  A const read must give a getter-only
  view even when captured by plain `auto`. Keep constants and the
  [mapped FlatBuffers reader](../../../zfb/interop/zfbiobench.cc#L109-L117)
  getter-only. Reject borrowing an owning array returned by value.
* [zf/src/ZfTuple.hh](../../../zf/src/ZfTuple.hh) — In `ZfTupleField`,
  bind mutable vector views to the stored array through the getter's
  pointer. Cast away const only for a writable tuple. Preserve the
  whole-vector setter's independent copy for aliased input.
* [zu/test/ZuMArrayIterTest.cc](../../../zu/test/ZuMArrayIterTest.cc) —
  Cover assignment, append, a skipped index and fixed capacity. Check
  the backing values, view length, iteration and copied callbacks.
  Verify that a read-only view over writable storage rejects assignment.
  Copy an indexed read-only view of a const array without a cast and
  check lookup and iteration after the original view leaves scope.
* [zf/test/ZfVectorTest.cc](../../../zf/test/ZfVectorTest.cc) — Exercise
  mutable getters on native, typed and runtime rows. Check all three
  index cases, including growth from empty storage and appending a
  value borrowed from the same array. Check the absence of a writer
  on const reads, constants and fields without `Mutable`. Cover all
  existing vector codes. Retain whole-vector replacement, clearing,
  tuple self-assignment and CSV and configuration round trips.

**Handoff.** Run `ZuMArrayIterTest` and `ZfVectorTest`. Verify that
the writing view tracks growth and that explicit replacement still
works independently of indexed mutation.

### 2. Separate registration from type creation

* [zf/src/ZfTuple.hh](../../../zf/src/ZfTuple.hh) — Replace the builder
  declarations with the [registration API](#schema-construction). Return
  pointers to the stored enum, flags and child descriptors. Retain
  `props` as the second argument to `addType`, default it to zero and
  initialize the third argument's `Info` to a null pointer by default.
  Document which pointers survive growth and which schemas are borrowed.
* [zf/src/ZfTuple.cc](../../../zf/src/ZfTuple.cc) — Have each registration
  append only to its own list. Require a finished child schema. Keep
  the existing type-array relocation repair for fields that point into
  it. Validate the code and properties before inserting a type and use
  the same checks after merging properties in `addField`, before adding
  the ID or offset. Preserve ordinary null returns for invalid codes,
  sealed builders and duplicate IDs. Use
  [`ZmAssert_`](../../../zm/src/ZmAssert.hh#L34-L35) for the metadata
  and property errors listed in [Schema construction](#schema-construction).
  For `UDT`, assert that `info.udt` is present, then check the printer
  identity in both entry points before insertion or downcast. Return
  `nullptr` for a native descriptor. Continue to accept externally
  compiled non-UDT types.
* [zf/test/ZfTupleTest.cc](../../../zf/test/ZfTupleTest.cc) — Migrate
  `Side`, `Access`, nested schemas and sealed-builder checks. Register
  each map once and use it on a scalar and its vector. Grow the lists
  and descriptor arrays, then check pointer identity, lookup, text and
  inline offsets. Replace the three missing-metadata null checks with
  isolated abort cases. Cover absent maps, both map properties together,
  non-integer codes, UDT conflicts and conflicts introduced by merging.
  Reuse the [child process pattern](../../../zm/test/ZmHeapTest.cc#L506-L535)
  in the same test executable. Require an abort in either build mode.
  A launch failure or normal exit must fail the test.
  Pass native UDT metadata to `addType` and an external native UDT
  type directly to `addField`. Require `nullptr` in each case. Check
  that types, IDs, fields and offsets remain unchanged.
* [zf/test/ZfStructTest.cc](../../../zf/test/ZfStructTest.cc) — Migrate
  the parent-child builder in `schemas()` and retain the external
  compiled type, growth and sparse-key checks. These catch accidental
  relocation of descriptors the builder does not own.

**Handoff.** Run `ZfTupleTest`, `ZfStructTest` and `ZfVectorTest`.
Check that adding metadata alone leaves the type and field counts
unchanged and repeated `finish()` preserves published views.

### 3. Establish tuple lifetime rules before adding child owners

* [zf/src/ZfStruct.hh](../../../zf/src/ZfStruct.hh) — Add `final` to
  `ZfAnySchema` using the existing function-pointer dispatch pattern.
  Update the `ZfSchema<T>` initializer with a no-op finalizer. Preserve
  concrete typed allocation and deletion.
* [zf/src/ZfTuple.hh](../../../zf/src/ZfTuple.hh) — Give `ZfAnyTuple`
  separate construction paths for a typed header and a runtime schema.
  Delete its copy constructor, move constructor, copy assignment and
  move assignment with `= delete`. Restrict header construction to
  `ZfTuple` and `ZfTupleSchema`.
  The destructor calls only `schema->final(this)`. Declare the C++
  destroying delete that calls the live schema's `free()`. In the
  typed tuple select the inherited `ZmHeap` deletion operator explicitly
  to remove ambiguity.
  Define both `ZfTuple` copy and move constructors to initialize
  `ZfAnyTuple{ZfSchema<ZfTuple>::instance()}` and copy or move the
  source's `Values` base. Define both assignment operators to assign
  only `Values` and return `*this`. Retain `using Values::operator =`
  for assignment from other supported types.
* [zf/src/ZfTuple.cc](../../../zf/src/ZfTuple.cc) — Place the runtime
  header and construct its fields within the runtime constructor.
  Factor the reverse field loop out of `destroy()`. Call it with the
  initialized count on a throw and the full count from the runtime
  finalizer. End inline child lifetimes in place. For heap objects save
  the allocating schema and size before invoking the destructor, then
  release the original block once. Retain the allocation catch path.
* [zf/test/ZfTupleTest.cc](../../../zf/test/ZfTupleTest.cc) — Give
  parent and child counting heaps separate identities. Count typed
  destructors and runtime field cleanup. Exercise stack and heap typed
  tuples, empty roots, inline nesting and an owned runtime tuple deleted
  through `ZuPtr`. Exercise the construction loop with a test initializer
  that throws after a known prefix. Reuse the same loop for the test and
  production through a compile-time callable, keeping fault injection
  out of production schema state.
  Use `ZuIsConstructible` and assignment expression detection to reject
  construction and assignment of `ZfAnyTuple` from both
  `const ZfAnyTuple &` and `ZfAnyTuple &&` at compile time. Retain the
  typed copy and move tests for construction and assignment. Verify
  both schema pointers after each move and destroy both objects.

**Handoff.** Run `ZfTupleTest` and `ZfStructTest`. Require reverse
cleanup of only the completed prefix, one destruction per live value,
balanced block and byte counters per heap and a return to the original
field-buffer count.

### 4. Round-trip complete records with the selected format

* [zt/src/ZtFmt.hh](../../../zt/src/ZtFmt.hh) — Apply the
  [seven-token contract](#formatting-and-scope-matching) to `Default`,
  `Vec`, `ZtVFmt` and the converting constructor. Add static constexpr
  `ZuCSpan` accessors `KeyDelim()` and `KVDelim()` to `Default` and
  borrowed `ZuCSpan` members `keyDelim` and `kvDelim` to `ZtVFmt`.
  Default them to `":"` and `","` respectively. Project both overrides
  alongside the UDT and vector tokens for runtime callbacks.
  Keep `const ZtVFmt &` as the schema boundary. Constrain the converting
  constructor by SFINAE on the compile-time format accessors, including
  `Fmt::UDTOpen()`, `Fmt::UDTClose()`, `Fmt::KeyDelim()` and `Fmt::KVDelim()`.
  An independent runtime object can then supply `operator ZtVFmt() const`
  without the compiler selecting the static accessor path.
* [zf/src/ZfCSV.hh](../../../zf/src/ZfCSV.hh) — Rename the vector
  accessors on the CSV format and their uses in `saveValue`. Keep the
  existing CSV bytes and its separate input path.
* [zf/src/ZfStruct.hh](../../../zf/src/ZfStruct.hh) — Update all vector
  printers and scanner token references. Add padding only between vector
  elements. Replace the literal colon in `ZfFieldPrint_` with
  `Fmt::KeyDelim()` and the comma in `ZfStructPrint` with `Fmt::KVDelim()`.
  Use `fmt.keyDelim` and `fmt.kvDelim` in `ZfAnySchema::print()`.
  Pass the selected format through all UDT adapters and nested printers.
  Declare `struct ZfAPI ZfAnySchema` with the member
  `int scan(void *, ZuCSpan, const ZtVFmt &) const`. Use `ZfExtern` for
  exported standalone functions, including out-of-line helpers called
  by public templates. Keep helpers used only in `ZfStruct.cc` file-local.
  Dispatch a resolved field index through the same code table as
  printing. Keep the field scanner's public conversion contract.
  Detect scope errors before dispatch through a void callback.
  For mutable fields, adapt [the vector reader](../../../zf/src/ZfStruct.hh#L1291-L1355)
  to write each decoded element at its index through the step 1 getter.
  Copy decoded strings and bytes before reusing their buffers. Keep
  existing whole-field loads for writable fields without `Mutable`.
  Validate standalone vector scopes before the first indexed write.
* [zf/src/ZfStruct.cc](../../../zf/src/ZfStruct.cc) — Implement the
  [finite state machine](#match-nested-vector-and-udt-scopes) once.
  Limit the working span to the first `INT_MAX` bytes before trimming
  or matching. Keep offsets in the span's size type. Require the entire
  outer close within that window before converting the consumed count
  to `int` or applying any field. A later record in the same buffer
  does not count toward this limit. Use the same matcher to locate
  field spans in the body. Match the full `fmt.keyDelim` after each
  name and `fmt.kvDelim` between pairs at the current depth. Look up
  the names in the schema and pass recognized values to their
  existing readers. Skip an unrecognized field as one complete value.
  Process recognized fields in input order and leave omitted fields
  alone. Return the byte count through the close or a negative result
  for an absent or incomplete record, mismatched close or depth overflow.
  Do not turn a scope error into a fatal internal assertion.
  Use the selected format for existing conversions. For a reflected
  native child without a native scanner, bind its compiled schema's
  body reader in [ZfStruct.hh](../../../zf/src/ZfStruct.hh) only if
  at least one active field is writable under `ZfFieldWritable`.
  Bind the [in-place scalar UDT path](#print-and-scan-a-complete-record)
  per field. Require a writable field and a getter that returns the
  actual instance. Use the address-returning specialization of
  `ZfField_UDT_Get` for native fields and the stored value for typed
  tuples. Preserve the existing native conversion path for custom
  scalar scanners. Never cast the pointer to a by-value getter's
  thread-local copy.
* [zf/src/ZfTuple.cc](../../../zf/src/ZfTuple.cc) and
  [zf/src/ZfTuple.hh](../../../zf/src/ZfTuple.hh) — For a runtime scalar
  `UDT`, obtain the inline child with `field->get.get<ZfFieldTC::UDT>(o, i)`.
  Use `const_cast<void *>` on the result and pass it with the matched
  body and format to the registered child schema's body reader. Consume
  the UDT pair once. Skip allocation, copying and whole-child assignment.
* [zt/test/ZtFmtTest.cc](../../../zt/test/ZtFmtTest.cc) — Update the
  default and custom token assertions. Check inherited scalar directives,
  custom UDT accessors and the runtime projection of all seven tokens.
  Override each record delimiter independently and check that the other
  delimiter and `VecDelim()` retain their defaults.
  Test conversion from an independent runtime object with no static
  accessors. Verify that the token spans refer to its live storage.
* [zf/test/ZfStructTest.cc](../../../zf/test/ZfStructTest.cc) — Update
  the exact bytes-vector text. Add a writable record with nested values,
  quoted commas and escapes. Check the two independent format round trips,
  hidden fields, empty records, custom multi-byte tokens and consecutive
  inputs. Assert the [exact record bytes](#print-and-scan-a-complete-record)
  for both printers. Include quoted `=>` and `;;` inside a value.
  Pass two instances of the same application runtime format type with
  different delimiters to one schema. Check nested print and scan
  results for each instance.
  With `Comma<>` and `KVDelim()` set to `";"`, verify that the field
  span includes all grouping commas and that the next key resolves.
  Leave incompatible delimiter choices to the application.
  Verify consumed bytes with leading whitespace, a multibyte text
  value and unconsumed trailing data. Check the byte limit at `INT_MAX`
  and one byte beyond it using span-length arithmetic. Exercise the
  bounded reader with a small test window ending exactly at the close
  and one byte short, including a multi-byte close. Require a negative
  result and no field writes on overflow, malformed scopes or a 129th
  opener.
  For native fields verify that an in-place update keeps the child's
  address and calls only the supplied child field's setter. Check that
  a read-only child and a by-value getter never supply mutation targets.
* [zf/test/ZfTupleTest.cc](../../../zf/test/ZfTupleTest.cc) — Feed
  the existing enum and flags output and a nested runtime record back
  through their schemas. Compare values, bytes consumed and reprinted
  text. Check the child heap after scanning.
  For native, typed and runtime records start with a child containing
  `a`, `b` and a hidden value. Scan `{child:{a:7}}` and then `{child:{}}`.
  Verify that only `a` changes on the first scan and nothing changes
  on the second. Check zero child copies, zero whole-child setter calls
  and no runtime child heap activity for these scalar updates.
  In the flags-vector fixture, set `flagsDelim` to `+` and `vecDelim`
  to `|`. Round-trip `[Read+Admin| Write]` and check the element count
  and both masks.
* [zf/test/ZfVectorTest.cc](../../../zf/test/ZfVectorTest.cc) — Remove
  the padded delimiter override. Exercise compact and spaced input,
  custom separators and existing whitespace handling for old vector
  codes. For a mutable vector, scan `[1,2]` into `[2,3,4]` and require
  `[1,2,4]`. Repeat inside a record. Check that `[]` changes nothing,
  longer input appends and truncated input updates only complete values.
  Check zero whole-vector setter calls on the mutable scan path.

**Handoff.** Run `ZtFmtTest`, `ZfStructTest`, `ZfTupleTest`,
`ZfVectorTest` and `ZfCSVTest`. Check each formatter against its own
expected output and recovered values. Link `ZfStructTest` against the
shared library and exercise the public scan member and any exported
helpers reached through public templates.

### 5. Deliver UDTVec across native, typed and runtime fields

* [zf/src/ZfStruct.hh](../../../zf/src/ZfStruct.hh) — Append the code,
  add `Elem<UDTVec>`, the `ZuVArray<const void *>` view and dispatch
  entries. Specialize storage selection before generic vector
  instantiation. Bind native and typed getters, indexed setters,
  whole-vector setters, constants and printers to the concrete type.
  Share the scalar UDT metadata. Enable scanning only for a real native
  scanner or the writable schema fallback from step 4. Check this before
  growth or dispatch. Reuse the [scalar callback and schema reader](#scanning-into-owned-values)
  for individual bodies. Use the [indexed constructors](../../../zu/src/ZuVArray.hh#L115-L132)
  to borrow the array directly. Copy callback-local values synchronously.
  For schema scans, give the body reader the stored element address
  after any required append. Avoid temporary pointer arrays.
* [zf/src/ZfTuple.hh](../../../zf/src/ZfTuple.hh) — Select contiguous
  typed values for `ZfTuple_`. Give runtime tuples an owner array using
  the existing tagged vector storage with `ZuPtr<ZfAnyTuple>` elements.
  Resolve the child descriptor from the destination field index, even
  for an empty vector. Keep the destination descriptor pointer with
  the indexed writer in the borrowed view. Copies of the binding must
  retain both the array and descriptor pointers. Never infer the
  destination schema from an input child or the first stored element.
  Separate the two layouts before generic vector handling. Keep owner
  destruction where the tuple header is complete.
* [zf/src/ZfTuple.cc](../../../zf/src/ZfTuple.cc) — Reuse one registered
  child descriptor for scalar and vector fields. Compute vector width
  and alignment from the owner array. Initialize and finalize that array
  in place. Reserve once, assert each input's pointer and schema, clone
  under immediate ownership and move the complete array into the field.
  On indexed assignment, validate and clone the input child before
  growth. Give skipped slots independent default children. On a schema
  scan, update existing children directly and allocate only for new
  elements. Pass each matched body to the registered schema reader.
  Extend the step 2 printer identity check to `UDTVec` in both
  `addType` and `addField` before accessing a runtime child schema.
* [zf/test/ZfVectorTest.cc](../../../zf/test/ZfVectorTest.cc) — Add
  separate native and typed UDT fixtures so the existing scalar-code
  builder never registers a UDT without metadata. Verify element address
  identity, indexed assignment and growth, independent copies, default
  constants and the [scan cases](#scanning-into-owned-values). Compare
  each pointer from a const row with the stored element's address.
  Exercise a callback-local element, reallocation, custom nested tokens
  and a standalone mismatched close after one valid element. Require
  zero writes on that error. For a printable child with only read-only
  fields and no native scanner, verify both `[]` and `[{}]` preserve
  the destination, including an initially empty vector. Check that no
  element or whole-vector setter runs.
* [zf/test/ZfTupleTest.cc](../../../zf/test/ZfTupleTest.cc) — Share one
  child schema across an inline field and an owned vector. Grow the
  vector and check that the parent field's offset and in-place address
  stay fixed. Reacquire the view after each replacement. Scan a partial
  first child and check its omitted fields, identity and untouched tail.
  Check that appending creates one child and a sparse write supplies
  valid children in the gap. Copy nested children, free the source,
  inspect the copy, self-assign, scan, clear and release. Repeat on
  separate heaps. Add isolated aborts for null and foreign children
  and missing `UDTVec` metadata. Repeat the step 2 native descriptor
  tests with `UDTVec`. Verify both builder entry points return
  `nullptr` without changing builder state.
  Read through a const runtime tuple and compare each returned
  child address with the pointer held by the corresponding owner.
* [zf/test/ZfStructTest.cc](../../../zf/test/ZfStructTest.cc) — Check
  that `UDTVec` follows `DateTimeVec`, that existing code values remain
  stable and that all-code constant and layout dispatch compiles.
  Round-trip the complete record with UDT vectors using both format
  choices and run the mixed-depth and sibling cases.

**Handoff.** Run `ZfVectorTest`, `ZfTupleTest` and `ZfStructTest`.
Require zero allocations while obtaining and enumerating a prepared
view, independent destination values and balanced lifetime counters
after replacement, failed scans and teardown.

### 6. Publish the contracts and verify dependents

* [zt/README.md](../../../zt/README.md) — Document the seven tokens,
  application overrides, borrowed runtime spans and vector padding.
  Show how to change `KVDelim()` or `kvDelim` when using `Comma<>`
  and explain the application's responsibility for delimiter choices.
  Include the flags-vector example with separate flags and vector
  delimiters.
* [zf/README.md](../../../zf/README.md) — Update the builder and tuple
  guide with metadata lifetimes, the vector ownership table, replacing
  a field, the `int` byte count, the size and nesting limits and the
  distinct outcomes for incomplete vector input and structural errors.
  Document both getter exceptions, all three index cases and the
  distinction between scanning a prefix and replacing the vector.
* [zf/test/README.md](../../../zf/test/README.md) — Document focused
  targets, isolated abort cases, counting heaps and round-trip fixtures
  so the acceptance checks can be repeated from a checkout.
* [Phase index](index.md) — Record verification outcomes, remaining
  failures and any untested optional dependents after implementation.

Follow the [build constraints](../../../skills/build-and-test/SKILL.md)
and [test guide](../../../docs/testing.md). Run `make -C zf test` and
rebuild enabled dependents with the root `make`. Explicitly build
the following targets when enabled, including those outside the
default build. Check `zdash` for its [static default view](../../../zdash/src/zdash.cc#L197-L201),
`ZdbTest` and `zdbsltest` for the [database](../../../zdb/test/ZdbRepairDefs.hh#L33)
and [SQLite](../../../zdb_sl/itest/zdbsltypes.hh#L82) setters, and
`zfbiobench` for the mapped view. Their named view types follow the
new definitions automatically. Keep FlatBuffers and Protobuf collection
declarations intact.
Run the enabled unit suites with `make test`. Use Valgrind Memcheck
with full leak checking and a nonzero error exit code on the three
focused Zf executables. Separate expected abort subprocesses from
unexpected memory errors. Record unavailable optional checks explicitly.

**Release gate.** Require passing focused and module checks, a clean
dependent build, balanced heap accounting and zero unexpected Memcheck
errors in `ZfStructTest`, `ZfTupleTest` and `ZfVectorTest`. Count invalid
accesses and definitely or indirectly lost blocks as errors. Use
`--errors-for-leak-kinds=definite,indirect` with full leak checking.
The changed view types, schema callbacks and format layout require
matched headers, libraries and dependents. Release live views and
tuples before deploying or rolling back that set together.

*Drafted with EGM*
