# Visualization

## Defects
- all rows should have a RAG bullet, off should be grey
  - zombie rows should be a RAG `×` (not ` (zombie)` appended to the PK)
- column titles are too subdued
- no column sorting

# Apps

## Use cases
- review overall status and health

## Defects
- RAG should always be populated (not Off)

# Heaps

## Use cases
- discover memory pressure
- easily find heaps with high-velocity allocation growth
- easily find heaps with high numbers of fallback allocations
- aggregate heap stats by ID (regardless of size)
  - per-size drill down is valuable when investigating, but impairs discovery
- sort heaps by globalHeapMax (aggregated by ID)
- sort/group heaps by RAG (red/amber/green/off)

## Defects
- no by-ID aggregation of key stats in left pane
- size/alignment/sharded are not useful in the left pane
- no globalHeapMax in left pane
- no sorting

# Hash tables

## Use cases
- discover large and/or rapidly growing hash tables
- discover resizing hash tables (i.e. discover untuned hash tables)
- aggregate stats for multiple indices (`ZmPolyHash`, `ZmPolyCache`)
- sort/group by RAG

# Threads

## Use cases
- review the threads, see their names, sort by name (default) or CPU usage, drill down
  - TID can remain PK, and should be retained in left-pane display

## Defects
- name not visible in left pane
- CPU usage not visible in left pane
- CPU usage not displayed as 2 NDP percentage, e.g. 10.01%
- not sortable
- null values displaying as 65,535 in details pane

# Multiplexers

## Use cases
- review app health, activity

## Defects
- `rxBufSize`, `txBufSize` should not be zero
- `priority` should not be 255 (null), should be empty
- `ll` should be true/false
- `state`, `nThreads` should be in left pane
- unspecified (null) partition should not display as 65,535

# Queues

## Use cases
- discover large queues
- discover rapidly growing queues
- discover stalled queues that are not draining
- discover queues that are repeatedly overflowing (`full` count increasing)
- discover who owns queues, what is driving the growth/usage/overflow
  - e.g. easily click to navigate from a queue to link, then to mx

## Defects
- no display of `count` in left pane
- no display of `level` in left pane (as a 2 NDP percentage: `count/size`)
- no sorting
- no sorting/grouping by RAG

# Engines

## Use cases
- similar to multiplexers, but a higher layer view
  - an engine typically runs on a multiplexer, which is also a thread pool
- sort/group by RAG and/or state
- see state in left pane, sort/groupable
- see up/down/failed/nLinks in left pane, sortable
- drill into specific links:
  - discover busy links
  - view/sort in left pane by rxCalls, rxBytes, txCalls, txBytes
    - should have an overall `calls` and `bytes` (i.e. rx + tx) for sorting
  - sort/group in left pane by state and RAG

# Databases

## Use cases
- discover oversized and rapidly growing databases
- discover failing hosts
  - sort/group by RAG in left pane
- discover hot spot tables
  - see cacheMisses in left pane
  - sort by cacheMisses
- discover exceptionally large tables
  - sort by count in left pane

## Defects
- state, nTables not visible in left pane
- no aggregate nRows and estimated overall size (in bytes)
  - these should probably be added to telmetry
- need to add overall size of db
- tables:
  - count, cacheMisses not visible in left pane
