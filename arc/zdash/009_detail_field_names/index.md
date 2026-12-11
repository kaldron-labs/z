# Detail field names and queue units

Enriched detail fields use the same lower-camel-case convention as telemetry
field IDs. The browser keeps readable column headings such as Drain/s.
Details place `rag` last when the selected object supplies it.

Queue details expose `depthUnit`, `capacityUnit`, and `drainUnit` once each.
The dashboard displays generic counts as items and distinguishes them from
specific units such as buffers, packets, and bytes. `drainRate` measures
departures per second, while `depthChangeRate` measures the signed change in
queue depth per second.

- [Dashboard guide](../../../zdash/README.md)
- [Mapped GTK fixture](../../../zdash/test/ZdashTest.cc)

## Verification

The mapped `zdash-unit` suite passed in Clang Debug and with AddressSanitizer
and leak detection. It checks queue field order, the Drain/s heading, and
distinct depth and drain units. `git diff --check` passed. `zverify` reported
findings on unchanged lines.
