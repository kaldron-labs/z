import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { existsSync, mkdtempSync, readFileSync, readdirSync, realpathSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const fixture = fileURLToPath(import.meta.url);

if (process.env.Z_RESIDUE_FIXTURE === 'child') {
  const work = process.env.TMPDIR;
  assert.equal(path.dirname(work), process.env.Z_LOGDIR);
  assert.equal(process.cwd(), path.join(work, 'suite'));
  assert.equal(tmpdir(), work);
  writeFileSync('child.txt', process.env.Z_LOGDIR);
} else if (process.env.Z_RESIDUE_FIXTURE) {
  const child = spawnSync(process.execPath, [fixture], {
    env: { ...process.env, Z_RESIDUE_FIXTURE: 'child' },
    stdio: 'inherit',
  });
  if (child.error) throw child.error;
  assert.equal(child.status, 0);
  assert.equal(readFileSync('child.txt', 'utf8'), process.env.Z_LOGDIR);
  console.log('1..1');
  console.log(process.env.Z_RESIDUE_FIXTURE === 'pass' ? 'ok 1' : 'not ok 1');
} else {
  const [zprove] = process.argv.slice(2);
  assert(zprove, 'Usage: node packaging/tests/test-residue.mjs ZPROVE_JS');
  const launcher = fileURLToPath(new URL('../../scripts/run-zprove.mjs', import.meta.url));
  const scratch = mkdtempSync(path.join(realpathSync(tmpdir()), 'z residue '));
  const defaultRoot = path.join(scratch, 'build', 'logs');
  const override = path.join(scratch, 'explicit logs');

  function exercise(mode, logdir) {
    const env = { ...process.env, Z_RESIDUE_FIXTURE: mode,
      Z_TAP_INTERPRETER: process.execPath, Z_TAP_STAGED_PROGRAM: 'fixture.mjs' };
    delete env.Z_LOGDIR;
    if (logdir) env.Z_LOGDIR = logdir;
    const result = spawnSync(process.execPath, [
      launcher, path.resolve(zprove), defaultRoot, fixture, 'suite', fixture, 'suite/fixture.mjs',
    ], { env, encoding: 'utf8' });
    if (result.error) throw result.error;
    return result;
  }

  try {
    const passed = exercise('pass');
    assert.equal(passed.status, 0, passed.stdout + passed.stderr);
    assert.deepEqual(readdirSync(defaultRoot), []);

    const failed = exercise('fail', override);
    assert.equal(failed.status, 1, failed.stdout + failed.stderr);
    const retained = readdirSync(override);
    assert.equal(retained.length, 1);
    const work = path.join(override, retained[0]);
    assert(failed.stderr.includes(`Test working directory retained at ${work}`));
    assert.equal(readFileSync(path.join(work, 'suite', 'child.txt'), 'utf8'), override);
    assert(existsSync(path.join(work, 'tap')));
    rmSync(scratch, { recursive: true });
  } catch (error) {
    console.error(`Artifact verification retained at ${scratch}`);
    throw error;
  }
  console.log('TAP residue placement, cleanup, and failure retention passed');
}
