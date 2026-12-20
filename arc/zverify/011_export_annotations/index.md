# Component export annotations

During work on [shared dataframe batches](../../zdf_arrow/001_vector_schema/implementation.md),
Tree-sitter treated `ZdfAPI` in `class ZdfAPI BoundRead` as the class name.
Recovery lost the body. A deliberately misnamed private member went
unreported. Blanking that single token exposed the bad name and six
misaligned members in the working copy of [ZdfRead.hh](../../../zdf_db/src/ZdfDBRead.hh).
The alignment correction belongs to the separate dataframe repair.

The [parser](../../../tools/zverify/tree-sitter) uses the comment and
literal mask to find component export annotations on named class, struct
and union definitions. It replaces only the annotation with equal-width
spaces in Tree-sitter's input. Checks and diagnostics use the original
source offsets. The cache fingerprint includes the masking code. The
[base order check](../../../tools/zverify/base-order) can use the parsed
owner directly, so it no longer rescans braces to recover nested owners.

The [regression test](../../../tools/zverify/test/tree-sitter-test) checks
private member names, alignment, base order and exact locations with CRLF
line endings. It includes a real class name ending in `API`, an aligned
class and a following declaration. The old parser failed the test.
The [nested owner test](../../../tools/zverify/test/cpp-test) also passes.
`pnpm --dir tools/zverify lint` passed. `pnpm --dir tools/zverify test`
reported 144 passes and one Windows-only skip on Linux. Local setup and
its `--check` passed. A fresh parse of 233 files and a second run through
the installed launcher with 233 cache hits agreed on all results.

## Scope of the improvement

Both checkers saw the same 18 selected C++ files and 215 dependencies.
The changed-line count uses the working tree against `616dc43ed`,
including changes that predate this repair.

| Diagnostic sites | Before | After |
| --- | ---: | ---: |
| All parser notices | 2,793 | 2,168 |
| Parser notices in ZdfRead.hh | 47 | 2 |
| Parser notices on changed lines | 92 | 6 |
| Unresolved includes | 6 | 6 |

Four changed-line notices point to the empty first argument of `ZfStruct`
and two to `= {}` default arguments. Both remaining notices in ZdfRead.hh
are existing default arguments in FollowCtrl. The include resolver could
not locate ZiTest.hh at three sites, ZiTestDir.hh at one, or the generated
ZBuildConfig.hh and ZVersion.hh. These diagnostics still limit coverage.

The corrected checker reports 54 member alignment findings in ZdfStore.hh,
ZiFile.hh, ZiIOBuf.hh and ZiMultiplex.hh and three field order findings in
ZfTuple.hh. A separate run with the corrected checker on a clean checkout
of `616dc43ed` matched all 57 by file, rule, evidence and source text.
They are outside the selected files. The check exits with status 1 for
those findings and reports zero scanner errors.
