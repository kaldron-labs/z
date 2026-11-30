import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { accessSync, constants, copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync,
  realpathSync, renameSync, rmSync } from 'node:fs';
import { homedir } from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';

const lock = fileURLToPath(new URL('../packaging/dependencies/zprove/', import.meta.url));
const windows = process.platform === 'win32';
const { values: options } = parseArgs({ options: {
  cache: { type: 'string' }, offline: { type: 'boolean' }, path: { type: 'boolean' },
  find: { type: 'boolean' }, global: { type: 'boolean' }, prefix: { type: 'string' }
} });
const cache = path.resolve(options.cache || process.env.ZPROVE_CACHE ||
  path.join(process.env.XDG_CACHE_HOME || path.join(homedir(), '.cache'), 'zof', 'zprove'));
const digest = createHash('sha256').update(readFileSync(path.join(lock, 'package-lock.json')))
  .digest('hex').slice(0, 16);
const install = path.join(cache, `${process.platform}-${process.arch}-${digest}`);
const cli = 'node_modules/zprove/bin/zprove.js';
const executable = path.join(install, cli);

function verify(program) {
  const result = spawnSync(process.execPath, [program, '--version'], { encoding: 'utf8' });
  return result.status === 0 && result.stdout?.startsWith('zprove ');
}

function npmCommand(args, stdio, env = commandEnv(stdio)) {
  const cli = path.join(path.dirname(process.execPath), 'node_modules/npm/bin/npm-cli.js');
  if (windows && existsSync(cli)) return spawnSync(process.execPath, [cli, ...args], { stdio, encoding: 'utf8', env });
  if (windows) return windowsCommand('npm', args, stdio, env);
  return spawnSync('npm', args, { stdio, encoding: 'utf8', env });
}

function windowsCommand(command, args, stdio, env = commandEnv(stdio)) {
  // Invocations through cmd use fixed options and the release URL from the lock.
  return spawnSync('cmd.exe', ['/d', '/c', command, ...args], { stdio, encoding: 'utf8', env });
}

function pnpmCommand(args, stdio) {
  if (windows) return windowsCommand('pnpm', args, stdio);
  return spawnSync('pnpm', args, { stdio, encoding: 'utf8', env: commandEnv(stdio) });
}

function commandEnv(stdio) {
  return stdio ? process.env : { ...process.env, COREPACK_ENABLE_NETWORK: '0' };
}

function globalProgram() {
  const npmRoot = npmCommand(['root', '--global']);
  if (npmRoot.status === 0 && npmRoot.stdout.trim()) {
    const program = path.join(npmRoot.stdout.trim(), 'zprove/bin/zprove.js');
    if (existsSync(program) && verify(program)) return program;
  }
  const pnpmList = pnpmCommand(['list', '--global', '--json', 'zprove']);
  if (pnpmList.status === 0 && pnpmList.stdout.trim()) {
    const projects = JSON.parse(pnpmList.stdout);
    for (const project of projects) {
      const installed = project.dependencies?.zprove?.path;
      if (!installed) continue;
      const program = path.join(installed, 'bin/zprove.js');
      if (existsSync(program) && verify(program)) return program;
    }
  }
  if (!windows) {
    for (const entry of (process.env.PATH || '').split(path.delimiter)) {
      if (!entry) continue;
      const program = path.resolve(entry, 'zprove');
      if (existsSync(program) && verify(program)) return realpathSync(program);
    }
  }
}

function installGlobal() {
  const release = JSON.parse(readFileSync(path.join(lock, 'package.json'))).dependencies.zprove;
  const stdio = ['ignore', 2, 2];
  const pnpmBin = pnpmCommand(['bin', '--global']);
  if (pnpmBin.status === 0 && pnpmBin.stdout.trim()) {
    if (pnpmCommand(['add', '--global', '--ignore-scripts', release], stdio).status !== 0) {
      throw new Error('Cannot install zprove with pnpm');
    }
    return globalProgram();
  }
  const prefix = [];
  if (!windows) {
    const npmPrefix = npmCommand(['prefix', '--global']);
    let directory = npmPrefix.status === 0 ? npmPrefix.stdout.trim() : '';
    while (directory && !existsSync(directory)) {
      directory = path.dirname(directory);
    }
    try {
      accessSync(directory, constants.W_OK);
    } catch {
      prefix.push('--prefix', path.join(homedir(), '.local'));
    }
  }
  const result = npmCommand(['install', '--global', ...prefix, '--ignore-scripts',
    '--no-audit', '--no-fund', release], stdio);
  if (result.status !== 0) throw new Error('Cannot install zprove with npm');
  return globalProgram() || userNpmProgram();
}

function prefixProgram(prefix) {
  if (!prefix) return;
  const directory = windows ? prefix : path.join(prefix, 'lib');
  const program = path.join(directory, cli);
  if (existsSync(program) && verify(program)) return program;
}

function userNpmProgram() {
  if (!windows) return prefixProgram(path.join(homedir(), '.local'));
  if (process.env.APPDATA) return prefixProgram(path.join(process.env.APPDATA, 'npm'));
}

function scopedNpmProgram() {
  if (!windows) return prefixProgram('/usr/local');
  const prefixes = [
    process.env.LOCALAPPDATA && path.join(process.env.LOCALAPPDATA, 'Programs'),
    process.env.ProgramFiles
  ];
  for (const prefix of prefixes) {
    if (!prefix) continue;
    const program = prefixProgram(path.join(prefix, 'Portable Tools/npm'));
    if (program) return program;
  }
}

function installPrefix(prefix) {
  const release = JSON.parse(readFileSync(path.join(lock, 'package.json'))).dependencies.zprove;
  const result = npmCommand(['install', '--global', '--ignore-scripts', '--no-audit', '--no-fund', release],
    ['ignore', 2, 2], { ...process.env, npm_config_prefix: prefix });
  if (result.status !== 0) throw new Error(`Cannot install zprove under ${prefix}`);
  return prefixProgram(prefix);
}

try {
  if (options.find || options.global || options.prefix) {
    const existing = process.env.ZPROVE_JS ||
      (options.find && (options.cache || process.env.ZPROVE_CACHE) &&
        existsSync(executable) && verify(executable) && executable) ||
      globalProgram() || userNpmProgram() || scopedNpmProgram();
    const program = existing || (options.prefix && installPrefix(options.prefix)) ||
      (options.global && !options.offline && installGlobal());
    if (!program || !verify(program)) throw new Error('Install zprove with npm or pnpm, or provision the locked release');
    console.log(program);
  } else if (!options.path) {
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
        if (!verify(path.join(stage, cli))) throw new Error('Cannot run the installed zprove release');
        try {
          renameSync(stage, install);
        } catch (error) {
          if (!existsSync(executable)) throw error;
        }
      } finally {
        rmSync(stage, { recursive: true, force: true });
      }
    }
    if (!verify(executable)) throw new Error(`Cannot run zprove at ${executable}`);
    console.log(executable);
  } else {
    console.log(executable);
  }
} catch (error) {
  if (!options.find) console.error(`setup-zprove: ${error.message}`);
  process.exitCode = 1;
}
