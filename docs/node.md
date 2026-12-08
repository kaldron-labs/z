# Node.js scripting guidelines

Part of the repository guidance mapped in [AGENTS.md](../AGENTS.md). Apply
these guidelines when adding or maintaining Z-owned non-C++ scripts, programs,
and their tests. The JavaScript conventions come from
`~/src/kaldron-demo/cli/AGENTS.md`. The lint baseline comes from
`~/src/kaldron-demo/factory_sim/eslint.config.js`.

## Runtime and source layout

- Use JavaScript with ECMAScript modules (ESM) on the supported Node.js
  runtime starting at 22.12. Use `import` and `export` for
  module interfaces and the `node:` prefix for Node.js built-ins. An
  otherwise standalone script can use `export {}` to mark it as ESM.
- Use extensionless source filenames. On Linux, make program entry points
  executable and set the first line to `#!/usr/bin/env node`. On Windows,
  supply a `.ps1` wrapper that resolves the same program from
  `$PSScriptRoot`, forwards arguments, and propagates the exit code.
- Keep a utility standalone without a package manifest when it can run on
  Node.js built-ins alone. When it needs external modules or non-code
  resources, give the package its own `package.json` with `"type": "module"`,
  the required resources, and the locks it uses. Prefer pnpm and use a
  frozen install. Keep npm as the fallback where supported.
- Acquire programs kept in sync with third-party interoperability frameworks
  on demand in their upstream runtime and source format. Keep their source
  outside the repository. Z-owned launchers, orchestration, and assertions
  follow this guide.

## JavaScript style

- Indent with two spaces. Use single quotes for ordinary string literals
  and semicolons to terminate statements. Use template literals for
  interpolation or multiline content.
- Use camelCase for JavaScript functions and variables, PascalCase for
  classes, and UPPER_SNAKE_CASE for named constants such as limits and
  protocol values. Use kebab-case or snake_case for filenames. Preserve
  the spelling of external fields and protocol keys.
- Use small, focused modules and prefer pure helpers for parsing, validation,
  and data shaping. Keep lines concise and return early on validation paths.
  Use `async`/`await` for sequential asynchronous work and give thrown or
  caught errors clear messages.
- Read environment-specific values from arguments or configuration. Keep
  credentials and local TLS material out of the repository. Prefer Chalk
  for terminal styling where the CLI already uses it.
- Use argument arrays for child processes. Report user-facing errors to
  stderr, return nonzero status on failure, and keep machine-readable
  stdout free of diagnostics. Close resources that the program owns when
  work finishes or fails.

## Tests and lint

- Use Vitest for JavaScript unit and integration test suites. Keep test
  names descriptive and use small fixtures with teardown hooks. Select the
  Node environment and include extensionless test filenames explicitly.
  Add focused coverage when changing parsing, authentication, or request
  execution. Record commands and observed results when checking behavior
  against a running service.
  Keep native CTest and zprove entry points on their existing TAP contract
  when Node.js is the test driver.
- Apply [Z's ESLint flat configuration](../tools/zverify/dev/eslint-config)
  across repository Node.js sources. It uses `eslint-plugin-n`'s recommended
  rules, Node.js globals, and a read-only `Buffer`. It retains the
  `factory_sim` rule overrides and enforces Z's two-space indentation,
  quotes, semicolons, and Node.js runtime floor.
- Run `pnpm --dir tools/zverify lint` and `pnpm --dir tools/zverify test` on
  changed Node.js code. See [Testing Z](testing.md) for native and
  interoperability suites.

```sh
pnpm --dir tools/zverify install --frozen-lockfile --ignore-scripts
pnpm --dir packaging install --frozen-lockfile --ignore-scripts
pnpm --dir scripts/toml install --frozen-lockfile --ignore-scripts
pnpm --dir tools/zverify lint
pnpm --dir tools/zverify test
```

The identity-provider tests use OpenSSL from `PATH`. On Windows, include
`-TLS` when running `scripts/setup-windows-tools.ps1`. Install the locked
fixture package before running the Windows residue checks.

```powershell
pnpm --dir zi/itest/residue install --frozen-lockfile --ignore-scripts
```
