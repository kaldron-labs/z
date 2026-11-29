import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, renameSync, rmSync } from 'node:fs';
import { homedir } from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';

const lock = fileURLToPath(new URL('../packaging/dependencies/zprove/', import.meta.url));
const windows = process.platform === 'win32';
const { values: options } = parseArgs({ options: {
  cache: { type: 'string' }, offline: { type: 'boolean' }, path: { type: 'boolean' }
} });
const cache = path.resolve(options.cache || process.env.ZPROVE_CACHE ||
  path.join(process.env.XDG_CACHE_HOME || path.join(homedir(), '.cache'), 'zframework', 'zprove'));
const digest = createHash('sha256').update(readFileSync(path.join(lock, 'package-lock.json')))
  .digest('hex').slice(0, 16);
const install = path.join(cache, `${process.platform}-${process.arch}-${digest}`);
const cli = 'node_modules/zprove/bin/zprove.js';
const executable = path.join(install, cli);

function verify(program) {
  const result = spawnSync(process.execPath, [program, '--version'], { encoding: 'utf8' });
  if (result.status !== 0 || !result.stdout?.startsWith('zprove ')) {
    throw new Error(`Cannot run zprove at ${program}: ${result.stderr || result.error || result.status}`);
  }
}

try {
  if (!options.path) {
    const [major, minor] = process.versions.node.split('.').map(Number);
    if (major < 22 || (major === 22 && minor < 12)) throw new Error('zprove needs Node.js 22.12 or later');
    if (!existsSync(executable)) {
      mkdirSync(cache, { recursive: true });
      const stage = mkdtempSync(path.join(cache, 'install-'));
      try {
        for (const file of ['package.json', 'package-lock.json']) {
          copyFileSync(path.join(lock, file), path.join(stage, file));
        }
        const npm = windows ? process.execPath : 'npm';
        const args = windows ? [path.join(path.dirname(npm), 'node_modules/npm/bin/npm-cli.js')] : [];
        args.push('ci', '--ignore-scripts', '--no-audit', '--no-fund', '--cache', path.join(cache, 'npm'));
        if (options.offline) args.push('--offline');
        const result = spawnSync(npm, args, { cwd: stage, stdio: ['ignore', 2, 2] });
        if (result.status !== 0) throw new Error(`Cannot install zprove: ${result.error || result.status}`);
        verify(path.join(stage, cli));
        try {
          renameSync(stage, install);
        } catch (error) {
          if (!existsSync(executable)) throw error;
        }
      } finally {
        rmSync(stage, { recursive: true, force: true });
      }
    }
    verify(executable);
  }
  console.log(executable);
} catch (error) {
  console.error(`setup-zprove: ${error.message}`);
  process.exitCode = 1;
}
