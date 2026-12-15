# String template arguments

The [redundant_z_suffix check](../../../tools/zverify/syntax-rules) matches
direct string literals against the corresponding `ZuString` parameter in a
visible template declaration. It also checks parameter defaults. Unresolved
or ambiguous declarations, compound expressions and `auto` arguments such as
[Zf field defaults](../../zf/037_time_defaults/index.md) are left alone.

[Regression tests](../../../tools/zverify/test/cpp-test) cover declarations
in included headers, qualified names, parameter packs, function templates
and suppression. Node lint passed and Vitest reported 140 passes and one skip.
