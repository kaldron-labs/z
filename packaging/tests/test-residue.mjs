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
  switch (process.env.Z_RESIDUE_FIXTURE) {
    case 'skip': console.log('1..0 # SKIP optional peer missing'); break;
    case 'mixed': console.log('1..2\nok 1\nok 2 # SKIP optional peer missing'); break;
    case 'bail': console.log('Bail out! fixture disconnected'); break;
    case 'bad-plan': console.log('1..2\nok 1'); break;
    case 'signal': process.kill(process.pid, 'SIGTERM'); break;
    case 'exit':
      console.error('peer refused connection');
      console.log('1..1\nok 1');
      process.exitCode = 23;
      break;
    case 'fail': console.log('1..1\nnot ok 1 - payload mismatch'); break;
    case 'pass': console.log('1..1\nok 1'); break;
    default: throw new Error('Unknown fixture mode');
  }
} else {
  const [zprove] = process.argv.slice(2);
  assert(zprove, 'Usage: node packaging/tests/test-residue.mjs ZPROVE_JS');
  const launcher = fileURLToPath(new URL('../../scripts/run-zprove.mjs', import.meta.url));
  const scratch = mkdtempSync(path.join(realpathSync(tmpdir()), 'z residue '));
  const defaultRoot = path.join(scratch, 'build', 'logs');
  const override = path.join(scratch, 'explicit logs');

  function exercise(mode, logdir, { cli = zprove, interpreter = process.execPath, source = fixture, required = '' } = {}) {
    const env = { ...process.env, Z_RESIDUE_FIXTURE: mode,
      Z_TAP_INTERPRETER: interpreter, Z_TAP_STAGED_PROGRAM: 'fixture.mjs', Z_TAP_REQUIRED_ENV: required };
    delete env.Z_LOGDIR;
    if (logdir) env.Z_LOGDIR = logdir;
    const result = spawnSync(process.execPath, [
      launcher, path.resolve(cli), defaultRoot, fixture, 'suite', source, 'suite/fixture.mjs',
    ], { env, encoding: 'utf8' });
    if (result.error) throw result.error;
    return result;
  }

  try {
    for (const [mode, status] of [['pass', 0], ['mixed', 0], ['skip', 77]]) {
      const result = exercise(mode);
      assert.equal(result.status, status, result.stdout + result.stderr);
      assert.deepEqual(readdirSync(defaultRoot), []);
    }
    const skipped = exercise('pass', undefined, { required: 'Z_RESIDUE_ABSENT_PREREQUISITE' });
    assert.equal(skipped.status, 77);
    assert.match(skipped.stdout, /SKIP Z_RESIDUE_ABSENT_PREREQUISITE/);
    assert.deepEqual(readdirSync(defaultRoot), []);

    function failure(mode, status, cause, options) {
      const root = path.join(override, mode);
      const result = exercise(mode, root, options);
      const output = result.stdout + result.stderr;
      assert.equal(result.status, status, output);
      assert.match(output, cause);
      assert.match(result.stderr, status === 1 ? /Test program failed/ : /Test harness failed/);
      const retained = readdirSync(root);
      assert.equal(retained.length, 1);
      const work = path.join(root, retained[0]);
      assert(result.stderr.includes(`Test working directory retained at ${work}`));
      return work;
    }

    const failed = failure('fail', 1, /not ok 1 - payload mismatch/);
    assert.equal(readFileSync(path.join(failed, 'suite', 'child.txt'), 'utf8'), path.dirname(failed));
    assert(existsSync(path.join(failed, 'tap')));
    assert.match(readFileSync(path.join(failed, 'zprove.stdout'), 'utf8'), /not ok 1 - payload mismatch/);
    const exited = failure('exit', 1, /Non-zero exit status: 23/);
    assert.match(readFileSync(path.join(exited, 'zprove.stderr'), 'utf8'), /peer refused connection/);
    failure('bad-plan', 1, /Bad plan/);
    failure('bail', 1, /Further testing stopped.*fixture disconnected/i);
    if (process.platform !== 'win32') failure('signal', 1, /Signal: (SIG)?TERM/);
    failure('staging', 2, /ENOENT.*absent-source/, { source: path.join(scratch, 'absent-source') });
    failure('launch', 2, /spawn .*absent-interpreter.*ENOENT/, { interpreter: path.join(scratch, 'absent-interpreter') });
    const broken = path.join(scratch, 'broken.mjs');
    writeFileSync(broken, "throw new Error('broken harness dependency');");
    failure('harness', 2, /broken harness dependency/, { cli: broken });
    rmSync(scratch, { recursive: true });
  } catch (error) {
    console.error(`Artifact verification retained at ${scratch}`);
    throw error;
  }
  console.log('TAP residue placement, cleanup, and failure retention passed');
}
