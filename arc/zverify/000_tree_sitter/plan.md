# Migrate zverify to Tree-sitter

**Status** Implemented and verified. [Migration results](verification.md)

**Date** 2026-12-08

## Overview

Replace Clang AST analysis, compiler-driven include discovery, and the
GNU Global and Universal Ctags stages used by `zverify` with a file-oriented
Tree-sitter pipeline to make source audits faster. The project accepts lower
diagnostic accuracy and fewer detected violations in exchange for speed.
The verifier's purpose is to reduce the risk of guideline violations.
[Current rule inventory](checks.md)

Runtime test programs and the static verifier each emit TAP for `zprove`.
`make test` runs the programs. Coverage defaults to off. The `zconfig`
build options are **Coverage** (`--build-coverage`, `-C`) and **Profiling**
(`--build-profiling`, `-p`). Static verification runs independently of
both options. [Build configuration](../../../docs/zconfig.md)

## Goals

- Use Tree-sitter as the sole C++ grammar parser. Preserve the existing
  source-text, path, Markdown, archive, and skill checks where they already
  serve their purpose.
- Invoke Tree-sitter at most once per canonical repository C++ file per CLI
  invocation, including overlapping selections, shared includes, and
  `--apply`. A fresh cache hit must make zero parser calls for that file.
- Reuse the parser and grammar across different files in a run. Reuse
  Tree-sitter-derived syntax across separate processes as long as it remains
  fresh, including when a different selection or include graph reaches it.
- Retain the 48 rule IDs and implement all 23 Clang-backed rules
  using Tree-sitter. Preserve proven findings for supported patterns
  where the available evidence is conclusive. Use review findings for useful
  candidates that depend on unresolved semantic facts.
- Add `tree-sitter` as an external dependency of the `zconfig` contributor
  profile on Linux and Windows. A configured contributor checkout should
  audit C++ without invoking a compiler or tag indexer.

## Critical user journeys

- In a cold run, two selected translation units reach the same header through
  different include paths. The header is parsed at most once and reported once.
  A second process checks the same tree with zero parser calls and equivalent
  findings, related locations, and inspected files.
- After a shared header changes, a subsequent audit parses that header once
  and reuses the unchanged sources and headers. Rules that consult the changed
  header recompute their results from the current syntax.
- On a branch containing platform-specific code, an audit without a build
  directory follows recognizable repository includes and checks authored code
  in each conditional arm. Findings that depend on an uncertain
  configuration or binding receive review status when the source supports a useful finding.
- With `--apply`, a selected header's supported closing guard comment is
  repaired and checked against its final bytes on the first parse. A
  conflicting edit detected by the pre-write digest check is reported and
  the repair is skipped.

## Technical plan

### Parser and persistent syntax

Use `web-tree-sitter` with the official C++ grammar's WASM artifact. A
temporary Node.js 26.13.1 probe installed `web-tree-sitter@0.27.2` and
`tree-sitter-cpp@0.23.4` with scripts disabled, loaded the packaged grammar
WASM, and parsed a small translation unit with ABI 14. These are candidate
pins. First validate the Node.js 22.12 runtime floor, both package managers,
Linux and Windows install paths, and representative Z syntax. If the
candidate pair fails, resolve compatible official artifacts and rerun
these checks before proceeding with the implementation. Resolve the WASM through
package resolution and initialize lazily on the first cache miss. The
contributor install probe should initialize the runtime, load the grammar,
and parse a fixture without invoking a native toolchain.
[WASM binding and loading](https://github.com/tree-sitter/tree-sitter/blob/master/lib/binding_web/README.md)
· [Official C++ grammar](https://github.com/tree-sitter/tree-sitter-cpp)

A run-scoped syntax store owns one parser and a map from canonical repository
paths to in-flight or completed loads. Register each load before reading or
scheduling it. Normalize overlapping paths and repository include aliases
against the checkout inventory, collapse aliases to the same real path,
and exclude targets outside the checkout. Memoize failed loads as well.
The parser sees one immutable UTF-8 source snapshot per file. Each cold load parses that snapshot once, walks the
tree once to produce a compact syntax projection, then releases the WASM
tree. Reset parser state after a failed or cancelled parse before using it
on another file. Index declarations and direct include edges once per run.
Use the index for cross-file lookups and give each idle worker one file
projection and the evidence relevant to its task. Release full projections
after their last consumer. Keep compact index entries and completion
records. The syntax store alone calls `parse()`.

Keep a single versioned projection per canonical path under
`.zverify/tree-sitter/`. The projection is a portable representation of
Tree-sitter output for this verifier. It stores node kinds and grammar field
roles used by rules, ordered syntax ranges, include and conditional
directives, and localized error and missing-node ranges. Keep offsets tied to
the exact source snapshot and normalize to the existing reporting convention
at the parser boundary. Reuse `context.read` and location helpers for input
and findings. Test non-ASCII text, BOM, and CRLF against real binding offsets
before writing the format. Stable references inside one projection use node
indexes and source ranges.

Name each slot by the SHA-256 of the repository-relative canonical path.
Use a JSON envelope with the source digest, parser and grammar identity,
projection schema version, and payload checksum. Hash the source bytes
already read. Fingerprint the package binding entry, runtime WASM, grammar
WASM, parser options, and projection builder once per process before any
cache lookup. This requires no WASM initialization. Use parent indexes
and half-open UTF-16 source offsets for projected nodes. Validate the
envelope and projected structure before returning a hit. Parser, grammar, or
schema changes invalidate the affected slots. Timestamps alone cannot
establish freshness. An include, build selection, or rule change refreshes
run-time decisions. It invalidates a file's syntax only when its input bytes
or projection identity changes. Store syntax and authored facts only.
Recompute include resolution, evidence, directive suppression, findings, and
reports every run.

The public API supports incremental parsing with a live tree and explicit
edits to the same document. Persist the projection through a supported
application format across CLI processes. A modified file gets one fresh
parse. Reusing the parser object and language across unrelated files avoids
reinitialization overhead. A warm run can load its projections without
initializing WASM.
[Tree-sitter incremental parsing](https://tree-sitter.github.io/tree-sitter/using-parsers/3-advanced-parsing.html)
· [WASM binding API](https://github.com/tree-sitter/tree-sitter/tree/master/lib/binding_web)

Publish cache entries atomically using temporary files beside their
destination. Concurrent processes may each parse a cold file once. A reader
must see a complete matching entry or treat it as a miss. An older writer
that finishes late can at worst cause a later cache miss. A corrupt,
unreadable, or unwritable cache must permit an equivalent in-memory run
when source reading and parsing succeed. Use ordinary cache directories
and slot files. Treat symlinked or reparse-point cache entries as
unavailable. Keep the existing log-only
`--clean` behavior and document manual cache reset. Overwrite old versions
in place. Explicit cache reset also reclaims entries for deleted paths.
Partial selections retain reusable state for unselected files.

### Include discovery and analysis

Starting from selected files, resolve quoted includes relative to the
including file first. Then apply the Z header mapping to either quote style
with `zof/` and to bare angle names such as `<ZuSpan.hh>`. Populate the
mapping from module `src/` and the Zpkt `afp`, `dpdk`, `mlx`, `sf`, and
`xdp` roles, using the existing tracked and unignored worktree inventory
and exact repository path spelling. Multiple matches are ambiguous. A
quoted project header found only via a prior build-specific include flag
is a documented gap unless it resolves by the rules above. For example,
`"ZiTestResidue.hh"` in `zws/test/ZwsH1HubTest.cc` previously depended on
`-Izi/test`.

Traverse recognizable literal directives in every authored arm. Deduplicate
cycles and shared dependencies by canonical path. Track nested arm identities
and preserve an implicit fallthrough arm for a conditional without `#else`.
Carry record access state through each arm and merge only identical states
at a join. Keep include-edge provenance with cross-file evidence. A proven
join requires evidence visible on every applicable path with consistent
binding and access. Use review or omit candidates with uncertain provenance. An
unresolved project include, ambiguous mapping, unsupported macro include,
or grammar recovery region weakens only evidence that depends on it. Report unresolved project includes and relevant parse errors at their source locations. External and generated headers are outside the
authored-source dependency closure. Keep their unresolved declarations
unknown. Use tracked sources reached by the same resolver for cross-file
evidence. List reached repository headers in the JSON file summary and
report each with the usual per-file checks.

Use local lexical binding, declarator shape, explicit type spelling, and
unambiguous matching declarations from reached headers where a rule needs
them. Treat overload resolution, template instantiation, implicit conversions,
compiler built-ins, and expansion-generated declarations as unknown. Use
branch-aware evidence for member ordering and access, and drop candidate
findings that depend on combining exclusive arms. Prefer a narrower proven
pattern over approximating compiler semantics. Suppress unsupported cases
when the syntax provides too little evidence for a useful review item.
Track those deliberate limits in the rule table and fixture expectations.
Continue checking intact syntax around recoverable grammar errors. Treat
failed parser initialization, unreadable input, or a parser failure that
prevents analysis as execution errors. A routine limitation must not turn a
clean PR audit into an execution failure or make unavailable analysis appear
to have passed.

### Rule migration

Continue running the existing source half of `identifier_length`, including
the macro-name scan and its 28-byte limit. Use current directive suppression,
evidence, statuses, and rule IDs for all rules. Use the existing rule examples
when comparing findings. Update expectations where loss of Clang semantics
deliberately changes the result. General improvements to the verifier's own
test suite are outside this migration.
[Per-rule fidelity analysis](checks.md)

| Rules | Patterns checked with Tree-sitter |
| --- | --- |
| `identifier_length`, `ack_nak_spelling` | Check authored declaration names. Keep the token-pasting exemption and use authored source locations. Expansion-only names are unavailable in authored source. |
| `struct_field_order`, `private_member_prefix`, `mixed_member_access` | Track record defaults and access labels across compatible arms. Check direct fields and member functions. Withhold findings requiring certainty about macro-injected member or access sequences. |
| `sfinae_default`, `sfinae_predicate` | Match direct unnamed helper defaults and explicit predicate forms. Require direct syntactic evidence for the policy violation. Alias forwarding and uncertain redeclarations yield review or no candidate. |
| `constexpr_span`, `extra_container_node` | Check explicitly spelled object declarations and simple unambiguous aliases. Require value declarators for owning containers and keep review status for container findings. Skip cases that require type deduction or resolving an unknown alias. |
| `allocation_in_loop` | Check direct non-placement `new` in written loops and preserve the literal one-shot `do` exception. Add review candidates for simple visible factory or default-argument allocations only if the target is unambiguous. |
| `runtime_zuaddr`, `nonnull_heap_check`, `redundant_iterator_check` | Match qualified calls or locally typed receivers tied to known declarations, and recognize explicit evaluation contexts and adjacent null tests. Use review for uncertain evaluation context, framework type identity, or overloaded operators. |
| `repeated_pure_read` | Compare adjacent initializers over the same explicitly typed, nonvolatile built-in locals and integer literals, with binding-aware shadowing and type checks for the supported operators. |
| `zmfn_single_capture`, `singleton_lookup`, `multiplexer_lifetime` | Use explicit framework types, direct factory or accessor calls, and local owner, storage, and capture facts. Use review for deduced captures, indirect owner calls, or uncertain allocator-only use. |
| `friend_member_access`, `invalidated_handle_use`, `returned_local_borrow` | Use visible member ownership, binding of direct clear-and-use sequences, and direct returns of a local address or reference. Use review where aliasing, call effects, or owning conversion is uncertain. |
| `escaping_callback_borrow` | Report a returned lambda that captures an automatic local by reference. Flag a reference capture visibly stored for later use or passed to a known deferred operation for review. Skip an ordinary callback argument when the source gives no evidence that it escapes. |
| `cross_shard_access`, `timer_teardown` | Review visibly qualified dispatch and affinity declarations and explicit timer registration, cancellation, drain, and release sites. |

The Clang verifier uses `@z{nr}` to mark an individual callback parameter as
synchronous when retention would otherwise be unknown. The Tree-sitter rule
needs no such annotation. For example, given only a declaration of
`visit(first, second)`, passing a reference-capturing lambda in either position
produces no finding. Returning a lambda that captures a local by reference
still produces a finding at the return site.

### CLI and provisioning

Keep positional and change selection, rule IDs, suppression directives, report
ordering, related locations, and the existing exit classes for proven
findings and execution errors. Retire the existing JSON `coverage` object.
Report selected paths and discovered headers under `files`, and parser cache
hits, misses, and calls under `cache`. These counts establish whether the
verifier reused syntax. Report a read or parse failure against the affected
file and skip the rules that could not run. A recoverable parser diagnostic
identifies the affected location. TAP marks review findings as TODO and
unavailable rules as SKIP. Execution errors yield exit status 2. Show
Tree-sitter activity in console progress. Remove `--compile-commands`,
`--clang-arg`, and the `ZVERIFY_CLANG` override. The verifier follows
authored includes directly from the selected files.

Use the existing header-guard check to collect repairs for explicitly
selected headers before C++ syntax preparation. Existing repairs edit only
the closing guard comment. Preserve suppression, the original digest
and expected text checks, atomic writes, and the check that repairs settle.
Use an isolated pre-pass so its findings do not leak into the final report.
Refresh snapshots after a repair or a detected concurrent edit before the
first syntax load. Run the normal analysis once on final bytes, eliminating
the second whole audit in `--apply`.

Expose `tree-sitter` as a contributor capability in CMake's profile resolver
that feeds both `zconfig` entry points. The existing scoped verifier installer
provisions the pinned runtime and grammar through pnpm or npm with scripts
disabled. Keep its local, user, system, and offline behavior. Probe the
installed package and grammar as one capability. Remove the verifier's
analysis-specific Clang and tag indexer provisioning. The selected C++
compiler continues to be a build dependency.

### Alternatives considered

- Persisting the native Tree-sitter tree would require an unsupported
  serialization boundary. The syntax projection uses public APIs and can be
  checked on disk before use.
- A daemon could keep live trees and incrementally parse edited files.
  It adds process lifetime, synchronization, and cleanup work. Independent
  CLI invocations with a disk cache meet the reuse target.
- Compiler preprocessing followed by Tree-sitter would create
  configuration-specific inputs for the same file and retain native
  tooling dependencies. Authored-source traversal meets the parse budget
  and keeps the fidelity trade-off explicit.

## Detailed implementation plan

### 1. Capture the baseline and replace Clang in the existing CLI

- Measure the current Clang verifier using the two workloads and cache
  procedure under *Static verification acceptance*. Record the baseline in
  `arc/zverify/000_tree_sitter/verification.md`, link it from the phase
  index, and append the Tree-sitter measurements after cutover.
- Add the pinned dependencies to `tools/zverify/package.json`,
  `tools/zverify/pnpm-lock.yaml`, and `tools/zverify/package-lock.json`.
  Add `tools/zverify/tree-sitter` for parser initialization,
  projection, memoization, and disk cache. Extract shared atomic writes from
  `tools/zverify/ast` to `tools/zverify/atomic-write` for setup, repair,
  and cache publication. Update the extensionless-source allowlist in
  `.gitignore` as files are added or removed.
- Update `tools/zverify/context`, `tools/zverify/cli`,
  `tools/zverify/cpp`, and `tools/zverify/verify-worker` so one coordinator
  owns source and syntax preparation. Pass workers finalized source and
  syntax for their task so evidence and offsets refer to the same snapshot.
  Seed worker source reads and location lookups with the task snapshot.
  Resolve related locations in the coordinator against the snapshots that
  produced their evidence. Move selected guard repairs ahead of syntax
  loads. Replace Clang AST preparation and dispatch in the existing CLI with
  the Tree-sitter store. Delete `tools/zverify/ast`, `ast-worker`, and
  `compilation` once their shared helpers have been extracted. Port the
  declaration and record checks first. Run the existing CLI test fixtures
  against that same entry point throughout the migration.
- Adapt the existing AST/cache and CLI checks to Tree-sitter. Measure actual
  parser calls for a shared header, a warm second process, and a single
  edited file. Check the same parse budget with `--apply`. Replace the
  repair fixture's Clang-specific hook when removing that dependency.
- The first migrated rules are `identifier_length`, `ack_nak_spelling`,
  `struct_field_order`, `private_member_prefix`, and `mixed_member_access`.
  Run them through the normal CLI with at most one cold parse per file and
  zero parses for fresh cached files.

### 2. Add dependency traversal and migrate all remaining C++ rules

- Add `tools/zverify/includes` to resolve authored include edges.
  Complete `tools/zverify/cpp` with the scoped binding and evidence checks
  above. Adapt existing expectations in `tools/zverify/test/cpp-test` where
  the change from Clang alters the evidence available for a finding.
- When replacing `escaping_callback_borrow`, remove `nr` from
  `tools/zverify/directives`, delete its Clang parameter-binding logic, and
  remove the annotation from every C++ declaration, definition, and fixture
  across the checkout in the same change. Remove annotation-specific
  expectations and update the guidance in `docs/io.md` and
  `skills/audit/SKILL.md`. Preserve comments that explain actual callback
  lifetimes and other commands in shared tags. Search the tracked sources
  and active guidance for leftover uses before closing the change.
- Update `tools/zverify/test/source-test` to remove assertions on Clang
  compilation records. Select only the including XDP source, put a known
  rule violation in its header, and assert that the finding points to that
  header. This fixture demonstrates that the verifier followed the include.
- Exercise literal angle includes with and without `zof/`, unique and
  ambiguous packet-backend mappings, shared and cyclic includes, aliases,
  an include previously resolved by `-I`, and a generated or external
  include. Cover a conditional access label with no `#else` and a
  declaration reachable only through a conditional include. Change or remove
  a reached header and verify the include graph and affected findings refresh
  while unchanged includers remain cache hits. Check recovery around a
  malformed region.
- Update `tools/zverify/directives`, `report`, `cli`, and
  `test/report-test` as needed for rule diagnostics, inspected files, output
  ordering, JSON, TAP, and status assertions. Assert that an informational
  recovery gap leaves a TAP subtest successful and a fatal parser failure
  skips only the affected rules and exits 2. Keep FlatBuffers-only and
  documentation-only selections outside the C++ parser. Migrate the
  applicable assertions from `test/ast-test` to `test/tree-sitter-test`.
- Handoff requires an executable Tree-sitter path for all 23 migrated IDs,
  documented changes in rule behavior from the baseline, and equivalent
  results on cold and warm runs after excluding cache counters and timings.

### 3. Cut over setup, CI, and documentation

- Switch `cmake/ResolveBuild.cmake`, `scripts/setup-deps`, and
  `scripts/setup-windows-tools.ps1` to the contributor capability. The
  existing `zconfig.sh` and `zconfig.ps1` entry points already delegate
  through these paths. Use the existing provisioning workflow for both pnpm
  and npm. Each staged contributor install must load the C++ grammar with
  install scripts disabled. Update `tools/zverify/setup` and the existing
  `test/setup-test` expectations for the new dependency. Remove
  `packaging/dependencies/windows-zverify.json` and its installer-specific
  tag SDK branches.
  Keep standalone GNU Global tooling where it has consumers outside
  `zverify`.
- Remove obsolete CLI arguments, report fields, and test fixtures.
  Update `.github/workflows/zverify.yml` to install the locked package and
  retain the PR audit shards, with no verifier-specific compiler, tag
  indexer, generated SDK setup, or AST-specific heap override. Update
  `.github/workflows/ci.yml` to remove those prerequisites from verifier jobs
  and check Tree-sitter statistics and cold/warm reuse through the installed
  Windows launcher.
- Update `docs/dependencies.md`, `docs/build.md`, `docs/zconfig.md`, and
  `skills/audit/SKILL.md` for the new dependency, authored-source analysis,
  CLI and JSON changes, behavior of `--clean`, and current TAP catalog
  count. Check help and all remaining call sites for removed flags.
- Handoff requires a cold and warm audit in an environment without compiler
  or tag-indexer executables available to `zverify`, plus successful
  contributor provisioning on the existing Linux and Windows setup paths.
  Roll back a failed cutover as a repository change. The new verifier has
  one execution path.

### Developer checks for changes to zverify

The fixtures under `tools/zverify/test/` exercise the verifier itself.
Their C++ samples are input text for the analyzer. When changing the tool,
run its package lint and Vitest suite with `pnpm --dir tools/zverify lint`
and `pnpm --dir tools/zverify test`. Exercise pnpm and npm installation
with scripts disabled and check contributor and consumer setup on Linux
and Windows.

### Static verification acceptance

Run the PR source audit directly on a checkout with the verifier installed
and no module test binaries or results present. Check its TAP through
`zprove`. Keep the audit job and its verdict independent of runtime test
jobs. Time only the source audit for the measurements below.

Use commit `4a4c83eef7eb8287135e5d58ce49385c681ef3de` for the
Clang verifier and for the input checkout fed to **both** verifiers.
Install each verifier outside the input checkout. On the same host, run
each CLI with `--root "$checkout" --norc --jobs 1 --json` and each of
these selections:

- `--change 8157904fcbaf4bf956b82ab85f2d4b549c258c4f zi/test` audits the Zi
  changes in the pinned commit against its parent.
- `--module zm` audits the full Zm module, including shared headers.

The pinned Clang verifier requires one compilation database entry for the
Zm module run. Supply the definitions and test include directory from the
`ZmHeapTest` target for `zm/test/ZmHeapTest.cc` and use the standalone
defaults for the remaining files. The test source includes the heap
implementation and references declarations enabled by `ZmHeap_TEST`.
[Pinned target definition](https://github.com/kaldron-labs/z/blob/4a4c83eef7eb8287135e5d58ce49385c681ef3de/zm/test/CMakeLists.txt#L16-L18)

For each verifier and selection, measure five pairs with a monotonic wall
clock around each CLI invocation. Start each pair in a fresh disposable
worktree with no verifier cache or generated tag databases. The second
invocation is a new process in the same worktree with its generated files
intact. Exclude worktree creation and tool installation from both timings.
Record the host, tool versions, verifier revisions and median cold and warm
times. An execution error invalidates a timing. Record findings by rule
and reached headers to describe the change in what the verifier detects.

The migration succeeds when both workloads are faster than their Clang
baselines in cold and warm runs. In the existing shared-header fixture,
check the Tree-sitter parse counts separately: at most one call per file
on a cold run, zero for an unchanged warm run, and one after editing a
single reached header.

[Node.js rules](../../../docs/node.md) · [Build guide](../../../docs/build.md)
· [Testing guide](../../../docs/testing.md) · [Audit skill](../../../skills/audit/SKILL.md)
