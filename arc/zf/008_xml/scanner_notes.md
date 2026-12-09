# XML scanner measurements

The scanner traversed each input once to identify element boundaries, attributes,
namespace declarations, and ordered content. Structural scanning copied zero
source text bytes. Selection then visited the chosen structural entries and
decoded each selected lexical run once. Unselected branches still incurred
structural scanning and node allocation.

| Input | Structural nodes | Attribute array allocations | Content array allocations | Scanner scratch allocations |
| --- | ---: | ---: | ---: | ---: |
| `<r id='x'><n>7</n></r>` (22 bytes) | 2 | 0 | 0 | 0 |
| Synthetic [schema fixture](../../../zv/test/schema-fixture.xml) (2,819 bytes) | 41 | 25 | 25 | 0 |

Counts represent allocation requests, including growth beyond inline capacity.
They exclude allocator initialization and reuse of previously released blocks.
On this 64-bit build a node occupied 408 bytes. The fixture spilled 24 attribute
arrays and 10 content arrays. Some arrays grew more than once.
Both the open-element and namespace stacks fit inline for both inputs.

| Input and selection | Lexical runs decoded | Lexical bytes decoded | Joined text allocations | Median time per document |
| --- | ---: | ---: | ---: | ---: |
| Small message, structural scan | 0 | 0 | 0 | 427 ns |
| Small message, select root ID | 1 | 1 | 0 | 443 ns |
| Small message, decode all text and attributes | 2 | 2 | 0 | 491 ns |
| Schema, structural scan | 0 | 0 | 0 | 24.37 µs |
| Schema, select `Observations` by name and read its ID | 2 | 14 | 0 | 23.88 µs |
| Schema, decode all text and attributes | 159 | 1,113 | 10 | 28.70 µs |

Counters came from an instrumented scanner build and timings from the same
source without counters. Each timing includes copying the input to a reused
writable buffer, scanning, the stated selection, and destroying the tree.
The figures are medians of three runs of 1,000,000 small messages and 10,000
schema reads on an AMD Ryzen 9 5900HS, using Clang 23.1.5 with `-O3` and the
configured foundation libraries. They exclude typed field assignment and
file I/O. A concurrent build introduced timing variation. The scan-only
and selective schema times are within that variation.

When selected text runs cross a child element, the node joins them in its own
storage so the child's data and raw markup remain available. This appeared
only in the eager schema run, which also decoded indentation text on the
structural elements. Text found in a single run, or split only by comments,
instructions, or CDATA boundaries, decodes in the caller's buffer.

## Public typed reader

A second harness timed the public scan, bind, and load sequence against
the configured Clang debug library. The small mapping loaded an unsigned
root attribute and an unsigned child. The schema mapping loaded the root
`id` and `version` attributes and left the remaining structure unselected.

| Mapping | Documents per run | Median per document |
| --- | ---: | ---: |
| Small message | 500,000 | 2.95 µs |
| Schema root attributes | 10,000 | 93.64 µs |

Each median uses three runs, including input copying to a reusable writable
buffer and destruction of the scan result. The harness was compiled with
`-O3` against the configured debug library. The concurrent build was still
active during measurement.
