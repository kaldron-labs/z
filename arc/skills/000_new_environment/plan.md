# Verification of Z code, documentation and skills

**Author** Huw Rogers

**Status** Ready for implementation.

**Date** 2026-12-03

## Overview

Use one `zverify` command for Z framework C++, repository documentation
and authored skills. It selects checks by file and applies embedded directives
through one interpreter. A mixed change produces one report and exit status.
The verifier has its own functional and regression tests.

For C++, give developers and the audit, implementation-audit, and optimization skills
a repeatable way to check the Z framework’s C++ sources and headers against
the engineering guidelines. A developer reviewing a change should be able to locate the
evidence, read the rule, and decide whether a proposed repair preserves behavior.
Use GNU Global (`global`) as the first tool for navigating Z source across files.
Use Global's tags to locate authored declarations and macro invocations. Combine
those locations with Clang's AST for the translation unit to determine types,
bindings and the expressions produced by expansion. Each check updates the
missing or stale entries it needs in the checkout's `.zverify/ast/` cache.
A checkout with the tools installed is sufficient to start inspecting source.
Runtime verification continues through the existing Make, CTest, TAP, and
zprove entry points. [Audit scope and repair procedure](../../../skills/audit/SKILL.md) ·
[Test entry points](../../../docs/testing.md#build-and-run)

## The Problem

Today a reviewer repeatedly interprets prose to answer questions with stable
answers. Does a declared name exceed the 28-byte limit? Can a returned view
still refer to valid storage when its caller uses it? An identifier can be
checked at its declaration. A lifetime finding must connect a use to the object
that owns its storage.
[Naming](../../../docs/style.md#length-and-abbreviations) · [Lifetime](../../../docs/io.md#lifetime)

An overly broad check can also create work or introduce defects. The formatter
cannot express every Z layout convention. Moving an owner can keep its storage
alive through a different handle. The same name may refer to different declarations in conditional branches.
The verification layer must make these limits visible. [Formatter guidance](../../../.clang-format) ·
[Implementation audit](../../../skills/implementation-audit/SKILL.md)

## Goals

- Check local document references, their targets and anchors, and the placement
  and indexing rules that apply to each kind of repository document.
- Check skill metadata, entry points and discovery through the agent index.
  Give authors evidence when a skill's instructions or supporting references
  need review.

- Check C++ filenames, header guards,
  and mechanically decidable layout rules. Account for the documented exceptions
  for programs, C interfaces, generated files, and externally mandated names.
- Check C++ language rules, identifier and member naming, class layout conventions,
  framework and allocation contracts, and source-visible performance and correctness
  issues. Identify borrowed references, pointers, and views that escape their
  owner's lifetime, and uses of handles after an operation invalidates them. Extend to
  ownership and cross-shard rules where the execution context can be established.
- Give each finding a rule reference, a source location, and the evidence that
  triggered it. Distinguish proven violations from questions for a reviewer.
  Offer automatic repairs where the change can be shown to preserve behavior.
- Support both change reviews and full audits of selected modules. Report which
  source files were inspected and where the evidence for a rule was incomplete.
- Exercise each implemented rule with a violation and a nearby valid case. For
  automatic repairs, verify that the repaired case passes and a second run leaves
  the file unchanged.

### Candidate coverage

The [original candidate scan](draft.md) supplies the C++ rules below. The first
slice covers filenames, header guards, the 28-byte identifier limit, and a
borrow that escapes local storage. Compare a returned view or reference to a
local object with the same operation on caller-owned storage.

| Priority | Candidate | Observable result and repair boundary |
| --- | --- | --- |
| 1 | File naming and appearance | Identify case-insensitive collisions, casing and module-prefix violations by directory role, mismatched header guards, and lines over 98 display columns with eight-column tab stops. Honor schema and other documented filename exceptions. Preview whitespace and guard repairs so local alignment can be reviewed. |
| 1 | C++ language and naming | Locate default lambda captures, anonymous namespaces in `.cc` files, named or scoped enums, prohibited constant macros, identifiers over 28 bytes, and violations of the `ackd` and `nakd` spellings at word boundaries. For proposed renames, identify uses, overrides, external APIs, and generated bindings. The author chooses the replacement name. |
| 2 | Class shape and encapsulation | Identify public struct data after methods, missing private `m_` prefixes, mixed public/private state, and direct access through friendship to another class's `m_` member. Account for the documented base/derived exception. Show declarations and access sites. Field moves require review of layout and initialization order. |
| 2 | Framework and allocation contracts | Flag a `constexpr` data object whose resolved type is any specialization of `ZuSpan<T>`, including aliases and `auto` deduction. Test direct specializations and aliases (e.g. `ZuBSpan`, `ZuCSpan`, and a local alias), with ordinary run-time views as passing cases. Also detect concrete singleton lookup outside its owning accessor and null-failure branches on documented non-null Z heap results. Honor the template-dependent singleton exception. A framework comparison entry alone cannot establish that a replacement preserves ownership or lifetime. |
| 2 | Lifetime and correctness | Trace the owner, the borrow or handle, the return, handoff, or invalidating operation, and the affected use on the same path. Apply this to returned views, stored callbacks, and transferred buffers. Examples include a deferred `ZiLOG` capture of a local by reference and a `ZiRxContext` read through a cleared buffer handle. Check which owner keeps the storage alive and which handle the use actually follows. Leave unresolved lifetimes for review. |
| 2 | Source-visible performance costs | Find repeated side-effect-free evaluations with unchanged operands and null checks already established by a successful iterator test. Preserve short-circuit behavior, aliasing, and lifetime in any repair. Show the extra node in cases such as `ZmList<ZmRef<T>>` and flag the shared-ownership exception for review. |
| 3 | Shard, scheduler, and teardown | Report a Tx-dispatched callback accessing Rx-only state when both facts are established. Collect timer registration, cancellation, drain, and owner-release sites for teardown review. Mark gaps in that evidence as unresolved. |

### Testing and skill integration

- **Code navigation.** Query the checkout's three GNU Global databases through
  `global`. Use `GPATH` to locate indexed source files (`global -P`), `GTAGS`
  to find definitions (`global -dx SYMBOL`), and `GRTAGS` to find indexed
  references (`global -rx SYMBOL`). Check the database location with `global -p`.
  Build missing indexes with `gtags --gtagsconf "$PWD/gtags.conf"` from the
  repository root and refresh stale indexes with `global --gtagsconf "$PWD/gtags.conf" -u`.
  The repository configuration and file-list hook define which sources are
  indexed. [Tag configuration](../../../gtags.conf) · [File-list hook](../../../scripts/gtags-hook)
- **Macro-aware navigation.** Use the checkout's Universal Ctags rules through
  Global. For example, the `ZuStruct` rules index the generated `ZuFields_*`
  name at the invocation, and the enum and flag rules index names from macro
  arguments. Read the original macro spelling and arguments there. A missing
  reference tag triggers a search of the checkout for the relevant source sites. [Z tag rules](../../../.ctags.d/z.ctags)
- **Clang semantics.** Collect a JSON AST for rules that need the resolved
  declaration, type or expression. Associate nodes with the authored source
  using their file and range, including spelling and expansion locations when
  supplied. A Global tag supplies a candidate location. Clang supplies the
  declaration kind and binding for that parse.
- **Shared findings.** The consuming skills need a stable rule ID, location,
  observed evidence, guideline link, and optional patch. Record the guideline's
  red/amber severity separately from confidence in the evidence. A change review
  follows the affected files. A module audit includes project C++ code in
  `src`, `test`, `util`, `itest`, `example`, `bench`, and `interop` where present.
- **Analysis coverage.** Compare indexed paths with the requested scope and
  search the relevant checked-out sources directly when the index is incomplete.
  If a type, macro or callee has several possible meanings, keep the affected
  finding open for review and continue checking the rest of the file.
- **Source evidence.** The checked-out C++ source is sufficient evidence for
  static findings. Global and Clang help locate and interpret it. Cite the
  lines that establish the observation and the guideline that explains its
  relevance. If the source leaves a question open, report it as such.

## Non-Goals

Verification targets are framework C++ sources and headers, maintained Markdown
and authored skills. Exclude tool implementations, scripts, build logic,
verifier package tests and fixtures, installed launchers, dependencies and build
output from every selection, including explicit paths.

CI runs the verifier's package tests against temporary target checkouts.

Benchmarking and performance estimates are outside this work. Performance
findings describe operations visible in source, such as a redundant evaluation
or an extra allocation. Runtime correctness remains the responsibility of the
existing tests. Decisions about architectural fit, justified ownership exceptions,
and ambiguous naming remain with the reviewer.

## Technical plan

```text
zverify --> classify selected files
  +-- framework C++ --> source rules, GNU Global and cached Clang AST
  +-- document Markdown --> documentation integrity
  +-- skill Markdown --> documentation integrity and skill authoring
  +--> apply directive state at each finding, report findings and coverage
```

### Proposed programs and commands

Write all repository-owned Node code, including tests and setup scripts, in
JavaScript only. Use `.mjs` for the verifier's ES modules and run them directly
with Node. The package must install and run without a TypeScript compiler.

Keep each repository-owned Node tool that needs a `package.json` in its own
project under `tools/<name>/`. The verifier lives in `tools/zverify/`, alongside
its manifest, lockfile, modules, and tool-specific tests. Use `scripts/` for
executable entry points. The verifier installs its `zverify` launcher there.
Implement the three verification groups as separate JavaScript modules in
`tools/zverify/`. The CLI dispatches C++ to `cpp`, documentation to
`docs`, and skill authoring to `skills`. For skill Markdown it calls
both Markdown modules with the same parsed document. Each module owns its
rules and follows the repository relationships those rules depend on. The CLI
combines their findings using the shared directive and reporting logic.
Use Python for small standalone utilities such as the existing tag file-list
hook. Keep the verification dependency chain free of Perl.

| New repository file | Responsibility |
| --- | --- |
| `tools/zverify/package.json` | Declare the package, its runtime dependencies, and the `zverify` executable entry point. |
| `tools/zverify/cli` | Select scope, dispatch checks, combine findings and coverage, and apply eligible edits when explicitly requested. |
| `tools/zverify/source` | Inspect C++ filenames, header guards and display columns directly in the checkout. |
| `tools/zverify/cpp` | Own C++ verification. Run the file checks in `source` and follow Global tags and Clang bindings to the declarations, definitions, macro invocations and uses needed by semantic rules. |
| `tools/zverify/ast` | Maintain the checkout-local AST cache, resolve analysis headers and invoke Clang when a selected entry needs refreshing. |
| `tools/zverify/directives` | Interpret commands from positioned comments against the shared check catalog. Resolve check state at a file location. |
| `tools/zverify/markdown` | Parse a Markdown file once and expose links, headings, HTML comments and source positions to both Markdown groups. |
| `tools/zverify/docs` | Own documentation integrity. Use `links` to resolve destinations and fragments and `organization` to check document roles and archive indexes. |
| `tools/zverify/skills` | Own skill authoring checks. Use `metadata` for entry points and frontmatter and `discovery` for routes between the agent index, workflows and supporting references. |

Provision the package through the Linux and Windows `zconfig` dependency setup.
Use pnpm when available and npm as the fallback, following the installation
scope selected by the user. Once the package is installed, expose its declared
bin entry through `scripts/zverify` on Linux and `scripts/zverify.ps1` for
native Windows callers. Each launcher resolves the configured package and
forwards arguments and exit status, including when its install prefix is absent
from `PATH`. Re-running setup refreshes the launcher for the selected prefix.
Update the repository ignore rules to track the tool's manifest and lockfile
and exclude installed launchers and `node_modules/`.
Exercise both package managers and invoke the installed launcher from outside
the checkout to verify its path resolution and exit status. [Dependency scopes](../../../docs/dependencies.md) ·
[Linux setup](../../../scripts/setup-deps) · [Windows setup](../../../scripts/setup-windows-tools.ps1) ·
[zprove provisioning example](../../../scripts/install-zprove)

`zverify` runs the groups selected for each file. With `--apply`, it
also applies eligible C++ repairs within the requested scope. Markdown checks
report findings for author correction.

### Skill-to-program mapping

Static check examples use `scripts/zverify` from the checkout root
(`scripts/zverify.ps1` on native Windows). For example, a module audit runs
`scripts/zverify --module zm`. `BASE` is the plan or change baseline. `--change BASE` includes the difference from that baseline through
the current working tree. A skill can further limit it by passing target files
or directories after `zverify`. `--module` selects a
full module. Each selected file receives the groups listed below.

| Skill | When and what it runs | Applicable checks or runner |
| --- | --- | --- |
| `audit` | `zverify --module zm` for a full module audit, or `zverify --change BASE` for a requested diff audit. | C++ source and semantic checks |
| `implementation-audit` | `zverify --change BASE` restricted to the plan's paths. Review the evidence and any uncovered rules against the plan. | C++ source and semantic checks |
| `optimization` | Use the same change-scoped check before and after repair. Use `--apply` only for an authorized repair. | C++ source and semantic checks |
| `implementation` | At a planned slice handoff, use the implementation-audit invocation on the slice and hand the planned suites to `build-and-test`. | C++ source and semantic checks, then existing framework test entry points |
| `build-and-test` | Run the selected framework suite directly, e.g. `make -C zm/test test` on Linux. | [Existing Make and CTest entry points](../../../docs/testing.md#build-and-run) |
| `discovery` | Use the existing `global` commands to locate code and references during research. | GNU Global directly |
| `planning`, `planning-clarification`, `requirements` | Check a plan or requirements document, e.g. `scripts/zverify arc/skills/000_new_environment/plan.md`. | Documentation checker |
| `maintenance` | Run `scripts/zverify --change BASE` once across the change. | Groups applicable to the changed files |
| `z-skills` | Authors run `scripts/zverify skills` when editing the routing table or adding a skill. Looking up a workflow only requires reading the index. | Documentation and skill checks during authoring |

### Choose what to inspect

The selector identifies the verification targets. With `zverify FILE`, start at
that file and follow the evidence each applicable rule requires anywhere in
the checkout, including across module or workflow boundaries. Apply the same
rule to module and change selections.

| Selected file | Checks |
| --- | --- |
| Framework C++ source or header in a covered module role | C++ source and semantic checks. Inspect changed headers directly and follow relevant uses. |
| Maintained Markdown outside a workflow, including `docs/`, archive plans, `skills/README.md` and `skills/EGM.md` | Documentation integrity. Apply organization rules for the document's role. |
| Authored Markdown under `skills/<workflow>/`, including the routing skill, `SKILL.md` and supporting references | Documentation integrity once, plus skill authoring and discovery. Check frontmatter only on skill entry points. |

For C++, begin at the target's authored source. Follow bindings in its Clang
AST, query the checkout-wide GNU Global indexes populated by Universal Ctags
for definitions and references, and inspect the source and cached ASTs of
other translation units as needed. For a selected header, this can include a
caller in another module. Correlate candidate sites by declaration and source
location before using them as evidence.

For documentation, resolve outgoing links at their destinations and inspect
incoming links and parent indexes when checking the selected document. For
skills, follow routes from the agent index through linked workflows to entry
points and supporting references, including links between skills. A selected
reference can require traversal from its owning skill to establish reachability.

Enumerate selected directories as well as files so a missing skill entry point
or archive index is observable. Include old paths when tracing a rename or
deletion. Report findings that concern a target or one of its affected
relationships. A broken incoming link is reported at its referrer even when
that file is outside the selection. Cite related evidence wherever it resides.
Distinguish selected targets from files consulted in the coverage report and
keep automatic edits within the requested scope. A tools-only change yields
an empty selection.

### Match the check to its evidence

| Input | How the checker reaches a decision |
| --- | --- |
| C++ filenames and contents | Check the name against the file's module and directory role. Compare header guards with the naming rule. Measure columns after expanding tabs. |
| Macro definitions and invocations | Find the tagged symbol, read the invocation and its arguments, and locate the definition. Retain the written source for macro-specific rules and diagnostics, including conditional branches absent from this parse. |
| C++ declarations and expressions | Use the Clang node kind, referenced declaration and type information, including desugared types where available. Relate a macro-generated node to the authored invocation using the expansion location. Several declarations can share that location. Match the declaration name and context before attributing a finding. |
| Ownership and control flow | Follow a value from its owner through a borrow or transfer to the use in question. Record the declaration and source locations that establish the path. For example, a view returned over a function-local array has a demonstrable lifetime defect. A view over caller-owned storage requires evidence about how long that storage survives. Apply the same standard to conclusions about repeated work and shard access. |
| Markdown contents and repository paths | Resolve links and anchors at their authored locations. Compare the archive and skill index graphs with the directories and documents they should expose. |

Inspect both written branches of a preprocessor conditional. Keep their evidence
separate. If a conclusion depends on which branch the preprocessor selects,
identify that dependency for the reviewer. Report each source location once.

### Incremental AST cache

On `zverify`, consult `.zverify/ast/` for each translation unit needed by
the selected rules. Reuse a current entry. Generate a missing or stale one with
Clang, then correlate its nodes with Global's tags and the checked-out source.
A filename-only check can finish without opening the AST cache. Global maintains
its own indexes with `global -u`.

- **Analysis inputs.** `zverify` chooses the Clang invocation. Start with the
  host target and GNU C++23. Map `<zof/...>` includes to checked-out module
  headers using a verifier-owned include view. Generate the analysis copies of
  `ZVersion.hh` and `ZBuildConfig.hh` in that view from their source templates,
  the repository `VERSION`, and documented analysis defaults (debug, network filter
  and QUIC logging disabled). Explicit verifier include paths or defines can
  select another analysis context. Standalone runs are independent of the build.
  An explicit `--compile-commands` selects recorded per-unit contexts.
  See [build configuration](../../../docs/build.md#build-configuration).
- **Freshness.** Store one entry per translation unit and analysis context.
  Record the Clang version, effective analysis arguments and include mapping.
  Have Clang emit its dependencies in the same invocation (`-MD -MF`).
  Record the source and included files' modification times and sizes, including
  transitive headers containing macro definitions. A changed or missing input
  makes that entry stale. Refresh analysis headers when their inputs change.
- **Publication.** Write the AST and its dependency metadata into one temporary
  cache entry. Publish it by atomic rename after Clang succeeds. On failure,
  report the diagnostic and uncovered rules, skip the stale AST, and retry
  on the next relevant run. The cache is disposable and ignored by Git.

### Report and repair

A reader should be able to follow a finding from the guideline to the source
and reproduce it. Return its rule ID, guideline link, applicable severity,
source location, evidence, and any proposed edit. For a finding involving two
sites, such as a declaration and a use, include both. Record the extent of
analysis separately so zero findings with files skipped is visible as a
partial result.

Every nonzero exit from `zverify` writes the cause to stderr. For a source
finding, name the file, line, rule and observed violation. For a failed analysis
tool, identify it, preserve its original diagnostic and give the retained
log path when one exists. With `--json`, stdout carries the structured report
and stderr still explains the failure. The next phase records the TAP output,
formatter, and scheduling contract. [TAP output and file scheduling](../001_zverify_tap_output/index.md)

| Exit | Meaning |
| ---: | --- |
| 0 | The requested checks completed. Review suggestions can appear in the report. |
| 1 | At least one unsuppressed rule violation was established. |
| 2 | Invalid input, a tool error, or unavailable required analysis prevented completion. If there was also a rule violation, report both causes and return 2. |

During repair, recheck the affected source before applying the proposed edit.
Discard an edit if its source has changed since inspection or it conflicts
with another edit. Rerun the affected rule and check that a second pass proposes
no further change.
Object layout changes, ownership transfers, and public renames go to the
reviewer with their affected sites. [Repair procedure](../../../skills/audit/SKILL.md#repair-procedure)

### Intentional code and lint suppressions

All check groups use `@z{...}` and the exact IDs in the [check catalog](#check-catalog).
In C++ use a line comment (`// ...`) or block comment (`/* ... */`). In Markdown,
including `SKILL.md` and skill references, use an HTML comment (`<!-- ... -->`).
Recognize each tag anywhere in the comment body, including in prose. Process
multiple tags in source order.

Start each file with all checks enabled and an empty stack. Within `@z{...}`, execute one or more state commands from left to
right, separated by semicolons. Each state command can also appear on its own.

| Command | Effect |
| --- | --- |
| `push` | Save a copy of the current check state on the stack. |
| `pop` | Remove the top saved state and restore it. |
| `disable: x y z` | Disable the listed checks in the current state. |
| `enable: x y z` | Enable the listed checks in the current state. |
| `suppress: x, y` | Suppress the listed checks on the comment's line. |
| `nr` | Declare that a C++ callback parameter is not retained. |

For example, `@z{push; pop}` is a no-op. Both the current state and the
stack are unchanged, even inside an outer scope with disabled checks.

For `disable` and `enable`, supply one or more exact check IDs separated by
spaces. The resulting state applies from the end of the comment, including
to code following `*/` on the same line.

Keep the tag containing `suppress` on a single physical line. Separate check
IDs with commas or spaces. Suppression applies to every finding for the listed
checks on the tag's line.

An instance method may retain a callback up to the lifetime of the receiver.
For example, `int x{}; Owner o; o.set([&x] { ++x; });` is safe under that
contract because `o` is destroyed before `x`. The verifier leaves the borrow
for review when it cannot establish that ordering. For a call through a
pointer or reference, the bound belongs to the underlying object.

Place `/* @z{nr} */` after a C++ callback parameter and before its comma or
closing parenthesis. This contract lets the verifier classify the callback
when it resolves the callee and cannot infer the lifetime from its body.
The contract permits temporary copies and requires all uses to finish by
the time the call returns.

```cpp
// @z{disable: line_width}
// @z{push; disable: allocation_in_loop identifier_length; enable: line_width}
// Here line_width is enabled. allocation_in_loop and identifier_length are disabled.
/* @z{push; enable: allocation_in_loop} */
// Here only identifier_length is disabled.
// @z{pop; pop}
// The first pop restored the inner snapshot. The second restored the state
// before the outer push, with only line_width disabled.
// @z{enable: line_width}
enum Result { OK }; // @z{suppress: named_or_scoped_enum}
enum Status { Ready }; /* @z{suppress: named_or_scoped_enum} */
```

For example, a skill can include a link to a file created by its workflow:

```markdown
<!-- @z{push; disable: local_link_target} -->
Open the [generated report](report.md) after the workflow finishes.
<!-- @z{pop} -->
```

```markdown
Open the [generated report](report.md). <!-- @z{suppress: local_link_target} -->
```

Extract actual comment tokens from C++ source and actual HTML comments from
parsed Markdown. Treat C++ strings, Markdown inline code and fenced or indented
code blocks as literal text. Pass comment bodies and source positions to
`directives` once per file, in order. All applicable groups consult the
same state at the finding's primary location, including the authored invocation
for a macro-site finding. A single HTML comment in a skill may control both
documentation and skill checks.

Omit matching findings from normal diagnostics, exit-status calculation and
automatic repairs. Tool errors and coverage gaps remain visible.

### First end-to-end check

Exercise the installed command with a 28-byte name and a 29-byte name, then
with functions returning views over local and surviving storage. Use a header
with a mismatched closing guard comment as a repair fixture. Check the
diagnostic, the proposed comment edit and the clean second pass. Run these cases
in a temporary checkout containing only the source and headers. Include an
ambiguous alias and check that the verifier withholds an automatic edit.

## Detailed implementation plan

Slices 1–4 deliver the CLI and C++ checks. Slice 5 covers host integration.
Slices 6 and 7 add documentation and skill checks to the same executable.
Run the package tests at each handoff. Each slice lists its repository-relative
files. **Create** introduces a tracked file. **Modify** updates a tracked file,
including one delivered by an earlier slice.

**Generated locally.** Setup writes `scripts/zverify` or `scripts/zverify.ps1`
and package dependencies in `node_modules/` under the selected prefix. Checks
maintain `.zverify/` (analysis headers and AST cache), `GPATH`, `GRTAGS`,
`GTAGS` and `gtags.files`. Native configuration records `build/.z-build-dir`.
Package tests create temporary target checkouts and capture diagnostics there.
Keep these artifacts outside the implementation commits.

### Check catalog

These are the public check IDs used in findings, stderr, JSON and regression
fixtures. Each is a unique ASCII `snake_case` name of at most 28 bytes.
The directive interpreter uses this catalog across all three groups.

#### C++

| Check ID | Slice | What it reports |
| --- | ---: | --- |
| `filename_collision` | 1 | C++ paths that collide under case-insensitive comparison. |
| `filename_case` | 1–2 | A basename whose casing violates the convention for its directory role, accounting for documented exceptions. |
| `filename_prefix` | 1–2 | A basename missing the module prefix required for its role. |
| `header_guard` | 1 | A missing or mismatched header guard, including a closing comment that names a different guard. |
| `identifier_length` | 1 | An authored identifier longer than 28 bytes. |
| `global_prefix` | 1 | An authored declaration or macro definition whose name starts with `g_`. |
| `returned_local_borrow` | 1 | A returned pointer, reference or view whose backing storage expires on return. |
| `line_width` | 2 | A source line wider than 98 display columns, counting tabs at eight-column stops. |
| `default_lambda_capture` | 3 | A lambda with a default capture. |
| `zmfn_single_capture` | 3 | A non-mutable lambda with a single by-value object pointer or `ZmRef` capture passed to the unbound `ZmFn` constructor or factory. |
| `anonymous_namespace` | 3 | An anonymous namespace in a `.cc` file. |
| `named_or_scoped_enum` | 3 | A named or scoped enum declaration, or an unnamed enum with a fixed underlying type. |
| `function_pointer_typedef` | 3 | A C++ `typedef` with an explicit function pointer declarator. |
| `integer_constant_macro` | 3 | Use of a prohibited integer constant macro such as `UINT64_C`. |
| `macro_module_prefix` | 3 | All-uppercase Z module or component prefix on an authored macro identifier. |
| `builtin_source_location` | 3 | Use of `__builtin_FILE` or `__builtin_LINE` to capture a source location. |
| `sfinae_default` | 3 | A constraint-only function template parameter whose default type can be bypassed. |
| `sfinae_predicate` | 3 | A redundant `decltype` wrapper or a predicate whose truth value is discarded by an expression probe. |
| `ack_nak_spelling` | 3 | An identifier word that violates the prescribed `ack`, `ackd`, `nak` or `nakd` spelling. |
| `struct_field_order` | 3 | Public struct data declared after a constructor or member function. |
| `member_alignment` | 3 | C++ data members on separate lines lack hard tabs or use inconsistent declarator columns. |
| `private_member_prefix` | 3 | A private data member missing its required `m_` prefix. |
| `mixed_member_access` | 3 | A class or struct mixing public and private data. |
| `friend_member_access` | 3 | Direct friend access to another class's private `m_` field, accounting for the base/derived exception. |
| `constexpr_span` | 3 | A `constexpr` data object whose resolved type is a specialization of `ZuSpan`, including through aliases or deduction. |
| `singleton_lookup` | 3 | A concrete singleton lookup outside its owning accessor, accounting for the template-dependent exception. |
| `nonnull_heap_check` | 3 | A null-failure branch on a Z heap result guaranteed to be non-null. |
| `base_class_order` | 3 | Heap and intrusive reference-counted bases precede other bases, with `ZmHeap` first. Follows visible aliases and inherited providers; custom `ref()`/`deref()` providers require review. |
| `array_heap_id` | 3 | A storage declaration or type alias uses the default `ZtArray<T>` heap, including the fallback array of a `ZtBuiltin`. |
| `escaping_callback_borrow` | 4 | A stored or deferred callback whose capture can outlive the storage it borrows. |
| `runtime_zuaddr` | 4 | A call to framework `ZuAddr` in a runtime context. |
| `invalidated_handle_use` | 4 | Use of a handle after the source shows transfer, clearing or another invalidating operation on that path. |
| `repeated_pure_read` | 4 | Repeated side-effect-free arithmetic that reads an unchanged variable. |
| `redundant_iterator_check` | 4 | A null check already established by a successful iterator test. |
| `allocation_in_loop` | 4 | An allocating expression or call inside a loop, with both source locations. |
| `extra_container_node` | 4 | A separate container node holding a retained reference. Report the cost and account for the shared-ownership exception. |
| `cross_shard_access` | 4 | A callback accessing shard-restricted state from a different dispatch context when both are established. |
| `timer_teardown` | 4 | Registration, cancellation, drain and owner-release sites for timer teardown review, with gaps identified. |

#### Documentation Markdown

| Check ID | Slice | What it reports |
| --- | ---: | --- |
| `local_link_target` | 6 | An unresolved local file, image or reference-style link destination, including local HTML links. |
| `local_link_anchor` | 6 | A fragment missing from its target document, including same-file links, heading slugs and explicit HTML anchors. |
| `archive_placement` | 6 | A work artifact outside its owning project or phase where the archive rules establish its location. |
| `archive_phase_name` | 6 | A phase directory whose number or descriptive name violates the archive convention. |
| `archive_index_file` | 6 | A missing project or phase index. |
| `archive_index_entry` | 6 | A project or phase absent from its parent index, or a supporting artifact missing a required index link. |
| `document_role` | 6 | A misplaced human entry point or EGM contract where the repository prescribes `README.md` or `EGM.md`. |

#### Skill Markdown

| Check ID | Slice | What it reports |
| --- | ---: | --- |
| `skill_entry_file` | 7 | A workflow directory missing its `SKILL.md` entry point. |
| `skill_frontmatter` | 7 | Missing or malformed YAML frontmatter. |
| `skill_name` | 7 | A missing name or one that violates the authoring specification's syntax or length limit. |
| `skill_directory_name` | 7 | A valid frontmatter name that differs from its directory name. |
| `skill_description` | 7 | A missing, empty, non-string or overlength description. |
| `skill_trigger` | 7 | A description whose activation criteria need author review. |
| `workflow_reachability` | 7 | A workflow unreachable from the agent's task index. |
| `reference_reachability` | 7 | A supporting Markdown reference unreachable from its skill entry point. |
| `progressive_disclosure` | 7 | Detailed reference material in the entry point that merits an author's review for extraction. |

### 1. Install the CLI and deliver the first working checks

**Files**

- **Create** `tools/zverify/package.json`,
  `tools/zverify/package-lock.json`,
  `tools/zverify/pnpm-lock.yaml`,
  `tools/zverify/setup`,
  `tools/zverify/cli`,
  `tools/zverify/directives`,
  `tools/zverify/source`,
  `tools/zverify/cpp`,
  `tools/zverify/ast`,
  `tools/zverify/test/setup-test`,
  `tools/zverify/test/cli-test`,
  `tools/zverify/test/source-test`,
  `tools/zverify/test/cpp-test`,
  `tools/zverify/test/ast-test`.
- **Modify** `.gitignore`,
  `cmake/ResolveBuild.cmake`,
  `scripts/setup-deps`,
  `scripts/setup-windows-tools.ps1`,
  `docs/dependencies.md`,
  `skills/audit/SKILL.md`.

- **Package and setup.** Create `tools/zverify/package.json` with a `bin` entry
  for `cli`, JavaScript ES modules, and a `node --test` test command. Keep
  npm's `package-lock.json` and pnpm's `pnpm-lock.yaml` in that directory.
  Exercise both locked installs when dependencies change. Implement
  `tools/zverify/setup` as the setup entry for both platforms. Install from
  this checkout's package with the selected manager and dependency scope.
  Install the launcher under `scripts/` and propagate setup errors to `zconfig`.
- **Provisioning.** In `cmake/ResolveBuild.cmake`, select the C++ verification
  tools as host dependencies for contributor setup. Provision Clang
  (`clang++`), GNU Global (`global`, `gtags`) and Universal Ctags through
  `scripts/setup-deps` and `scripts/setup-windows-tools.ps1` in the selected
  scope. Reuse an installed tool that satisfies its probe. Resolve the
  analysis Clang executable independently of the compiler selected to build Z.
  Probe `clang++` directly even on a GCC build and check that `ctags --version`
  identifies Universal Ctags. Use Global's installed parser configuration for
  the checkout's tag rules, including installations outside `/etc`.
  [Dependency resolver](../../../cmake/ResolveBuild.cmake) · [Tag configuration](../../../gtags.conf)
- **Dependency selection tests.** Exercise both build compilers under each
  profile. A GCC consumer requires GCC and a Clang consumer requires Clang.
  Neither consumer case adds verification dependencies. A GCC contributor
  builds Z with GCC and gets Clang for verification. A Clang contributor
  reuses Clang for both. Both contributor cases get Global and Universal Ctags.
  Check a macro-generated symbol through Global using the repository Ctags
  rules. If a required executable is unavailable when running a C++ check,
  report the tool and exit 2. A missing index with the tools installed can
  be generated normally. A Markdown-only selection must run without probing these
  executables, opening tag databases or creating an AST cache.
  Update `.gitignore` to include the manifest and lockfiles and exclude package
  installations, the checkout-local `.zverify/` cache and generated launchers.
- **Command contract.** Create `tools/zverify/cli` with the invocation
  described above. Add `--root` for an explicit checkout and `--json` for
  skill consumption. Read Git paths with NUL delimiters. A baseline-to-worktree
  comparison must include staged, unstaged, renamed, and deleted paths, plus
  nonignored untracked files. Apply explicit path limits and classify the selected
  targets using the [dispatch table](#choose-what-to-inspect). Pass the checkout root to
  each verification module so it can resolve evidence beyond those paths.
  For C++, verify selected paths and their forward dependencies in Z.
  Keep edits within the requested scope. Resolve paths against the
  selected root even when the launcher is called from another working directory.
- **Output and repair.** Use the same records for terminal and JSON output.
  Return findings with rule ID, guideline link, severity where assigned,
  evidence status (proven or needs review), primary and related locations, and
  an optional edit. Report coverage gaps with the affected file and a
  reason. Implement the exit and stderr contract above. In `cli-test`,
  capture stdout, stderr and status separately. Cover a review suggestion,
  a proven violation, and a missing required tool alongside a known violation.
  With `--json`, also parse stdout independently. For eligible edits, verify
  the expected source content, reject overlapping replacements,
  preserve encoding and line endings, and write each file by atomic replacement.
  Report exactly which files changed if a later file fails. Recheck after repair.
- **Directive interpreter.** Implement `tools/zverify/directives`. Define all 43 public IDs from the catalog here. Interpret comment commands in source order and apply
  the resulting state in the common findings path before reporting or selecting
  edits. In `cli-test`, exercise standalone commands, multi-ID lists,
  left-to-right command sequences, nested restoration and `--apply`. Assert
  that `push; pop` preserves an existing suppression and outer stack frame. End one
  fixture with a saved state and a disabled check. Verify that a second source
  file and an included header each start with an empty stack and every check
  enabled. Cover macro invocations and both comment forms, including inline
  block comments. Test tags embedded in prose, multiple tags in one comment,
  and literal text in strings. Document the command syntax in the audit skill.
- **Source-file checks.** Create `tools/zverify/source`. Start with C++
  filename collisions, casing by module role and header guards. Exercise the
  guard-comment repair on a simple matching directive pair.
- **First semantic checks.** Implement the cache in `tools/zverify/ast`.
  Have `cpp` request the AST from it. On a cache miss or stale entry, invoke `clang++` on
  a selected translation unit with `-fsyntax-only -Xclang -ast-dump=json`.
  Use the project's C++23 dialect and allow repeatable `--clang-arg` values
  for explicit analysis inputs such as include paths and defines. Pass arguments
  directly to Clang. Check headers through a source file that includes them.
  Process one translation unit at a time. If Clang fails, retain its diagnostic,
  continue the source checks and mark dependent rules uncovered. Static
  checking runs independently of CMake, Ninja and compiler command databases.
  For naming, measure the authored identifier. For a returned reference, follow
  the return expression to the referenced declaration and its storage duration.
  Test shadowed names and caller-owned storage as well as a local borrow.
- **Tests and handoff.** Exercise setup and the CLI through the installed launcher.
  Test incremental AST behavior with two
  translation units in a temporary unconfigured checkout and record Clang
  parse invocations. A cold run parses both, an unchanged run parses neither,
  and editing a transitive macro header reparses only its dependents. Delete a
  cache entry, change an analysis define, and introduce then fix a parse error.
  Assert that each run reports the current result. Point `Z_BUILD_DIR` at an
  unrelated directory and vary the user build flags between identical checks.
  Expect the same AST cache hits and findings. Use temporary package prefixes.
  Construct small source fixtures inside the tests. Exercise both launchers
  on their respective platforms, local paths with spaces, stale edits and a
  second repair pass. In a mixed change containing C++ and a script, assert
  that only the C++ file is checked. For a tools-only change, assert that the
  selection is empty. Run the end-to-end cases through the installed command
  with text and JSON output. Add the working command to `skills/audit/SKILL.md` and document
  provisioning and executable locations in `docs/dependencies.md`.

### 2. Complete C++ filename and layout checks

**Files**

- **Modify** `tools/zverify/source`,
  `tools/zverify/test/source-test`.

Extend `source` and `source-test` with the 98-column limit,
eight-column tab stops, and the filename exceptions in the candidate table.

### 3. Complete C++ naming, class shape, and framework checks

**Files**

- **Modify** `tools/zverify/cpp`,
  `tools/zverify/test/cpp-test`,
  `skills/discovery/SKILL.md`,
  `skills/implementation-audit/SKILL.md`.

Extend `cpp` and `cpp-test` with the language, naming, encapsulation,
and framework rows of the candidate table. Use source tokens for spelling,
Clang declaration bindings for access and desugared types for template families.
For a macro expansion, retain both its source invocation and its AST evidence.
A generated name may have a scratch-buffer spelling location. Report the
editable invocation or definition. Withhold an automatic edit when the
source range is ambiguous or one change would affect other expansions.

For example, `global -dx ZuFields_Plain` leads to `ZuStruct(Plain, (value))`.
Clang reports a `TypeAliasDecl` for `ZuFields_Plain` with underlying type
`ZuTypeList<ZuField_Plain_value>`. The AST expansion location and the Global
tag identify the same authored line. This illustrates why a tag's kind alone
cannot settle a C++ type question. [Macro invocation](../../../zf/test/ZfStructTest.cc) · [Macro definitions](../../../zu/src/ZuStruct.hh) · [Ctags rules](../../../.ctags.d/z.ctags)

Add a regression fixture with a token-pasting macro and the corresponding
repository Ctags rule. Build its Global indexes, collect its Clang AST and
assert that the finding identifies both the generated declaration and its
authored invocation. Exercise two declarations from one invocation and a
conditional branch absent from the AST. An unindexed macro use must still
be discoverable in the source.

Supply a violation and a documented exception for every rule with an exception.
Include a friend accessing private data and the permitted base/derived case,
a template-dependent singleton accessor, and several aliases of one view
template. In `cpp-test`, select a single source file declaring a
`constexpr` object through a type alias defined in another module's header.
Change only the alias between a `ZuSpan` specialization and a permitted type.
Verify that `constexpr_span` follows the resolved type and that the finding
cites both the selected declaration and the external alias. Exercise the missing macro-reference tag case with a populated
source file. Gate the slice on correctly reporting the declaration and use,
identifying ambiguous source evidence, and leaving layout or public API
changes for review. Update `skills/discovery/SKILL.md` with the Global navigation
commands and `skills/implementation-audit/SKILL.md` with change-scoped checking.

### 4. Add lifetime, performance, and shard inspection

**Files**

- **Modify** `tools/zverify/cpp`,
  `tools/zverify/test/cpp-test`,
  `skills/implementation/SKILL.md`,
  `skills/optimization/SKILL.md`.

Extend `cpp` and `cpp-test` with the remaining lifetime, performance,
and teardown rows. Begin with intraprocedural paths. Track declaration identity,
storage duration, alias creation, transfer, invalidation, and subsequent use.
Carry a fact across a branch merge only if all incoming paths support it, or
show the particular feasible path that proves the defect. Across calls, cite the resolved declaration or implementation that
establishes a transfer, invalidation, or dispatch. If the source leaves the
callee's behavior unresolved, limit the finding to what the caller shows.

For allocations in loops, cite the allocating expression and the enclosing
loop. Start with an allocating `new` expression and calls whose definitions
show an allocation. A placement construction in existing storage is a valid
comparison. For a container holding `ZmRef<T>`, show where the separate node
and retained reference occur. Whether ownership justifies the cost can remain
a review question.

Use paired source fixtures to test these rules, escaping and immediate
callbacks, invalidated and surviving handles, repeated pure reads with and
without an intervening mutation, and known and unresolved shard dispatch. For
timer teardown, return the registration, cancellation, drain, and release sites
as review evidence. Test that an incomplete path triggers neither a proven
violation nor an automatic edit. Update `skills/optimization/SKILL.md` with
the before-and-after command and `skills/implementation/SKILL.md` with the
slice handoff. Accept the slice when evidence identifies the relevant operations
and the report limits conclusions to what the source establishes.

### 5. Align Windows build recording and qualify the installed CLI

**Files**

- **Create** `packaging/tests/windows-build-selection`.
- **Modify** `zconfig.ps1`,
  `docs/build.md`.

- Align native Windows build selection with Linux. After a successful native
  configure, `zconfig.ps1` writes the absolute build directory as one UTF-8
  line without a BOM to `build/.z-build-dir`, using a temporary file in the
  same directory and an atomic replacement. A failed configure or a cross
  configuration preserves the previous selection. If the checkout is
  read-only, let a successful external build be selected explicitly.
  Document this contract for both platforms in `docs/build.md`.
  [Linux configuration](../../../zconfig.sh) · [Windows configuration](../../../zconfig.ps1)
- In a native Windows regression, configure two native build directories in
  sequence, including an external path with spaces. Check the recorded
  absolute path after each success. Verify that a failed configure and a
  cross configure both preserve the last successful native selection.
- Run the package tests and exercise the installed CLI on Linux and Windows
  with `zverify --module zm`. Compare sampled findings with the cited rules and
  verify the launchers with both supported package managers.

### 6. Deliver the documentation integrity checker

**Files**

- **Create** `tools/zverify/markdown`,
  `tools/zverify/docs`,
  `tools/zverify/links`,
  `tools/zverify/organization`,
  `tools/zverify/test/docs-test`.
- **Modify** `tools/zverify/cli`,
  `tools/zverify/package.json`,
  `tools/zverify/package-lock.json`,
  `tools/zverify/pnpm-lock.yaml`,
  `skills/planning/SKILL.md`,
  `skills/planning-clarification/SKILL.md`,
  `skills/requirements/SKILL.md`,
  `skills/maintenance/SKILL.md`.

Register the documentation group for both document and skill Markdown in
`zverify`. Resolve links
from the containing file and report the referring file, line, destination
and applicable rule.

- Parse Markdown with `remark-parse` and GitHub extensions with `remark-gfm`.
  Resolve inline and reference-style links, images and local HTML links and
  anchors. Use `github-slugger` for heading fragments, including duplicates.
  Ignore examples in code and leave external URL availability outside the scan.
  On a rename, deletion or heading change, examine incoming links from other
  documents even when the referring document was untouched.
- Apply organization rules by document role. For work under `arc/`, check the
  project and phase indexes, numbered phase directory names and navigation
  from each parent index. Keep `README.md` as the human entry point and
  `EGM.md` as the EGM contract where that convention applies. Cite the rule
  when flagging a misplaced or unindexed document. [Archive rules](../../../AGENTS.md#work-archive) · [EGM contract index](../../../EGM.md)
- Run the CLI against paired fixtures. Include a broken and corrected link
  from the pattern fixed in `f2a4a4d`, a renamed target with an unchanged
  referrer, duplicate heading slugs, a fenced example and an unindexed archive
  phase. Select one document linking to a heading in another file. Remove and
  restore only the destination heading and assert that `local_link_anchor`
  changes at the referring link. Check the exact location in JSON and the finding's exit status.
  In `docs-test`, bracket a broken link with HTML push/disable and pop
  comments. Assert that an identical link after the pop and a link in a
  second file still report. Repeat with directive text inside inline and
  fenced code to confirm the example text is inert.
  Exercise a Markdown-only checkout with the C++ tools absent and no configured build.

### 7. Deliver the skill authoring checker

**Files**

- **Create** `tools/zverify/skills`,
  `tools/zverify/metadata`,
  `tools/zverify/discovery`,
  `tools/zverify/test/skills-test`.
- **Modify** `tools/zverify/cli`,
  `tools/zverify/package.json`,
  `tools/zverify/package-lock.json`,
  `tools/zverify/pnpm-lock.yaml`,
  `tools/zverify/test/cli-test`,
  `skills/maintenance/SKILL.md`,
  `skills/z-skills/SKILL.md`.

Run the skill group on workflow Markdown using the parsed
documents from slice 6. Selecting one skill also reads its routing entry and
the references needed to assess discovery.

- Read YAML frontmatter with `yaml`. Check the required `SKILL.md`, the
  directory/name match, name syntax and length, and a nonempty description
  within the specified limit. Cite the Agent Skills specification for format
  failures. Flag a description whose trigger needs clarification for author
  review. [Agent Skills specification](https://agentskills.io/specification)
- Follow the task routes from `skills/z-skills/SKILL.md` to each workflow.
  Check that supporting Markdown under a skill's `references/` is reachable
  from its entry point. Use a visited set so cycles terminate. A workflow or
  reference reachable only from the human README is missing from agent
  discovery. Give the author the missing route or resource. Keep longer
  explanations in linked references where that improves progressive disclosure.
  [Agent index](../../../skills/z-skills/SKILL.md) · [Human guide](../../../skills/README.md)
- The documentation group reports an ordinary broken file or fragment link
  once. The skill group reports distinct authoring issues, such as a workflow
  absent from the agent index. Build the discovery graph from the same parsed
  links used for documentation integrity. Test a valid
  skill, malformed metadata, a name mismatch, an unindexed workflow, an
  orphaned reference and a reachable cycle. Pair each defect with a corrected
  fixture and verify diagnostics through the installed command. Select only a
  workflow's `SKILL.md` and remove and restore its sole incoming route in a
  different skill. Verify that `workflow_reachability` changes for the selected
  workflow while its contents stay identical.
- In `skills-test`, exercise HTML-comment commands in skill Markdown,
  including a comment naming both a skill check and a documentation check.
  Assert that both findings are suppressed in that range and that enabling
  only the skill check restores its findings. Verify that a linked
  reference begins with fresh state, and that extra prose in a directive
  comment leaves findings visible.

### Package tests and CI

In slice 7, put the mixed-file regression in `tools/zverify/test/cli-test`. The package's `node --test`
entry runs setup, CLI, C++, documentation and skill regressions.
After installing dependencies, run the package tests from the checkout root.

```sh
npm --prefix tools/zverify test
```

Include one `zverify --change BASE --json` fixture with a C++ source, an ordinary
document, a skill entry point and a supporting reference. Assert the exact
findings and locations for each file, one diagnostic per broken link and one
combined exit status. Leave a check disabled in one file and exercise it in
the next.

Each suite materializes its target outside the tool project, runs the CLI with
that target as its root, and asserts both diagnostics and exit status. Test the
exclusions with intentionally invalid inputs inside a mock tool project in the
target checkout. The package test exits nonzero for a regression, including a
missing expected finding.
