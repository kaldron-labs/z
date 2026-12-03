import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { cpSync, existsSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';
import { fixture, project, repository, rules, verify, windows } from './fixture.mjs';

for (const manager of ['npm', 'pnpm']) {
  test(`locked ${manager} installation and launcher work outside the checkout`, t => {
    const available = windows ? spawnSync('cmd.exe', ['/d', '/c', manager, '--version']) :
      spawnSync(manager, ['--version'], { env: { ...process.env, COREPACK_ENABLE_NETWORK: '0' } });
    if (available.status !== 0 && manager === 'pnpm' && !process.env.CI)
      return t.skip('pnpm is unavailable');
    assert.equal(available.status, 0, String(available.stderr));
    const f = fixture(t);
    const packageDir = join(f.root, 'tools/zverify');
    cpSync(project, packageDir, {
      recursive: true,
      filter: file => !/(?:^|[\\/])(?:node_modules|test)(?:[\\/]|$)/.test(file)
    });
    f.write('docs/example.md', '[Bad](missing.md)\n');
    const prefix = join(f.root, 'test prefix', manager);
    const result = spawnSync(process.execPath,
      [join(packageDir, 'setup.mjs'), '--manager', manager, '--prefix', prefix], { encoding: 'utf8' });
    assert.equal(result.status, 0, result.stderr);
    const launcher = join(f.root, 'scripts', windows ? 'zverify.cmd' : 'zverify');
    assert.ok(existsSync(launcher));
    const args = ['check', '--path', 'docs/example.md'];
    const report = windows ?
      verify('cmd.exe', ['/d', '/c', '%ZVERIFY_TEST_LAUNCHER%', ...args],
        { cwd: repository, env: { ZVERIFY_TEST_LAUNCHER: `"${launcher}"` } }) :
      verify(launcher, args, { cwd: repository });
    assert.equal(report.status, 1);
    assert.deepEqual(rules(report), ['local_link_target']);
    f.write('docs/example.md', '# Fixed\n');
    const passed = windows ?
      verify('cmd.exe', ['/d', '/c', '%ZVERIFY_TEST_LAUNCHER%', ...args],
        { cwd: repository, env: { ZVERIFY_TEST_LAUNCHER: `"${launcher}"` } }) :
      verify(launcher, args, { cwd: repository });
    assert.equal(passed.status, 0, passed.stderr);
  });
}

test('verification host capabilities are exclusive to the contributor profile', () => {
  for (const compiler of ['GCC', 'Clang']) {
    for (const profile of ['consumer', 'contributor']) {
      const result = spawnSync('cmake', [`-DZ_BUILD_PROFILE=${profile}`, `-DCMAKE_CXX_COMPILER_ID=${compiler}`,
        '-DCMAKE_SYSTEM_NAME=Linux', '-P', join(repository, 'cmake/ResolveBuild.cmake')], { encoding: 'utf8' });
      assert.equal(result.status, 0, result.stderr);
      const requirements = result.stdout.trim().split(';');
      for (const name of ['analysis-clang', 'global', 'universal-ctags', 'node'])
        assert.equal(requirements.includes(name), profile === 'contributor', `${compiler}/${profile}/${name}`);
    }
  }
});
