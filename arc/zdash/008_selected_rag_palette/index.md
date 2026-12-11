# Selected RAG palette

Selected telemetry rows switch their RAG markers to the opposite theme
palette, matching the row’s colored text. The existing red, amber, and
green color pairs apply to both the circle and the zombie ×.

- [Browser renderer](../../../zdash/src/zdash_browser.hh)
- [Mapped GTK fixture](../../../zdash/test/ZdashTest.cc)

## Verification

The mapped `zdash-unit` suite passed in Clang Debug and under AddressSanitizer
with leak detection. The fixture checks selected and unselected marker colors
under light, dark, and equal-luminance styles. `git diff --check` passed.
`zverify` reported findings on unchanged lines.
