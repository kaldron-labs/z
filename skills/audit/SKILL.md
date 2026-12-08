---
name: audit
description: Review Z C++ code for repository audit flags and repair demonstrated violations within the requested scope.
---

# Audit flags and fixes

Part of the repository guidance mapped in [AGENTS.md](../../AGENTS.md).

## Scope

- Audit scope: unless a request explicitly narrows it, every audit against these
  flags covers all repository-owned C++ source directories in each in-scope
  module, including `src`, `test`, `util`, `itest`, `example`, `bench` and
  `interop` where present. Include module-specific source directories
  documented by the module, such as the [Zpkt backends](../../zpkt/GUIDELINES.md).
  Inspect both uses and declarations relevant to each flag.

## Repair procedure
- Audit scope is not edit scope. For each repair, identify the requirement or
  observed failure, violated invariant, and owning component. Report unproven
  concerns; do not edit merely to clear a flag.
- If a finding appears to require a new accessor, callback signature,
  parser structure, or external format, reduce the case before editing
  consumers. Use one fixture with the valid idiom and a nearby genuine
  violation. Verify their locations and verdicts. When the checker
  misattributes ownership or execution, fix the checker and restore any
  workaround introduced for that finding.
- Establish the contract before adding validation, references, locks,
  containers, retries, or APIs. Respect caller responsibilities and framework
  guarantees; validate untrusted input at its boundary without rechecking
  states guaranteed by types.
- Make the smallest demonstrated fix. Judge storage by actual bounds and
  workload, and account for added allocations, copies, references, lookups,
  and hot-path work.
- Preserve unrelated code, tests, diagnostics, standard streams, and
  platform-normalizing APIs. Test an agreed invariant or reproduced failure,
  not a speculative new contract.
- Review every changed line for necessity, then verify the intended behavior
  on relevant platforms using the current build configuration. A green build
  does not justify scope expansion. When reverting, remove the named change
  and its direct dependents without disturbing other work.

## Find the applicable flags

For a focused review, open the topics touched by the change. For a full audit, check every topic.

- [Names, declarations, casts, encapsulation, and obsolete code](references/code-structure.md)
- [Storage, capacity, heap allocation, intrusive containers, and copying](references/memory.md)
- [Algorithms, asynchronous work, contention, and scheduler liveness](references/control-flow.md)
- [Errors, framework APIs, and loadable modules](references/framework.md)

## Static verification

Treat static or temporary `ZiMultiplex` instances and multiplexers created
solely to obtain allocators as red flags. Check static and temporary owners
for multiplexer members. Trace each buffer allocator to the running
workload's multiplexer and check that transport buffers retain the provider's
backing and registration. Check that the hub registers allocators at startup
and exposes them through accessors. Flag allocator parameters forwarded
through callers that already have a path to the owner.
See [allocator registration](../../docs/io.md#allocator-registration).

Run `scripts/zverify --module zm` for a full module audit or
`scripts/zverify --change BASE` for a change review. On native Windows
use `scripts/zverify.cmd`. Pass target files or directories to narrow the
review. Add `--jobs N` to verify files concurrently. Check each finding's
source evidence and inspect any gaps that affect the requested rules. Use
`--json` for structured findings, `--tap` for per-file check results, and
`--apply` for authorized, eligible source repairs.

For target-dependent code, select the build with `--compile-commands BUILD`
and inspect `coverage.compilations` in the JSON report. Identify the recorded
command, standalone fallback, and explicit overrides when reporting a gap.
A Linux parse can skip the Windows IOCP body. Verify that body with a
Windows-target command and distinguish parsing from native execution.

A line comment, block comment, or Markdown HTML comment can contain one or more
`@z{...}` tags anywhere in its text. For example, use
`@z{push; disable: line_width identifier_length}` to save and change the check state.
Use `@z{pop}` to restore the saved checks or `@z{enable: line_width}`
to restore an individual check.
Commands execute left to right, and each file begins with every check enabled.
Use `// @z{suppress: line_width, identifier_length}` to suppress findings
on that line. Add `/* @z{nr} */` after a C++ callback parameter, before the
comma or closing parenthesis, to declare that no copy of or reference to the
callback can survive the call. Arguments passed to that callback have their
own lifetimes.

An instance method may retain a callback until its receiver is destroyed.
A reference capture is safe under this default when its target outlives the
receiver. For automatic objects in one block, the earlier declaration survives
the later one. For a pointer receiver, compare against the pointee's lifetime.
Free functions and static methods have no receiver lifetime bound.
The verification plan lists the public check IDs and exit codes.
[Directive syntax and check catalog](../../arc/skills/000_new_environment/plan.md#intentional-code-and-lint-suppressions)
