# Python and Node.js migration plan

## Goal and scope

Bring repository-owned Python and Node.js code into conformance with the
[framework guidelines](../../../docs/framework.md#non-c-scripts-and-programs).
Convert Python behavior to Node.js ESM or remove an obsolete Python dependency
once its callers have migrated. Update existing Node.js files, launchers and
installers together with their callers.

The [inventory](inventory.md) covers 56 Python files and 29 Node.js files,
plus embedded Python and JavaScript. It uses the Git-tracked tree and
non-ignored worktree files, including the in-progress `scripts/zdash-local`.
Shell and PowerShell callers are included where they embed or invoke these
programs. A broader conversion of shell programs, Go and .NET peers, and
other languages is outside this Python and Node.js plan. The
[third-party interoperability rule](../../../docs/framework.md#third-party-interoperability-programs)
applies across languages. Programs kept in sync with those frameworks retain
their native language and must be fetched on demand. Z-owned launchers and
test logic remain in scope. Submodule sources, installed dependencies,
generated files, historical archive material and recorded command fixtures
are outside the Python and Node.js source counts.

## Common changes

- Rename source files and relative imports together. Use an extensionless
  filename, for example `cpp-test` for the verifier’s C++ regression tests. Give Linux entry points
  the exact first line `#!/usr/bin/env node` and an executable Git mode.
  Provide a same-name `.ps1` wrapper for each program entry point. Resolve
  its target from `$PSScriptRoot`, forward arguments and propagate
  `$LASTEXITCODE`. Shared modules, workers and test files loaded by a runner
  are imports or runner inputs and use that entry point's launcher.
- Follow the [Node.js scripting guidelines](../../../docs/node.md) for
  JavaScript style, Vitest and ESLint. Keep standalone utilities on Node built-ins
  where practical. Package programs that need non-code resources with
  `"type": "module"`, the resources and a pinned dependency lock. Keep a
  package where an actual package dependency or an installation contract
  requires it. Prefer pnpm for provisioning and CI, with npm as an available
  fallback. Preserve locked and offline modes.
- Preserve arguments, stdin, stdout, stderr, exit statuses, fixture formats,
  working directories and timeouts. Preserve child cleanup on partial
  startup, timeout and interrupt. Use argument vectors for process
  launches, and keep streaming tools streaming. Account for Python integer
  precision and timestamp representation during ports where fixture output
  compares exact values.
- Change every live caller in the same slice. Search by old basename,
  interpreter, import name, staged file list and package entry point.
  Update CMake and CTest commands, CI, packaging allowlists, Docker stages,
  setup scripts, documentation, and launch strings embedded in native tests.
  Remove the old paths after their callers have moved.

## Implementation and verification

### 1. Bring existing Node.js tooling into conformance

- The zprove installer now runs as [install-zprove](../../../scripts/install-zprove)
  or [install-zprove.ps1](../../../scripts/install-zprove.ps1) on Windows.
  Use pnpm when available in the locked provisioning branch as well as
  scope-based setup. Give the pnpm path a
  frozen lock for the same pinned zprove release. Keep npm fallback tied
  to its lock, and check cache keys, archive integrity, `--offline`,
  `--find`, `--path` and scope selection. The manifest in
  `packaging/dependencies/zprove` is provisioning input, so it remains
  separate from the setup entry point.
- Rename the zverify CLI, setup command, modules, workers and tests as one
  change. Update static and dynamic imports, worker URLs, installer source
  selection and cache hashing, manifest `bin`, and the test runner.
  Select extensionless test paths explicitly in Vitest. Keep the
  zverify package for its real dependencies. Stage a complete runtime file
  set with controlled permissions, and make the installed Windows launcher
  PowerShell. Move the generated Linux launcher's environment setup into the
  extensionless Node entry point or its generated Node launcher, preserving
  the checkout root and tool search path. Update the installer tests and all
  live references to the generated launcher, including ignored-file rules.
- Rename the Windows build-selection test and run it through the updated
  CI command. Move the inline version check in `scripts/setup-deps` to an
  ESM invocation. Update `.github/workflows/ci.yml`,
  `.github/workflows/zverify.yml`, `cmake/ZTests.cmake`,
  `scripts/setup-deps`, `scripts/setup-windows-tools.ps1`,
  `packaging/images/Dockerfile`, and the build, dependency, testing and
  workflow docs. Run the existing zverify suite, exercise both workers and
  local staged installation, then check wrapper arguments and exit status
  in native Windows CI. Test the existing Node.js 22.12 runtime floor.

### 2. Convert standalone build, release and data tools

- Port the Make clean and packaging dispatchers, GNU Global hook, release
  manifest, source archive tools and inline release/CI helpers listed in the
  inventory. Update `scripts/cmake-make`, `gtags.conf`,
  `packaging/source-excludes.txt` where needed, and archive inclusion and
  verification lists. Preserve the existing staged archive contents,
  reproducibility, executable modes, submodule inputs and release selection.
- Port `toml-to-json` with a maintained locked TOML parser if needed.
  Check dates, times and JSON output against existing TOML fixtures,
  including the .NET package lock, QUIC results and Autobahn reports.
  Convert the zv TOML interoperability checker in the same slice.
  Validate clean/package commands with temporary build trees, compare the
  GNU Global file list and release manifests, and run source archive and
  PGXS smoke checks.
- The [Debian installer verifier](../../../packaging/debian/verify-installer)
  drives a Node-managed PTY to preserve interactive prompts and input. Exercise
  the prompt, timeout, failure and exit paths against the staged Debian
  installer.

### 3. Migrate shared fixtures and their consumers

Apply the phase 4 provenance check before converting any interoperability
fixture or peer.

- Port `zi_test_residue` and its self-test first. Preserve command and
  environment handling, residue checks, timeout diagnostics and cleanup.
  Update the `zi` launcher and CTest registration.
- Port the shared `zumhttp` and `zumidp` code with the zum consumers,
  then the ztc and zdash consumers including `zdash-local`. Use existing
  OpenSSL tooling or Node crypto for the required formats, with the current
  certificate, JWT, key and HTTP fixtures as the parity cases. Update the
  affected CMake fixtures, native test launch strings and READMEs. Exercise
  local startup, OAuth, telemetry, rekey, vault, federation and teardown
  through the existing integration entry points. Run dashboard checks
  headlessly where supported.
- Port the FIX and gRPC runners and their callers. Preserve FIX benchmark
  data and self-test expectations, and keep the external QuickFIX, Go and
  .NET peers in the interoperability tests. Move the shared zutcp trace
  parsing used by the FIX benchmark before its callers switch, or land
  those dependent changes together.
- Port zutcp analysis, kernel peer and recovery fixtures, including embedded
  Python in shell callers. Preserve records, socket and namespace behavior
  and cleanup. Where a fixture needs a native socket operation Node cannot
  express, use a small native helper or an existing host tool and keep the
  orchestration in Node. Compare existing analyzer self-tests and use the
  current test environment for gated network cases.

### 4. Resolve code tied to another tool's runtime

Before porting an interoperability program, establish its provenance and
whether it must track a third-party framework. For synced code, replace any
checked-in copy with on-demand acquisition from its maintained source,
pinned to the revision or image digest exercised by the suite. Fetch only
when the suite is selected, keep downloads in the existing dependency cache
or build area, and preserve offline reuse where supported. Track source and
revision metadata in Z. Treat Z-authored drivers that call or link to a
third-party peer as local code.

1. **Conan recipes.** Conan loads the three Python recipes as plugins.
   Inventory the current `conan export`, `conan install` and package test
   contract. Keep package selection and staging in Node where possible.
   Decide whether to retain the host-required recipes as a documented
   exception or retire the Conan entry points after a replacement is
   accepted. Renaming or wrapping a Python recipe cannot make it a Node
   program. Verify dependency and Z package exports plus a consumer build
   before changing the supported packaging interface. The interoperability
   exemption applies to interoperability programs and leaves this packaging
   decision open.
2. **GDB trace script.** The Node.js tracer uses GDB/MI to observe allocation
   requests, capacity extensions and the actual copy call sites. Comparison
   on the same Linux x86-64 release binary reproduced the counter data.
   The GDB Python adapter has been removed.
3. **QUIC Interop Runner.** The launcher fetches the
   [pinned external runner](../../../scripts/qir-acquire) when
   selected. The upstream Python runtime starts directly. Z-owned
   registration, result processing, preferred-address assertions and
   reporting use Node.js. The Python adapter and generated customization
   have been removed. Retain the upstream result alongside any correction
   backed by capture evidence. The verification includes cold acquisition,
   offline reuse, the existing result fixtures and a focused live matrix.

Track these three decisions here before marking their inventory rows migrated.
Preserve existing external tool contracts until the corresponding replacement
or exception is approved.

### 5. Remove obsolete Python setup and verify the full migration

- Remove `scripts/setup-python-packages.py`, venv selection, Python package
  checks and wheel setup only once their consumers are gone. Update
  `cmake/ResolveBuild.cmake`, `cmake/ZDependencyEnv.cmake`, Linux setup,
  Windows tool setup and dependency manifests, image layers, source archive
  inputs and docs. Keep capability checks belonging to remaining upstream
  requirements, including PGXS's pguint128 generator where applicable.
- Re-run the inventory with the updated scope. Require every in-scope
  Python file and embed to have a completed port, a removed caller, an
  on-demand external source under the interoperability exemption, or a
  separately approved host-language exception. Verify that synced programs
  are absent from the tracked tree and source archives, that ordinary builds
  skip those downloads, and that selected interop suites can provision them
  on a clean cache. Check that there are no live Node imports
  or entry points using the superseded file names. Check ESM loading,
  Linux executable modes and Windows wrapper parity across the supported
  entry points. Compare output and exit statuses using retained fixtures.
- Verify at the slice boundaries with existing tests and the current build
  configuration. At the final milestone incrementally rebuild affected
  dependents, run their CTest suites and interoperability checks in the
  existing build, and run the Windows wrapper and Windows configuration
  tests in existing CI. Record any environment-gated checks and audit the
  completed changes against the framework and affected module guidelines.
