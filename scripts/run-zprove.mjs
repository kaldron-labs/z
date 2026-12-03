import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { copyFileSync, createReadStream, createWriteStream, existsSync, mkdirSync, mkdtempSync, readFileSync, realpathSync, rmSync } from 'node:fs';
import path from 'node:path';
import { createInterface } from 'node:readline';
import { pipeline } from 'node:stream/promises';

async function runZprove(cli, args, cwd, env, work) {
  const child = spawn(process.execPath, [cli, ...args], { cwd, env, stdio: ['inherit', 'pipe', 'pipe'] });
  child.stdout.pipe(process.stdout, { end: false });
  child.stderr.pipe(process.stderr, { end: false });
  try {
    const [status] = await Promise.all([
      once(child, 'close'),
      pipeline(child.stdout, createWriteStream(path.join(work, 'zprove.stdout'))),
      pipeline(child.stderr, createWriteStream(path.join(work, 'zprove.stderr'))),
    ]);
    return status;
  } catch (error) {
    child.kill();
    throw error;
  }
}

// zprove exits 1 for both a failed test and its own errors. Only attribute a
// failure to the program when the harness actually reported a test verdict.
async function reportedTestFailure(work, archive) {
  const complete = existsSync(path.join(archive, 'meta.yml'));
  const lines = createInterface({ input: createReadStream(path.join(work, 'zprove.stdout')), crlfDelay: Infinity });
  let summary = false;
  for await (const line of lines) {
    if (!complete && line.startsWith('Bailout called.  Further testing stopped:')) return true;
    if (line === 'Test Summary Report') summary = true;
    if (complete && summary && /^  (?:Failed tests?|Parse errors|Non-zero (?:exit|wait) status|Signal):/.test(line)) return true;
  }
  return false;
}

async function runTest() {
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
    const cli = realpathSync(zprove);
    const bins = path.resolve(path.dirname(cli), '../../.bin');
    if (existsSync(bins)) env.PATH = [bins, process.env.PATH].filter(Boolean).join(path.delimiter);
    delete env.HARNESS_OPTIONS;
    delete env.HARNESS_IGNORE_EXIT;
    delete env.HARNESS_RULESFILE;
    if (Number(env.HARNESS_VERBOSE) < 0) delete env.HARNESS_VERBOSE;
    if (process.platform === 'win32') {
      env.TMP = work;
      env.TEMP = work;
    }
    const interpreter = process.env.Z_TAP_INTERPRETER;
    const command = interpreter ? JSON.stringify(interpreter) : '';
    const [status, signal] = await runZprove(cli, [
      '--norc', '--nocolor', '--failures', '--comments', '--parse',
      '--archive', archive, '--exec', command, '--', program
    ], cwd, env, work);
    if (status === 1 && await reportedTestFailure(work, archive)) {
      console.error(`Test program failed: ${program}\nTest working directory retained at ${work}`);
      return 1;
    }
    if (status !== 0) {
      const cause = signal ? `received ${signal}` : `exited with ${status}`;
      throw new Error(`zprove ${cause} without a recognized test failure for ${program}`);
    }
    const tap = readFileSync(path.join(archive, program.slice(path.parse(program).root.length)), 'utf8');
    rmSync(work, { recursive: true });
    return /^1\.\.0+[ \t]*(?:#[ \t]*skip\b.*)?\r?$/im.test(tap) ? 77 : 0;
  } catch (error) {
    console.error(`Test working directory retained at ${work}`);
    throw error;
  }
}

try {
  process.exitCode = await runTest();
} catch (error) {
  console.error(`Test harness failed: ${error.message}`);
  process.exitCode = 2;
}
