# zumd telemetry allocation repairs

The publisher reuses reply serialization storage and bounded snapshot storage.
The scheduler stores small deferred captures inline, and Zum and its
dependencies name the heaps identified during the allocation audit.

[Defect report and verification](defects.md)
