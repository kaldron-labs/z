import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { cpSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { test } from 'node:test';
import { fileURLToPath } from 'node:url';

const repository = fileURLToPath(new URL('../..', import.meta.url));

test('native Windows configuration records only the last successful native build', {
  skip: process.platform !== 'win32' && 'requires native Windows'
}, t => {
  const scratch = mkdtempSync(join(tmpdir(), 'z-build-selection-'));
  t.after(() => rmSync(scratch, { recursive: true, force: true }));
  const root = join(scratch, 'checkout with spaces');
  mkdirSync(join(root, 'scripts'), { recursive: true });
  cpSync(join(repository, 'cmake'), join(root, 'cmake'), { recursive: true });
  cpSync(join(repository, 'zconfig.ps1'), join(root, 'zconfig.ps1'));
  // The command and CMake driver are the production scripts. The fixture has
  // no library dependencies and uses the runner's CMake and Ninja directly.
  writeFileSync(join(root, 'scripts/setup-windows-tools.ps1'), 'param($Cache,$Tools,$Selection,$Scope,[switch]$PreferInstalled,[switch]$OfferPackageScopes)\n');
  writeFileSync(join(root, 'CMakeLists.txt'), `
cmake_minimum_required(VERSION 3.25)
project(Selection NONE)
if(NOT Z_CONFIG_TARGET STREQUAL CMAKE_SYSTEM_NAME)
  message(FATAL_ERROR "Fixture target mismatch: \${CMAKE_SYSTEM_NAME}")
endif()
if(CMAKE_BINARY_DIR MATCHES "failed")
  message(FATAL_ERROR "Deliberate configure failure")
endif()
`);
  const toolchain = join(scratch, 'linux toolchain.cmake');
  writeFileSync(toolchain, 'set(CMAKE_SYSTEM_NAME Linux)\n');
  const record = join(root, 'build/.z-build-dir');

  function configure(build, ...args) {
    const result = spawnSync(process.env.ZVERIFY_POWERSHELL ?? 'pwsh.exe', [
      '-NoProfile', '-NonInteractive', '-File', join(root, 'zconfig.ps1'),
      '--non-interactive', '--components=foundation', '--profile=consumer', `--build-dir=${build}`, ...args
    ], { cwd: root, encoding: 'utf8' });
    assert.ifError(result.error);
    return result;
  }

  const first = join(root, 'build/first');
  const second = join(scratch, 'external build');
  for (const build of [first, second]) {
    const result = configure(build);
    assert.equal(result.status, 0, result.stdout + result.stderr);
    assert.deepEqual(readFileSync(record), Buffer.from(build + '\n', 'utf8'));
  }
  const failed = configure(join(scratch, 'failed'));
  assert.notEqual(failed.status, 0);
  assert.match(failed.stdout + failed.stderr, /Deliberate configure failure/);
  assert.deepEqual(readFileSync(record), Buffer.from(second + '\n'));
  const cross = configure(join(scratch, 'cross'), '--target=linux', `--toolchain=${toolchain}`);
  assert.equal(cross.status, 0, cross.stdout + cross.stderr);
  assert.deepEqual(readFileSync(record), Buffer.from(second + '\n'));
});
