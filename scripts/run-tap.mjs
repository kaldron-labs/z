import { spawnSync } from 'node:child_process';
import { copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, realpathSync, rmSync } from 'node:fs';
import path from 'node:path';

function runTest() {
  const [zprove, defaultRoot, executable, directory, ...files] = process.argv.slice(2);
  for (const name of (process.env.Z_TAP_REQUIRED_ENV ?? '').split(',').filter(Boolean)) {
    if (process.env[name]) continue;
    console.log(`1..0 # SKIP ${name} is required`);
    return 77;
  }
  if (files.at(-1) === '') files.pop();
  if (files.length % 2) throw new Error('Test fixture arguments must be source and destination pairs');
  const requestedRoot = process.env.Z_LOGDIR || defaultRoot;
  mkdirSync(requestedRoot, { recursive: true });
  const root = realpathSync(requestedRoot);
  const work = mkdtempSync(path.join(root, 'work-'));
  try {
    for (let i = 0; i < files.length; i += 2) {
      const destination = path.join(work, files[i + 1]);
      mkdirSync(path.dirname(destination), { recursive: true });
      copyFileSync(files[i], destination);
    }
    const cwd = path.join(work, directory);
    mkdirSync(cwd, { recursive: true });
    const program = process.env.Z_TAP_STAGED_PROGRAM
      ? realpathSync(path.join(cwd, process.env.Z_TAP_STAGED_PROGRAM))
      : realpathSync(executable);
    const archive = path.join(work, 'tap');
    mkdirSync(archive);
    const env = { ...process.env, Z_LOGDIR: root, TMPDIR: work };
    const bins = path.resolve(path.dirname(realpathSync(zprove)), '../../.bin');
    if (existsSync(bins)) env.PATH = [bins, process.env.PATH].filter(Boolean).join(path.delimiter);
    delete env.HARNESS_OPTIONS;
    delete env.HARNESS_IGNORE_EXIT;
    delete env.HARNESS_RULESFILE;
    if (process.platform === 'win32') {
      env.TMP = work;
      env.TEMP = work;
    }
    const interpreter = process.env.Z_TAP_INTERPRETER;
    const command = interpreter ? JSON.stringify(interpreter) : '';
    const result = spawnSync(process.execPath, [
      zprove, '--norc', '--archive', archive, '--exec', command, '--', program
    ], { cwd, env, stdio: 'inherit' });
    if (result.error) throw result.error;
    if (result.status !== 0) throw new Error(`zprove exited with ${result.status ?? result.signal}`);
    const tap = readFileSync(path.join(archive, program.slice(path.parse(program).root.length)), 'utf8');
    rmSync(work, { recursive: true });
    return /^1\.\.0(?:[ \t]+#.*)?\r?$/m.test(tap) ? 77 : 0;
  } catch (error) {
    console.error(`Test working directory retained at ${work}`);
    throw error;
  }
}

try {
  process.exitCode = runTest();
} catch (error) {
  console.error(error.message);
  process.exitCode = 1;
}
