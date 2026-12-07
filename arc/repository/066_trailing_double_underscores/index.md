# Preserve trailing double underscores

Reviewed patches and path changes for the 20 commits from `87fd537f3`
through `667f1b610`, plus the working tree. The commit patches contained
no removals of trailing-double-underscore names. The working tree renamed
four [editor helpers](../../../zrl/src/ZrlEditor.cc). Restored
`isupper__`, `islower__`, `toupper__`, and `tolower__` at their
declarations and call sites while keeping file-local linkage.

[`zverify`](../../../tools/zverify/cpp.mjs) counts the full identifier
against the 28-byte limit. An overlong name ending in double underscores
now gets guidance to shorten its stem and preserve its suffix. The
[regression](../../../tools/zverify/test/cpp.test.mjs) checks declarations,
macros, inactive source, and `--apply`. The [style guide](../../../docs/style.md#trailing-underscores)
and [audit guidance](../../../skills/audit/references/code-structure.md#code-structure)
record the repository convention.
