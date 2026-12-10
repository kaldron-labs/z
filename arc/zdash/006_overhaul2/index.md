# Dashboard display and disclosure repairs

The dashboard uses the normal GTK foreground for table headings, including
after a theme change. Threads, queues and databases have distinct type
accents. Selected rows use the opposite palette for type and owner text.
The thread browser shows plain decimal IDs and a short scheduler
timer label. The details retain the producer's thread name. Rows with health
retain their markers, including grey for Off. Structural headings have no
health marker.

A single click on a row's disclosure arrow opens its children. The mapped
fixture clicks the arrows for heap arenas, hash indices, and database hosts
and tables. It also checks heading colours in both theme palettes, the new
category accents, thread formatting and the absence of a duplicate RAG
column in each category and nested table.

The Heaps and Hash tables lists have a bounded scroll area and fixed column
headings. Expanded arena and index tables show all rows and scroll with their
parent rows. The mapped fixture checks both 24-row sub-tables and verifies
that a heap and its arena table move together when the list is re-sorted.
Tables align their first column with the parent health marker when present.
Tables under categories without a marker keep the category's indent.
Details actions update when the selected object changes. The mapped fixture
checks the position and width of the action button while telemetry updates
selected queue, link, engine, pool and multiplexer rows.

Database table rows show sortable cache loads and hit rate. Hit rate uses
the same two-decimal percentage format as thread CPU and stays blank when
the table has recorded no cache loads or misses.

The browser and details use the framework's typed null sentinels. Missing
readings display as blank while measured zero and false stay visible.

- [Reported defects](defects.md)
- [Dashboard guide](../../../zdash/README.md)
- [Mapped fixture](../../../zdash/test/ZdashTest.cc)

## Verification

`ZdashTest` and `zdashlivetest` passed in the existing `clang-debug` build.
The mapped fixture passed Memcheck with the existing Fontconfig suppression.
Memcheck reported zero errors and zero definitely or indirectly lost bytes.
It reported 43,416 bytes as possibly lost, the same total as the preceding
overhaul run. `git diff --check` passed.
