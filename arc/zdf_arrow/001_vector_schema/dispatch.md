# Where bulk type selection belongs

An application can [read a single tuple](../../../zdf_db/src/ZdfDBTable.hh#L213)
or [write a single tuple](../../../zdf_db/src/ZdfDBTable.cc#L796). Selecting an
operation per value is acceptable in both cases. A bulk API takes a
runtime layout and native columns. The bulk implementation selects each
column's operations once, even when a late row or end of block
forces it to consume just one value. A short bulk read returning one row
keeps its selected decoder and conversion. Neither module may use `ZuVArray`.

## One executable, different frames

For example, one Parquet footer might supply `id, event, price`. Another
might supply `size, event, id, price`. The application assigns the ID and
event roles. [Import](../../../zdf_pq/src/ZdfPq.cc#L126) resolves the
source slots and [binds series](../../../zdf_pq/src/ZdfPq.cc#L227).
In the second file, the ID routes rows, slot 1 supplies timestamps and
slots 0 and 3 supply measurements. The stored frame determines destination
order. [Export](../../../zdf_pq/src/ZdfPqWrite.cc#L448) can rediscover
those fields from a reopened frame.

Compile loops for the supported physical types. During binding, select
the operations for each source representation and destination, including
any dictionary index width and logical conversion. Keep them with the
column mapping. When the same layout supplies another batch, check the
tags and refresh the addresses, capacities, published lengths and
owners. A changed physical
representation requires a new binding for the affected column. A changed
logical layout must also satisfy the frame schema.

Parquet export captures the frame end and binds the stored series to one
set of output arrays on the frame shard. Each fill refreshes the writable
extents and clears published lengths through the bound operations. The
export holds the destination descriptors across fills. Each join still
checks the current range and retained head and owns its positions and
delivery pins. Constant fields bind in the exporter.

## A range read with a late column

Read from logical row 10. The price series has retained rows
from 12 onward. Size starts at 14 and still has its first physical row.
Both series reach row 19. Start both spans at length zero. Set
[`ZfVArray::size`](plan.md#column-capacity-and-published-length) to
eight for the price column and five for the size column.
The [retained head](../../../zdf_db/src/ZdfDBRead.cc#L42) and
[shortest destination](../../../zdf_db/src/ZdfDBRead.cc#L408) select rows
12 through 16.

| Output slot | 0 | 1 | 2 | 3 | 4 |
| --- | --- | --- | --- | --- | --- |
| Logical row | 12 | 13 | 14 | 15 | 16 |
| Price | price₁₂ | price₁₃ | price₁₄ | price₁₅ | price₁₆ |
| Size | null | null | size₁₄ | size₁₅ | size₁₆ |

Price may finish before size loads its block. Neither column is available
to the consumer yet. If an edit changes a captured position,
[`ReadJoin`](../../../zdf_db/src/ZdfDBRead.cc#L292) must recompute the range
and refill the private destinations. Keep the typed operations for unchanged
columns. Publish only the successful attempt. With no edit, the result has
`rows = outRows = 5` and `next = 17`. Both published lengths are five.
Capacities remain eight and five. A one-row read into the same storage
after release publishes only one element per span.

## Checks against the current source

| Location | What to change or verify |
| --- | --- |
| [Zdf vector binding](../../../zdf_db/src/ZdfDBTable.cc#L418) | Bind the native span and typed operations. Avoid both the reflected vector getter and an element-by-element switch on `ZfVArrayData`. |
| [Zdf persistence](../../../zdf_db/src/ZdfDBTable.cc#L972) | Keep the bound append loop through block rollover and one-row tails. Count indirect calls to an already chosen operation separately from type selection. |
| [Zdf frame reads](../../../zdf_db/src/ZdfDBRead.cc#L430) | Fill typed destinations directly in series order. Keep the [scalar tuple projection](../../../zdf_db/src/ZdfDBTable.cc#L1484) separate from bulk delivery. |
| [Zdf live batch delivery](../../../zdf_db/src/ZdfDBRead.cc#L857) | The live path currently switches on the span for each incoming value. Bind the destination operation at subscription and reuse it when replay reaches live data. |
| [Scaled blocks](../../../zdf_db/src/ZdfDBScale.hh#L127) | A block may change between raw and compact encoding. Select the corresponding loop at block entry. The logical column and destination type stay bound across both. |
| [ZdfArrow import](../../../zdf_arrow/src/ZdfArrowConvert.cc#L307) | The converted path calls [`scalar`](../../../zdf_arrow/src/ZdfArrowConvert.cc#L198) inside the loop. Choose the conversion loop, width and signedness at column binding. Count source nulls while checking each value. |
| [Arrow dictionary lookup](../../../zdf_arrow/src/ZdfArrowDictionary.cc#L96) | [Bind IPC IDs](plan.md#arrow-dictionary-updates) with a `ZmHashKV`. Use it again on dictionary messages. Record decoding accesses each bound slot directly. |
| [ZdfArrow export](../../../zdf_arrow/src/ZdfArrowConvert.cc#L321) | The validity loop calls [`Array::null`](../../../zdf_arrow/src/ZdfArrow.cc#L325), which dispatches on fixed types. Select a typed validity scan for the column. |
| [Parquet save](../../../zdf_pq/src/ZdfPqWrite.cc) | The exporter binds an encoder per output column and [Zdf destinations](../../../zdf_db/src/ZdfDBRead.hh) once per nonempty export. Each fill still checks for shifts and calls the chosen encoders. |

Run the same binary against both layouts. Reorder a file's columns, change
the batch addresses, split input across turns and reopen by key before
export. Compare values and error positions with scalar processing. Count
type selections at the binding sites and assert that increasing row count
does not increase them for the same bound columns. Track range calls,
block transitions and data-dependent checks separately. A null check or a
codec branch on a value is not a new type selection.
