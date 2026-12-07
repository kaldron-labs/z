# Database and application module audit

The audit covers `zdb`, `zdb_sl`, `zdb_pq`, `zdf`, `ztc`, `zum`, `zrl`,
`zgtk`, and `zdash`. It follows the [audit skill](../../../skills/audit/SKILL.md)
and uses the [autonomous execution skill](../../../skills/yolo/SKILL.md).

## Verification setup

The Clang Debug build in `build/clang-module-audit` enables the applicable
unit, integration, interoperability, example, and benchmark targets.
The verifier uses their recorded compile commands. Include forwarding files
resolve each group's headers to current sources and an external path for the
configured dependency headers keeps the AST focused on the audited modules.
The SQLite codec has separate store, inspector, and unit-test contexts.
The PostgreSQL PGXS extensions use the C toolchain and have separate
regression coverage.

Some large translation units use a temporary Clang emitter that records
repeated types by reference and encodes repeated include metadata.
It shortens JSON indentation and restores the projected tree before
verification. The restored projection matched stock on a nested
include and macro fixture and on ZrlGlobber. It matched the established
factored projection on ZumClientTest. The installed verifier can read
the resulting caches through its standard CLI.

## Repairs

- The terminal examples keep borrowed callback state alive through receiver
  shutdown. Deferred editor printing owns the submitted callable.
- Command reversal preserves the operation and virtual key when negating
  the argument. Terminal-open and input-completion waits are instance-local.
- Readline startup error reporting leaves the opener free to handle failure.
  Linux terminal setup closes acquired descriptors on early failures.
- The History and Globber callback factories form pointers to exported
  methods in their defining library. This allows MinGW-target Clang to
  compile consumer translation units without forming constant pointers to
  DLL imports.
- ZGtk registers a GTK-safe tree model type name. Queued GTK and dashboard
  log events own the GLib error text, and the demo detaches GTK before
  stopping its scheduler.
- The [tree model](../../../zgtk/src/ZGtkTreeModel.hh) reserves space for
  the prefix, mangled name, and terminator before appending the name.
- The verifier applies its direct base/derived access rule inside
  member lambdas. The regression keeps the unrelated friend case flagged.
- The shared URI error factory is inline so the telemetry hub test can
  link two translation units that include its definition. A reduced
  two-unit link fails on the original definition and passes with the
  repaired header.
- Telemetry and identity documentation links point to the current CMake
  manifests, local terminology, and archived measurement summaries.
- DataFrame configuration uses the normal database table initializer
  for its fixed set of default table names.
- Database accessors keep recovery epochs, allocator handles, and store
  open state behind their owners. Fixture completions return owned
  results through their completion handoffs. The PostgreSQL vector
  diagnostic uses one iterator for its displayed elements.
- Telemetry readiness has a linkage-safe type. Listener storage reserves
  capacity before setup and keeps one pooled node per independent link.
- Identity saga steps place their input fields in the owning step, preserve
  member order, and use private headers within the filename limit.
- Requests update their own completion, timer, and retirement state.
  The request pool retains list ownership and keeps admission credit
  reserved until retirement. The ping example logs catalog publication
  errors before waking the thread waiting on the result.
- The OIDC HTTP test drains the request callback before inspecting its
  outputs, including when the completion wait times out.

## Verification

- The final stock Linux runs passed all nine modules with 430 selected
  files and 218 recorded compile contexts. They reported zero proven
  findings, errors, and coverage gaps.
- All 67 verifier tests passed.
- Source-level checks passed for 379 C++ and schema files. The documentation
  scan passed for 53 selected files and their incoming links.
- The Zrl module audit passed 30 selected files in each of the Linux and
  MinGW-target runs, with 14 recorded translation units per run. Both
  reported zero proven findings, errors, and coverage gaps. The review
  notes concern synchronous visitors and callbacks that borrow state
  declared before their receiver.
- Native Zrl line and terminfo tests passed. A pseudo-terminal run accepted
  a line and exited on EOF. Startup without a controlling terminal or
  terminfo entry returned promptly. Focused Memcheck runs passed for the
  line test and the two readline and CLI startup failure paths.
- The Zrl line and terminfo tests also passed with AddressSanitizer and
  leak detection. An isolated readline startup check ran LeakSanitizer
  after framework cleanup and passed. The default exit check runs before
  that cleanup and reports callback objects behind tagged `ZmContext`
  pointers as unreachable.
- The combined ZGtk and dashboard audit passed 25 selected files and eight
  recorded translation units with zero proven findings, errors, and gaps.
  Its review notes cover synchronous visitors and bounded completion
  handoffs. The current stock verifier replayed all eight cached ASTs.
- The focused GTK value and startup tests passed. Xvfb smoke runs covered
  Glade load failure and a successful window lifecycle. The native
  dashboard OAuth fixture passed authorization and seven refresh rotations.
  The mapped dashboard fixture passed natively and under Memcheck with
  the repository's Fontconfig suppression and no definite or indirect leaks.
- The final Linux DataFrame audit passed 22 selected files and nine recorded
  translation units with zero proven findings, errors, and gaps. The review
  notes concern synchronous callbacks and test state held until completion.
  The focused compression and statistics tests passed natively and under
  Memcheck.
- Stock audits passed for Zdb, SQLite, and PostgreSQL with 30, nine, and
  seven recorded translation units respectively and no proven findings,
  errors, or gaps. The alternate SQLite codec contexts also passed.
- The native database smoke, replication, deferred replication and saga
  recovery fixtures passed. The rebuilt PostgreSQL codec test passed all
  13 groups.
- The SQLite unit and integration CTest labels passed all eight tests.
  The native DataFrame store test passed. Staged PostgreSQL extension
  regressions and all three PostgreSQL integration tests passed against
  a private server. The repaired ping resource-server example linked.
- The telemetry module audit passed 43 selected files and 22 recorded
  Linux translation units. Three targeted MinGW contexts also passed.
  Native telemetry tests covered the hub, HubRx and load fixtures. The
  HubRx and load fixtures passed Memcheck. ZtcAlertTest passed natively.
  Its live and cross-date cases failed under Memcheck in both the audited
  build and the original baseline.
- The identity client test passed natively. A focused harness ran the
  existing ZumMgmtTest request-lifecycle case against the baseline and
  repaired request implementation. Both passed all 95 assertions. The
  repaired run reported no Memcheck errors or definite or indirect leaks.
- The final identity module replay passed 219 selected files and 119
  recorded Linux translation units. Its review notes concern synchronous
  visitors, callback completion waits and owner drains, and retained work
  credits. Targeted MinGW AST and CLI syntax checks also passed.
- The native OIDC HTTP fixture passed, including its Memcheck run. A
  controlled timeout held the callback until shutdown began. The baseline
  read the untouched result while the repaired fixture observed completion.
  CMake regenerated the daemon support and test targets after the header
  renames.
