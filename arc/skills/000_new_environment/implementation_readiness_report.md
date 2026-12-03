# Implementation readiness review of zverify

**Stage 9 complete. All 15 findings are closed.** The final plan covers static verification and the verifier’s package regressions. Framework suites use the existing Make, CTest and zprove entry points.

The implementation-readiness, codebase-details and style reviewers completed
round 1 with all 16 linked baseline files. The first two reviewers used the
EGM Implementation Readiness Standard and the third used the style persona.
The dispositions below reflect the author's subsequent decisions. Section
references point to the revised [implementation prescription](plan.md#detailed-implementation-plan).
The independent review covered the C++ checks and suite adapter. The revised
plan adds documentation and skill check groups to the same `zverify` command,
with a shared directive interpreter and package regression suite.
The runner evidence uses commit `6230e33d` and Linux CTest probes.

### Closed by scope decision

**Finding 1. Header freshness.** The checker reads the checked-out headers
directly. Staged build headers fall outside the static inspection path.

**Finding 2. Installation and package tests.** Provision `zverify` through
`zconfig` and exercise its launcher and check groups against target fixtures
in the package tests. Checkout isolation and rollback after a failed upgrade
were additional review proposals outside the agreed scope.

**Finding 3. Compilation database.** Closed. `zverify` owns its Clang inputs
and refreshes its checkout-local AST cache as needed. Its dependencies are the
selected sources, their headers and the verifier's analysis settings. The
user's build configuration applies only when running existing framework tests.
[Incremental AST cache](plan.md#incremental-ast-cache)

**Finding 4. Align Windows build selection with Linux.** Slice 5 retains the
native PowerShell build-recording change and its Windows regression. Framework
test selection remains with the existing build and test commands.
[Implementation slice 5](plan.md#5-align-windows-build-recording-and-qualify-the-installed-cli)

**Finding 5. Declare contributor verification dependencies.** Resolved in the
plan. Contributor setup provisions host Clang, GNU Global and Universal Ctags.
A contributor can build Z with GCC while `zverify` uses Clang. A consumer
selects the compiler needed for the build. Slice 1 covers both compilers and
both profiles and checks the repository's macro tag rules.
[Implementation slice 1](plan.md#1-install-the-cli-and-deliver-the-first-working-checks)

**Finding 6. Explain the exit status to the caller.** Resolved in the plan.
Every failure carries its cause on stderr. The optional JSON report goes to
stdout. Regression tests exercise the exit status and diagnostics together,
including a required analysis tool failing alongside a known violation. [Result contract](plan.md#report-and-repair)

**Finding 7. Markdown parsing and link repair.** Local link and anchor
validation belongs to the documentation group in `zverify`. It reports broken
references in both documents and skills for author correction. Skill Markdown
also receives metadata and discovery checks as applicable. Both groups use
the same Markdown parse and file-local directive state.
[Documentation checker](plan.md#6-deliver-the-documentation-integrity-checker) · [Skill checker](plan.md#7-deliver-the-skill-authoring-checker)

**Finding 8. Test port allocations.** Closed as out of scope. The original
candidate scan proposed a fixture policy check. The author removed it from
the verification plan.

**Finding 9. Planning-question identity.** Comparing planning-question identity across
revisions remains outside the documentation integrity checks.

**Finding 10. Source evidence for allocation and ownership.** Resolved in the
plan. Cite the allocation and loop, the node and retained reference, or the
transfer and subsequent use. A finding establishes what those lines show.
Questions the source leaves open are identified for review. Paired source
fixtures test the checker. An author can control individual checks with
[file-local verifier commands](plan.md#intentional-code-and-lint-suppressions).
[Implementation slice 4](plan.md#4-add-lifetime-performance-and-shard-inspection)

### Final dispositions

**Finding 11. Exact suite invocation.** Closed by removing the proposed
framework test subcommand. Skills use the existing suite-specific entry points.
[Skill command mapping](plan.md#skill-to-program-mapping)

**Finding 12. Per-test reporting.** Closed by removing the proposed results
adapter. CTest and zprove provide framework results and diagnostics. The
runner observations below document the behavior examined during review.

**Finding 13. Concurrent suite runs.** Closed by the same scope decision.
The static verifier does not select or run suites in a shared build directory.

**Finding 14. Per-slice file lists.** Resolved. Each slice identifies the
repository-relative files to create or modify, including both lockfiles,
platform integration and regression tests. The plan lists generated
artifacts once. [Implementation plan](plan.md#detailed-implementation-plan)

**Finding 15. Redundant acceptance prose.** Resolved. Slice 5 now records the
installed CLI checks and the Windows build-recording regression.
[Implementation slice 5](plan.md#5-align-windows-build-recording-and-qualify-the-installed-cli)

### Runner and CTest evidence

The [runner fixture](../../../packaging/tests/test-residue.mjs) passed on Linux
with installed zprove 0.2.0 and with sources from the pinned v0.1.0 tag.
The adapter streams both output channels to CTest and saves them under the
retained working directory when zprove runs. Exit 2 also covers an
unrecognized failure report. The original zprove output remains available
for diagnosis. [Adapter](../../../scripts/run-zprove.mjs)

| Case | Adapter exit | Observed evidence |
| --- | ---: | --- |
| Passing test, including mixed pass/skip | 0 | Successful workspace cleaned up |
| Failed assertion, bad plan or bailout | 1 | Assertion description, plan mismatch or bailout reason |
| Emitter exit 23 or SIGTERM | 1 | Original process exit or signal |
| Staging, interpreter launch or CLI failure | 2 | Missing path, OS launch error or CLI exception |
| Missing prerequisite or successful whole-test skip | 77 | Skip reason |

With CTest 4.5.1 and the repository's registration function, a native Z test
passed, a whole-test skip produced a skipped case, and both a program exit 23
and a missing interpreter produced failed cases. The JUnit `system-out`
element contained the corresponding diagnostics. The suite process exited 8.
A separate two-test run with `--parallel 1 --stop-on-failure` listed both tests
in the pre-run inventory and wrote only the first, failed test to JUnit.
These checks exercised the adapter and result format on Linux.
[CTest registration](../../../cmake/ZTests.cmake) · [Suite invocation](../../../scripts/cmake-make)

### Traceability

IDs below identify the reviewer, round and original finding number in each
completed return. The numbers at right refer to the consolidated findings above.

| Reviewer | Stable finding IDs → consolidated item |
| --- | --- |
| Implementation readiness | readiness-1-1 → 1, readiness-1-2 → 2, readiness-1-3 → 4, readiness-1-4 → 6, readiness-1-5 → 7, readiness-1-6 → 8, readiness-1-7 → 10, readiness-1-8 → 12 |
| Codebase details | codebase-1-1 → 2, codebase-1-2 → 3, codebase-1-3 → 4, codebase-1-4 → 5, codebase-1-5 → 8, codebase-1-6 → 10, codebase-1-7 → 11, codebase-1-8 → 12, codebase-1-9 → 13, codebase-1-10 → 14 |
| Style | style-1-1 → 8, style-1-2 → 9, style-1-3 → 10, style-1-4 → 12, style-1-5 → 15 |
