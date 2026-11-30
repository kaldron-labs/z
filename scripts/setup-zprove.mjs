import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync,
  realpathSync, renameSync, rmSync, writeFileSync } from 'node:fs';
import { homedir } from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';

const lock = fileURLToPath(new URL('../packaging/dependencies/zprove/', import.meta.url));
const windows = process.platform === 'win32';
const projectPrefix = fileURLToPath(new URL('../deps/', import.meta.url));
const { values: options } = parseArgs({ options: {
  cache: { type: 'string' }, offline: { type: 'boolean' }, path: { type: 'boolean' },
  find: { type: 'boolean' }, scope: { type: 'string' }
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

function commandOptions({ env, ...options } = {}) {
  return { encoding: 'utf8', ...options, env: { ...(env || process.env), COREPACK_ENABLE_NETWORK: '0' } };
}

function packageCommand(manager, args, options) {
  const opts = commandOptions(options);
  if (windows) {
    const npmCli = path.join(path.dirname(process.execPath), 'node_modules/npm/bin/npm-cli.js');
    if (manager === 'npm' && existsSync(npmCli)) {
      return spawnSync(process.execPath, [npmCli, ...args], opts);
    }
    // Keep user-supplied paths in cwd or env, outside the command interpreter.
    return spawnSync('cmd.exe', ['/d', '/c', manager, ...args], opts);
  }
  return spawnSync(manager, args, opts);
}

function findInPnpm(env) {
  const result = packageCommand('pnpm', ['list', '--global', '--json', 'zprove'], { env });
  if (result.status !== 0 || !result.stdout.trim()) return;
  for (const project of JSON.parse(result.stdout)) {
    const installed = project.dependencies?.zprove?.path;
    if (!installed) continue;
    const program = path.join(installed, 'bin/zprove.js');
    if (existsSync(program) && verify(program)) return program;
  }
}

function findInNpm(env) {
  const result = packageCommand('npm', ['root', '--global'], { env });
  if (result.status !== 0 || !result.stdout.trim()) return;
  const program = path.join(result.stdout.trim(), 'zprove/bin/zprove.js');
  if (existsSync(program) && verify(program)) return program;
}

function defaultPnpmHome() {
  return windows ? path.join(process.env.LOCALAPPDATA || homedir(), 'pnpm') :
    path.join(process.env.XDG_DATA_HOME || path.join(homedir(), '.local/share'), 'pnpm');
}

function isUserPath(directory) {
  const relative = path.relative(homedir(), directory);
  return relative !== '..' && !relative.startsWith('..' + path.sep) && !path.isAbsolute(relative);
}

function pnpmUserEnvironment() {
  const configuredHome = process.env.PNPM_HOME;
  const home = configuredHome && isUserPath(configuredHome) ? configuredHome : defaultPnpmHome();
  return { ...process.env, PNPM_HOME: home, PATH: [home, path.join(home, 'bin'), process.env.PATH].join(path.delimiter) };
}

function npmUserPrefix() {
  return windows ? path.join(process.env.APPDATA || homedir(), 'npm') : path.join(homedir(), '.local');
}

function npmUserEnvironment() {
  const result = packageCommand('npm', ['prefix', '--global']);
  const configuredPrefix = result.status === 0 && result.stdout.trim();
  const env = Object.fromEntries(Object.entries(process.env).filter(([key]) =>
    key.toLowerCase() !== 'npm_config_prefix'));
  env.npm_config_prefix = configuredPrefix && isUserPath(configuredPrefix) ? configuredPrefix : npmUserPrefix();
  return env;
}

function installedProgram() {
  return findInPnpm() || findInNpm() || findInPnpm(pnpmUserEnvironment()) ||
    prefixProgram(npmUserPrefix()) || scopedNpmProgram() ||
    localProgram('pnpm') || localProgram('npm') || process.env.PATH?.split(path.delimiter).map(directory => {
      const program = path.resolve(directory, 'zprove');
      return directory && existsSync(program) && verify(program) && realpathSync(program);
    }).find(Boolean);
}

function localProgram(manager) {
  const program = path.join(projectPrefix, manager, cli);
  if (existsSync(program) && verify(program)) return program;
}

function installPackage(scope) {
  const manifest = JSON.parse(readFileSync(path.join(lock, 'package.json')));
  const release = manifest.dependencies.zprove;
  const stdio = ['ignore', 2, 2];
  const manager = ['pnpm', 'npm'].find(name => packageCommand(name, ['--version']).status === 0);
  if (!manager) throw new Error('Install pnpm or npm to provision zprove.');
  if (scope === 'local') {
    const cwd = path.join(projectPrefix, manager);
    mkdirSync(cwd, { recursive: true });
    const packageFile = path.join(cwd, 'package.json');
    if (!existsSync(packageFile)) {
      writeFileSync(packageFile, JSON.stringify({ name: manifest.name, private: true }) + '\n');
    }
    const args = manager === 'pnpm' ? ['add', '--ignore-scripts', release] :
      ['install', '--global=false', '--ignore-scripts', '--no-audit', '--no-fund', release];
    if (packageCommand(manager, args, { cwd, stdio }).status !== 0) {
      throw new Error(`Cannot install zprove in ${cwd} with ${manager}`);
    }
    return localProgram(manager);
  }
  if (manager === 'pnpm') {
    const env = pnpmUserEnvironment();
    mkdirSync(env.PNPM_HOME, { recursive: true });
    if (packageCommand(manager, ['add', '--global', '--ignore-scripts', release], { env, stdio }).status !== 0) {
      throw new Error('Cannot install zprove with pnpm');
    }
    return findInPnpm(env);
  }
  const env = npmUserEnvironment();
  if (packageCommand(manager, ['install', '--global', '--ignore-scripts', '--no-audit', '--no-fund', release],
    { env, stdio }).status !== 0) throw new Error('Cannot install zprove with npm');
  return prefixProgram(env.npm_config_prefix);
}

function prefixProgram(prefix) {
  if (!prefix) return;
  const directory = windows ? prefix : path.join(prefix, 'lib');
  const program = path.join(directory, cli);
  if (existsSync(program) && verify(program)) return program;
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

try {
  if (options.scope && !['local', 'user', 'system'].includes(options.scope)) {
    throw new Error('Scope must be system, user, or local');
  }
  if (options.find || options.scope) {
    const program = process.env.ZPROVE_JS ||
      ((options.cache || process.env.ZPROVE_CACHE) && existsSync(executable) && verify(executable) && executable) ||
      installedProgram() || (options.scope && !options.offline && installPackage(options.scope));
    if (!program || !verify(program)) throw new Error('Install zprove with pnpm or npm, or provision the locked release');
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
