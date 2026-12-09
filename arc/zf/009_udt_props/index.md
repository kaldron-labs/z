# Format properties declared by a UDT

Format adapters use the shared `ZfStruct_Props` declaration to look up
defaults on the mapped value type. Rendered field properties override
defaults family by family. Parent writers resolve omission and layout
before emitting a member. Binary codecs use effective properties for
value tags, signatures, and typed elements.

The in-memory tests compare output against independently specified text or
wire bytes. The TOML, YAML, and Cf file tests check saved bytes and reload
through the public file API. The compatibility tests cover embedded JSON
in URI and CLI, positional CSV cells, and FIX scalar and multiple-value
mappings.

The configured Clang Debug build passed the focused format and file tests.
The module Make suites passed for zf (395 TAP tests), zv (42), zfb (53),
zpb (65), and zfix (73 CTest entries). The repository-wide `make test`
rebuilt dependents and passed all 31 enabled module suites.
The change-scoped source verifier exited successfully with two existing
review notes in [ZmAtomic.hh](../../../zm/src/ZmAtomic.hh#L391).

- [Implementation plan](plan.md)
- [Supported properties and roles](../../../docs/adapter_patterns.md#defaults-declared-by-a-udt)
- [XML property precedence](../008_xml/spec.md#properties-of-a-udt-used-as-a-field)
