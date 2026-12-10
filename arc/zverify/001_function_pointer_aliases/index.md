# 001 Function pointer aliases

The source sweep converted 57 explicit C++ function pointer typedefs and
three aliases of factory pointer types. The public C bitmap header retains
its two callback typedefs for C consumers.

[`function_pointer_typedef`](../../../tools/zverify/syntax-rules) checks
authored C++ typedef declarators against the
[function pointer alias guideline](../../../docs/cpp.md#function-pointer-aliases).
It follows declarator precedence and recognizes Windows calling-convention
macros. Type aliases that require semantic resolution and declarations
that Tree-sitter fails to recognize are outside the check. The source sweep
found one such parse miss in [ZrlEditor.hh](../../../zrl/src/ZrlEditor.hh)
and converted it with the other aliases.

Verification covered the zverify lint and Vitest suite, a scan of 1,952
module files with zero findings for the new rule, and the documentation
checks. The Linux Clang debug build compiled the affected targets, and all
41 Zm unit tests passed. Clang Windows-target type comparisons with stub
SDK types confirmed all 20 calling-convention aliases, and GCC compiled
the public bitmap header as C23.
