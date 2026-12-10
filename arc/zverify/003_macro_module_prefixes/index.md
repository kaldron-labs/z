# 003 Macro module prefixes

The source audit normalized all-uppercase prefixes on Z-owned C and C++
macros, including DLL export definitions, fixture paths, and conditional
test flags. The Zfix test drivers and launchers also use the requested
`Zfix_TEST_*` environment variable names.

[`macro_module_prefix`](../../../tools/zverify/cpp) checks authored C and C++
identifiers with an uppercase Z module or known component prefix followed by an
underscore. It covers compiler-supplied flags used in source, inactive
preprocessor branches, and token pasting. It skips comments, literals, and
prefixes outside the Z module and component names. The check reports the
expected name so callers and build definitions can be updated together.

The [style guide](../../../docs/style.md#casing-and-member-prefixes) specifies
the naming rule. The [regression fixture](../../../tools/zverify/test/cpp-test)
checks source locations, canonical spellings, and line suppression.

Verifier lint passed. Vitest passed 123 tests with one skip. A repository-wide
`zverify` run checked 1,755 authored C and C++ files and reported zero
`macro_module_prefix` findings. The 54 other findings in the change scan point to
lines that match the baseline. The archive and style documentation checks
passed. Clang also checked the PostgreSQL bitmap extension source against the
configured Z headers and local PostgreSQL server headers.

The configured Linux Clang debug build succeeded. All 139 selected CTest
tests and all 12 Zfix AF_XDP tests passed, with the AF_XDP tests running in a
private network namespace. All 15 Zfb and Zpb negative compile selectors
matched their baseline results. `Zfb_BAD_ALT_NAME` compiled with both
spellings despite the test's documented expectation of a compile error.
