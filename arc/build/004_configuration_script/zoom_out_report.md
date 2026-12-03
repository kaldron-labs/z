# Stage 5 · Initial zoom out review

## Initial review

**Recommendation: revise.** Two independent reviewers read the full [implementation plan](plan.md) and its six linked workspace documents. The architecture reviewer applied the zoom-out standard. The inventive catalyst examined trade-offs in the proposed design. They raised four distinct issues. Both flagged the timing of dependency probes.

| Finding | Architecture reviewer | Inventive catalyst |
| --- | --- | --- |
| 1. Feature probes before checkout | Major | Major advisory |
| 2. Provisioning a missing cross compiler | | Major advisory |
| 3. Running code generators during a cross-build | Major | |
| 4. Verifying CLI and menu equivalence | Major | |

## 1. Define which probes decide feature defaults

Plan lines 35, 46 and 54–58 ask the standalone menu to show probed defaults before cloning Z. Some checks in the checkout do more than detect installed packages. For example, configure links against specific Mellanox functions and checks that the Solarflare SDK can produce a shared module. A discoverable SDK can fail either check. [Configure probes](../../configure.ac)

The architecture reviewer proposed lightweight preliminary checks followed by authoritative checks in the checkout. This requires a rule for resolving disagreement, including how an interactive user can revisit a choice and how CI reports an explicitly requested feature that fails. The inventive catalyst proposed generating the standalone probes from definitions shared with configure. That makes stronger checks available before checkout and adds a regeneration step and a freshness check. Whichever approach is chosen, test with discoverable package metadata and an SDK missing a required link symbol.

## 2. Handle a missing compiler before inspecting its output

Subsequent decision: the cross-compilation example below is superseded. Probe-tool sequencing concerns apply only to native builds.

The initial plan at lines 31 and 55–58 used the selected compiler to determine the output platform before the dependency phase. On Linux, a caller can request Windows, supply the required prefix and still lack MinGW. Resolve the requested target and validate the prefix first. The subsequent decision settles classification from the current host OS and requested target OS alone. Then check or provision the toolchain for the selected target before testing target libraries. This can require two installation passes. Exercise this case with native GCC present and MinGW absent. Verify that interactive setup reaches the install decision and CI reports the missing compiler.

## 3. Identify build-machine code generators

Plan lines 33 and 42 require runnable build tools and propose checking a target-format binary. That check can pass even when a later make rule tries to run a Windows executable on Linux. For example, the Zfb integration build invokes the newly built zflatc to generate source. Inventory those generators, specify how the build obtains matching native executables, and verify a clean cross-build through a rule that actually runs one. [Zfb integration build](../../zfb/itest/Makefile.am)

## 4. Test the same configuration through both interfaces

Plan line 3 promises that the same choices produce the same build. Lines 27 and 50 test the parser and keyboard interaction separately. Feed both interfaces into one set of resolved options, then reuse the proposed configure recorder to compare the arguments and environment from equivalent CLI and menu runs. Include a debug build with qlog explicitly disabled to catch a later default overwriting the choice.

## Review context

[Proposal](zconfig.md) · [Decisions](decisions.md) · [TUI research](tui_research.md) · [Dependencies](../../docs/DEPENDENCIES.md) · [Build rules](../../docs/BUILD.md) · [Testing guidance](../../docs/TESTING.md)

## Stage 5 re-audit after the SDK ownership decision

The revised [plan](plan.md) assigns SDK discovery and capability checks to the standalone `zconfig`. The same checks supply menu defaults before checkout and validate selected dependencies after installation. Autoconf consumes the results. This resolves the original disagreement over where SDK checks run. Both fresh reviewers completed the revised plan and all six context documents.

| Severity | Finding | Suggested verification |
| --- | --- | --- |
| Major advisory | Probe tools can be missing when the menu needs them. Resolve target intent and check the selected compiler and discovery tools before computing dependent defaults. In interactive runs, provision the missing tools with consent or defer those questions. This can require a second installation prompt. | Compare defaults on a preprovisioned host with those on a host that initially lacks MinGW or pkg-config. |
| Major | Sections 3 and 4 specify CI and interactive installation behavior. Make the missing-dependency rule explicit for every unattended run, including QIR on a developer terminal with `--non-interactive`. | With a required dependency missing, verify a nonzero exit and a diagnostic before installation or configuration in detached and explicitly unattended runs. |
| Nit | If offering a QuickFIX source install, reuse the repository's pinned recipe after checkout. [QuickFIX recipe](../../../zfix/interop/build-quickfix.sh) | Verify that the bootstrap and the interop fixture use the same patched SDK. |

The subsequent Stage 8 clarification resolves the native code-generator finding: the invoked copies of `zfbsave` and `zflatc` are built for Linux. Section 3 now includes the paired CLI/menu verification requested in Stage 8.
