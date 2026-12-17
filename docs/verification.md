# Z’s verification layer

Z combines framework guarantees, static checks, and executable tests to
help reviewers decide whether a coding agent’s change is safe to merge.
[`zverify`](#run-zverify) checks source code, documentation, and the skills
that guide agents. [Builds and tests](#verify-behavior-before-handoff)
exercise the change in a specific configuration.

Lauren Tan’s [inverse pyramid of agent trust](https://x.com/poteto/status/2111133080526495985)
suggests spending the most effort preventing mistakes in the codebase
itself. A callback that outlives its caller illustrates how the four levels
work together in Z.

1. **Design the API to prevent mistakes.** When a callback needs to own
   an object, [`ZmFn`](framework.md#callbacks) can retain a `ZmRef` and
   pass the object to each invocation.
2. **Automate repeatable checks.** `zverify` can flag a returned lambda that
   captures a local variable by reference. Tests can exercise what happens
   when a callback is still queued at shutdown.
3. **Document the contract.** [AGENTS.md](../AGENTS.md) and the
   [development skills](../skills/README.md) point agents to rules about
   [shard ownership](io.md#cross-shard-handoffs) and [how long borrowed
   state must stay alive](io.md#lifetime).
4. **Focus human review on intent and trade-offs.** Should shutdown drain
   the callback or cancel it? Keeping an object alive answers only the
   lifetime question. A reviewer can check the intended behavior and ask
   for a regression test that makes it explicit.

## Run `zverify`

The [contributor setup](dependencies.md#repository-verification) installs
the verifier and its launcher. Run these commands from the checkout root
on Linux. On native Windows, use `scripts/zverify.ps1`.

| Scope | Command |
| --- | --- |
| Local changes since the last commit | `scripts/zverify --change HEAD` |
| Changes under one module relative to a branch | `scripts/zverify --change origin/main zm` |
| A file and its repository includes | `scripts/zverify zm/test/ZmHeapTest.cc` |
| All supported files in a module | `scripts/zverify --module zm` |
| This guide and its README link | `scripts/zverify README.md docs/verification.md` |
| Skill definitions and references | `scripts/zverify skills` |
| All supported files in the checkout | `scripts/zverify` |

`--change BASE` compares the working tree with a Git revision, including
staged, unstaged, and non-ignored untracked files. It selects whole files.
An existing violation outside the edited lines or in an included header
can therefore fail a change review. For moves and deletions, the verifier
also checks Markdown links that still point to the old path.

## What the verifier checks

The [check catalog](../tools/zverify/directives) defines the rule IDs used
in reports. Run with `--tap` to see each file’s list of checks.

### Source files

| Area | What `zverify` looks for |
| --- | --- |
| [Files and names](style.md) | Case-insensitive path collisions, filename case and module prefixes, header guards, line width, identifier length, macro prefixes, the `g_` prefix, and ACK/NAK spelling. |
| [C++ constructs](cpp.md) | Default lambda captures, anonymous namespaces in `.cc` files, named or scoped enums, integer constant macros, source-location builtins, function pointer typedefs, and ineffective SFINAE constraints. |
| [Class layout](style.md) | Public field order, member alignment, missing `m_` prefixes, mixed public and private data, direct access to another type’s private fields, and [heap and reference-counted base order](cpp.md#base-class-order). |
| [Framework APIs](framework.md) | Opportunities to use `ZmFn`’s built-in capture, `constexpr` spans, redundant `_z` suffixes, runtime use of `ZuAddr`, and singleton lookups outside the owning accessor. |
| [Storage and lifetime](framework.md#storage-and-lifetime) | Returned borrows of locals, escaping reference captures, use of cleared handles, null checks on non-null heap results, missing `ZtArray` heap IDs, and extra container nodes. |
| [Control flow](../skills/audit/references/control-flow.md) | Allocations inside loops, repeated pure expressions, and redundant iterator checks. |
| [Asynchronous I/O](io.md) | Static, temporary, or allocator-only multiplexers, possible cross-shard access, and [timer teardown](framework.md#timer-teardown) that needs review. |

The [source selector](../tools/zverify/source) covers authored module code,
including tests, examples, and utilities. FlatBuffers schemas (`.fbs`) get
filename checks only. Tree-sitter follows literal repository includes,
including those in conditional branches. It does not expand macros, instantiate
templates, or reproduce a compiler’s build configuration. Check diagnostics
for unresolved includes and places where the parser recovered from a syntax
error. Rebuild affected consumers when a header changes.

### Documentation and skills

| Area | What `zverify` looks for |
| --- | --- |
| Markdown | Broken local paths and heading anchors, including links from other documents to a changed target. External URLs are outside the check. |
| [Work archive](../AGENTS.md#work-archive) | Misplaced artifacts, malformed or duplicate phase numbers, missing indexes, and missing links from parent indexes to projects, phases, or artifacts. |
| Document roles | Incorrect casing of `README.md` or `EGM.md` and directory contracts written as READMEs. |
| [Skills](../skills/z-skills/SKILL.md) | Missing `SKILL.md`, invalid YAML frontmatter, invalid names or descriptions, name and directory mismatches, unclear activation criteria, and overly long entry points. |
| Skill discovery | Workflows unreachable from the skill index and supporting references unreachable from their skill’s entry point. |

## Interpret the result

| Exit | Meaning | Next step |
| --- | --- | --- |
| `0` | No proven violations or tool errors | Check the selected files, review suggestions, and any gaps in coverage. |
| `1` | At least one `proven` finding | Inspect the cited location, evidence, and guideline. Correct the violation and rerun the check. |
| `2` | A tool or invocation error | Resolve the error and repeat the run before relying on the result. |

The same rule can produce different verdicts. For `escaping_callback_borrow`,
returning a lambda that captures a local by reference can produce a
`proven` finding. Passing it to `defer` can produce `needs_review`. Trace
when the callback runs and whether the local is guaranteed to outlive it.

Use `--json` to inspect `findings`, `errors`, `files.selected`,
`files.dependencies`, and `diagnostics`. In TAP, `TODO` marks review
suggestions and `SKIP` marks checks that did not run. The `related checks`
result includes dependencies and findings on other paths.

By default, `zverify` leaves source files alone. With `--apply`, it can
correct a mismatched closing header guard comment in a selected header
and recheck the result. Review the diff. The [audit guide](../skills/audit/SKILL.md#static-verification)
covers intentional exceptions and scoped `@z{...}` directives.

## Verify behavior before handoff

For a code change, [build the affected targets](build.md) and run the
[suites that exercise the change](testing.md#build-and-run). On Linux,
`make test` runs enabled unit suites. `make itest` runs those first, then
enabled integration and interoperability suites. Check the module’s test
README for optional peers, fixtures, and benchmarks. Use sanitizers or
Memcheck for memory lifetime changes and benchmarks for latency claims.

The [pull request audit](../.github/workflows/zverify.yml) runs
`node tools/zverify/cli --norc --jobs 1 --change HEAD^1` on GitHub’s proposed
merge. Its first parent is the PR base. On pushes to `main`, the
[build workflow](../.github/workflows/ci.yml) runs foundation unit tests
on Linux and checks the verifier with ESLint and Vitest on Linux and Windows.

Report the commands and configuration used, the results, and any
unresolved findings or untested behavior so the reviewer knows what remains.
