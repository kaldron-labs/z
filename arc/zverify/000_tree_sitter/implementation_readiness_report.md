# Tree-sitter migration implementation readiness

**Verdict** — Ready for implementation. All ten findings have been addressed or withdrawn. The speed gain will be measured during implementation.

Three independent reviewers completed one round on lines 245–373 of the reviewed version of the [migration plan](plan.md), using its earlier sections as design context. The implementation and codebase reviewers applied the EGM implementation-readiness standard. The third reviewer checked clarity. The review accepts reduced semantic fidelity as a design decision. Its concern is whether an implementer can tell which outcomes the project intends to ship.

## Findings

Findings that mention fixtures concern development of `zverify` itself.
For example, the Zpkt fixture in finding 2 gives the verifier an XDP source
file and checks which headers it discovers. It runs no Zpkt program.
Runtime test programs and the static verifier each emit their own TAP for
`zprove` and run independently.

| ID | Status or severity | Plan lines | Finding and required revision |
| --- | --- | --- | --- |
| readiness-1-1 | Withdrawn | 263–283, 300–310 | The plan introduced a staged switch that the migration did not require. The revised plan replaces Clang directly in the existing CLI. The existing subprocess fixture exercises that CLI for cold and warm runs. [Fixture launcher](../../../tools/zverify/test/fixture) |
| codebase-1-1 | Addressed in plan | 300–310, 327–338 | The existing fixture asserts against Clang compilation records. The migration now replaces those assertions with an observable result: auditing the including source reports a known violation in the included header. [Zpkt fixture](../../../tools/zverify/test/source-test) |
| readiness-1-2 | Withdrawn | 287–291 | A new positive and negative fixture for every rule would expand the existing verifier suite regardless of parser. The migration can reuse existing examples. |
| codebase-1-2 | Addressed in plan | 287–291 | Unknown callback retention produces no finding. When the rule moves to Tree-sitter, remove the parameter annotation from the verifier and the codebase in the same change. [Rule migration](plan.md#rule-migration) |
| readiness-1-3 | Withdrawn | 319–324 | Repair of corrupt or concurrently replaced installations is a general installer issue that already exists with the Clang verifier. |
| readiness-1-4 | Addressed in plan | 249–255, 357–365 | Both verifiers run against the same pinned Zi change and Zm module with fixed arguments and paired cold and warm cache states. Compare median elapsed times. The parse budget has its own check. [Measurement procedure](plan.md#static-verification-acceptance) |
| readiness-1-5 | Withdrawn | 273–281 | Dedicated link and junction fixtures would broaden cache robustness testing for either verifier. |
| style-1-1 | Withdrawn | 304–306 | Parser bypass for FlatBuffers and documentation is existing behavior. The revised wording preserves it without requiring new fixtures. |
| style-1-2 | Addressed in plan | 317–319 | The contributor provisioning step now names pnpm and npm and requires each staged install to load the new grammar with install scripts disabled. |
| style-1-3 | Withdrawn | 270–283 | The plan names the five initial rules. Expanding verdict and source-location assertions for each would also apply to the existing verifier. |

## Review record

The codebase reviewer independently identified the subprocess fixture, removed JSON fields, and benchmark gaps. The style reviewer independently identified the memory criterion. Their overlapping findings are recorded once above. Findings 1, 3, 5, 7, 8, and 10 were withdrawn. Findings 2, 4, 6, and 9 were addressed in the plan. No implementation-readiness findings remain open.
