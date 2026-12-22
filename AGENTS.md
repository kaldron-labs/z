# Working in Z

## Before writing or reviewing code

1. Read [docs/guidelines.md](docs/guidelines.md) for Z's engineering priorities.
   For C++ source, headers, examples, and tests, also read the relevant sections
   of [docs/cpp.md](docs/cpp.md) and [docs/style.md](docs/style.md). These are
   repository rules and take precedence over generic C++ conventions and
   conflicting examples in nearby code.
2. Read the relevant sections of each affected module's `GUIDELINES.md` if
   present, checking the module root and its `docs/` directory. For example,
   see [zpkt](zpkt/GUIDELINES.md), [zquic](zquic/GUIDELINES.md), and
   [zutcp](zutcp/GUIDELINES.md). Repeat this check when adding a module to scope.
3. Use the table to open task-specific rules before making the relevant
   implementation decisions. Read the relevant sections directly in each guide.

## Find the applicable rules

Use the [development skill index](skills/z-skills/SKILL.md) to select a workflow by task.

| When the task involves | Open |
| --- | --- |
| Choosing types, containers, strings, storage or ownership, errors, callbacks, metadata, synchronization, timers, or persistence | [docs/framework.md](docs/framework.md). Before choosing an STL or third-party facility, check the [API comparison](docs/z_stl_boost_folly_bde_rust.md#contents) for a Z equivalent. |
| Adding, maintaining, or testing Node.js scripts and programs | [docs/node.md](docs/node.md) |
| Changing I/O, Rx/Tx ownership, dispatch, cross-shard handoffs, lifetime, or teardown | [docs/io.md](docs/io.md) and the relevant I/O sections of [docs/framework.md](docs/framework.md#io-and-system-integration). |
| Changing build files, placing code or tests, configuring, building, debugging, or preparing a PR | [docs/build.md](docs/build.md). See [docs/dependencies.md](docs/dependencies.md) for toolchains, libraries, and optional peers. |
| Writing or running tests, setting up fixtures, or checking interoperability and benchmarks | [docs/testing.md](docs/testing.md) and the affected test directory's README when present. |
| Reviewing code for repository policy violations, auditing, or fixing flagged code | [skills/audit/SKILL.md](skills/audit/SKILL.md), especially the sections that match the change. |

Library code lives in `<module>/src`. Put unit and Z-to-Z integration tests
in `<module>/test`. Reserve `<module>/itest` for interoperability tests and
`<module>/interop` for the independent peer tooling they use.
Top-level build inputs are `CMakeLists.txt`, `CMakePresets.json`, and `cmake/`.
Use `zconfig.sh` on Linux and `zconfig.ps1` on Windows. See [README.md](README.md)
for platform setup.

## Work archive

Start at [arc/index.md](arc/index.md). Each module or project has its own
directory and index. Use `arc/build/` for shared build work, `arc/repository/`
for repository-wide work, and `arc/arc/` for work on the archive itself.

Within each project, number phases chronologically from `000`. Give each
phase a short snake_case name describing the work, such as
[`arc/zhttp/021_replay_policy_guards/`](arc/zhttp/021_replay_policy_guards/index.md).
Keep plans, findings, and other artifacts in the phase directory. Summarize
the work in its `index.md` and link supporting artifacts, source code, and
documentation as needed. Keep the archive usable from a repository checkout.
Add the phase to the project index and each new project to the top-level
archive index.

## Before handing back code

Review the final diff against the applicable repository and module rules.
Check the changed declarations and naming, choices of Z APIs and types, and
any ownership or allocation changes against the corresponding guide.
Use [docs/testing.md](docs/testing.md) to select checks for the affected
behavior. Report the checks run and any required verification still pending.
