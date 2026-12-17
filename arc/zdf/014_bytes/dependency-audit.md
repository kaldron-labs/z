# Zdf 014 dependency audit

`scripts/zverify --json --module` reported zero findings and zero verifier
errors after the repairs.

| Module | Files checked | Baseline findings resolved |
| --- | ---: | --- |
| Zcomp | 72 | Five broken links to Markdown headings in the [drift report](../../zcomp/001_sizing_api_audit/2026-12-17_DRIFT_REPORT.md) |
| Zdb | 65 | 37 declaration alignment, 14 unnamed array heaps and ten misleading multiplexer lifetime reports |
| ZdbSL | 18 | Two declaration alignment and 22 unnamed array heaps |

The lifetime reports arose from same-type prvalues initializing automatic
array elements. A reduced case compiled with a deleted move constructor,
which confirms direct construction. The verifier reported both that valid
case and a neighboring true temporary used only to obtain an allocator.
The saga fixtures now use braced initializer lists for the array elements.
Each array still contains a separate multiplexer per startup attempt.
See [ZdbSagaTest.cc](../../../zdb/test/ZdbSagaTest.cc#L1874).

The static checks still report coverage diagnostics for some generated,
test-local and conditional includes and for syntax recovery. Clang used the
existing `clang-module-audit` compilation commands with `-fsyntax-only` to
check the touched Zdb and SQLite translation units. The configured
`clang-debug` Zcomp unit, integration and interoperability suites passed.
The Zdb and SQLite unit and integration suites were outside these focused
dependency checks.
