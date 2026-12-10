# Dashboard overhaul

The [operator review](review.md) records discovery tasks and display defects. The [approved requirements](requirements.md) describe the category views, sorting, drill-down and telemetry needed to address them.

The [approved design](plan.md) records the stacked category layout, worker capture timestamps and database size estimates. Its [detailed implementation plan](plan.md#detailed-implementation) gives the file changes for each stage. The [operator review acceptance checks](plan.md#operator-review-acceptance-checks) map every section of the original feedback to a browser check.

The [Chrome DevTools UX study](devtools_ux.md) maps investigation techniques to zdash and illustrates the [adopted light and dark palettes](colors.md).

## Implementation

The browser now presents independently sortable category tables with a shared
details pane. Disclosure, selection and owner lookup follow the publisher and
the canonical telemetry key. Heaps and logical hashes show complete summary
observations and retain drill-down into individual arenas and indices. The
queue investigation follows a typed owner through its engine to the
multiplexer. Database rankings separate store footprint from its rate of
change and from table cache activity.

The publisher carries the monotonic time of each observation through to the
browser. Heap and Hash snapshots also carry completeness and record-count
information. TCP and TLS publish measured application traffic. The backing
stores publish footprint estimates without issuing I/O on the telemetry
worker. The user and fixture guides describe the resulting workflows and
their checks.

- [Dashboard implementation](../../../zdash/src/zdash.cc)
- [Dashboard user guide](../../../zdash/README.md)
- [Mapped dashboard fixture](../../../zdash/test/README.md)
- [Publisher telemetry contract](../../../ztc/README.md)
- [Verification record](verification.md)
