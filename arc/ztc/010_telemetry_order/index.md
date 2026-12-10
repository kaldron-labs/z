# Telemetry layout and display order

Telemetry payload members run from largest to smallest. Their
`ZfStruct` declarations follow the display sequence documented above
each record. `Ctor<N>` binds display fields to the physical aggregate
order. The Details pane reads the reflection order directly.

The audit corrected member placement in hash, multiplexer, queue, hub and
database records. The existing heap, thread and multiplexer display sequences
now drive the reflection order alongside the updated hash sequence. Heap key
extraction uses the same component order on the publisher and dashboard.

The implicit wire field IDs change where the metadata order changes.

- [Telemetry metadata](../../../ztc/src/ZtcFB.hh)
- [Hash telemetry](../../../zm/src/ZtcHash.hh)
- [Dashboard regression test](../../../zdash/test/ZdashTest.cc)

The Clang debug production build completed without warnings. The dashboard,
publisher, schema, database, hash, and multiplexer checks passed, including
the canonical envelope interop fixture.
