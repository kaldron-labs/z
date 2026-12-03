# Verification of Z code, documentation and skills

The [implementation plan](plan.md) introduced
[`zverify`](../../../tools/zverify/cli.mjs) and its
[43-rule catalog](plan.md#check-catalog). The command combines C++ source and
Clang analysis with documentation links, archive navigation and skill
discovery. Directives apply at their authored source locations across all
three groups. An eligible header-guard comment repair is available with
`--apply`. Framework tests continue through the existing test commands.
Pass target paths directly after `zverify`, including paths selected by shell
globs.
Use `zverify --clean` to remove logs from previous runs under `.zverify/`.

[Contributor provisioning](../../../docs/dependencies.md#repository-verification)
installs the verifier and host analysis tools. Native Windows configuration
records a successful native build using the
[shared build-selection contract](../../../docs/build.md#build-configuration).

The Linux package suite passed all 29 tests, covering both locked package managers, launchers
invoked outside the checkout, incremental analysis, repair, and mixed-file
reports. Linux provisioning passed with both GCC and Clang in the consumer and
contributor profiles. The installed Linux `zm` audit checked 154 files and
returned status 2 with two default-context parse gaps. On separate checks,
`ZmRingMirror.cc` parsed with `--clang-arg=-include --clang-arg=sys/mman.h`,
and `ZmHeapTest.cc` parsed with
`--clang-arg=-DZmHeap_TEST --clang-arg=-Izm/test`.
The native Windows regression and installed Windows command are wired into CI
and require a Windows runner.

The [original candidate scan](draft.md) records the proposals considered.
The [readiness report](implementation_readiness_report.md) records the
disposition of all 15 findings.
