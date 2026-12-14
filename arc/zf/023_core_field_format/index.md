# Core field formatting

`Name`, `BytesFmt`, `NumberFmt`, `TimeFmt` and `Optional` are core
field properties. JSON retains its format shorthands. Its object and
custom value handlers keep their existing dispatch.
[Field properties](../../../zf/src/ZfStruct.hh)

TOML, YAML, and Cf use core field properties directly. Their field matchers
use the shared serialized-name lookup, including facet-specific names.

`ZfVField` adds one pointer to shared formatting metadata. Optionality,
boxing and field-selection flags fit alongside the existing writable flag.
The descriptor is 136 bytes on the Clang x86-64 build, up from 128 bytes.

Reflection print and scan use the field's serialized name and value
formatting. The call's format still controls separators and record and
vector tokens. `QuoteKeys` and `quoteKeys` opt into quoted output keys.
The scanner accepts quoted and plain keys.
[Format guide](../../../zt/README.md)

## Verification

The Clang Debug dependent build passed. The test run passed 465 tests
across 13 executables, including the TOML and FlatBuffers suites.
Memcheck reported zero errors and zero definite or indirect leaks for
`ZfStructTest`. The formatting test exercises the same field through the
typed printer, the runtime printer, and the runtime scanner.
