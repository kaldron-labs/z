# Repair Zf verifier findings

Enforced the runtime metadata field-code constraints with defaulted integer
template parameters. Kept the per-specialization metadata caches in their
templated accessors. Added not-retained annotations for synchronous callbacks
and scoped exceptions for dependent calls the verifier cannot resolve.
Replaced default captures with explicit reference captures.
[Field metadata](../../../zf/src/ZfStruct.hh)

Made CLI parser data private and migrated callers to `root()` and `argc()`.
The `LongWords` constant accounts for the minimum bitmap storage.
Passed the source, limits, and diagnostic state directly to the TOML and YAML
scanner implementations. Shortened test fixture identifiers and reordered
field declarations where applicable. [CLI parser](../../../zf/src/ZfCLI.hh)

The [large AST reader repair](../../skills/009_large_clang_asts/index.md)
restored semantic coverage for six Zf test translation units.

All 13 Zf unit tests passed. Clang also checked the four changed downstream
translation units in Zi and Zum.

`zverify --module zf` covered 44 files and reported zero findings, errors,
or coverage gaps.
