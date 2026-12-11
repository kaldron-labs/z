# Zombie indicator tooltip

Hovering over the × RAG marker in a zombie telemetry row shows “Zombie”.
The dashboard uses the hovered cell’s current row and accounts for a
disclosure arrow before the marker.

- [Browser implementation](../../../zdash/src/zdash_browser.hh)
- [Mapped GTK fixture](../../../zdash/test/ZdashTest.cc)

## Verification

The mapped `zdash-unit` suite passed in Clang Debug and with AddressSanitizer
and leak detection enabled. The fixture checks that GTK accepts a tooltip
query over the × and declines it over the adjacent row name.
`git diff --check` passed. `zverify` reported findings on unchanged lines.
