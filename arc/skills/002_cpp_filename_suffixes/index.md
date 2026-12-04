# C++ filename suffixes

The [naming rule](../../../docs/style.md#casing-and-member-prefixes) and
[`zverify`](../../../tools/zverify/source.mjs) permit one or more trailing
underscores or one lowercase word after an underscore on C++ library and
unit-test basenames. Module-prefix, include-guard, and case-insensitive
collision checks still apply.

The [regression test](../../../tools/zverify/test/source.test.mjs) exercises
both accepted suffix forms in source and test directories and rejects
uppercase, numeric, and multiword suffixes.

`zverify` also permits the `Ztc` prefix in other modules. A regression test
covers source and test files with that prefix, an unrelated prefix, and an
invalid suffix on a `Ztc` file.

A repository-wide scan of 1,597 source files cleared five additional
casing findings and 22 module-prefix findings. The scan left 158 casing
findings and eight module-prefix findings. The subsequent
[SQLite module rename](../../zdb_sl/002_module_rename/index.md) clears
those eight prefix findings.
