import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { copyFileSync, existsSync, mkdirSync, mkdtempSync, readdirSync, readFileSync,
  renameSync, rmSync } from 'node:fs';
import { homedir } from 'node:os';
import { delimiter, dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';
import { atomicWrite } from './ast.mjs';

const windows = process.platform === 'win32';
const project = dirname(fileURLToPath(import.meta.url));
const root = resolve(project, '../..');
const { values } = parseArgs({ options: {
  scope: { type: 'string', default: 'local' }, prefix: { type: 'string' },
  manager: { type: 'string' }, offline: { type: 'boolean' },
  'tool-path': { type: 'string', multiple: true }
} });

function packageCommand(manager, args, options = {}) {
  const env = { ...process.env, COREPACK_ENABLE_NETWORK: '0',
    npm_config_global: 'false' };
  const config = { encoding: 'utf8', env, ...options };
  if (windows) {
    const npm = join(dirname(process.execPath), 'node_modules/npm/bin/npm-cli.js');
    if (manager === 'npm' && existsSync(npm)) return spawnSync(process.execPath, [npm, ...args], config);
    // Only fixed flags go through cmd. The installation path is the cwd.
    return spawnSync('cmd.exe', ['/d', '/c', manager, ...args], config);
  }
  return spawnSync(manager, args, config);
}

function defaultPrefix(manager, scope) {
  if (scope === 'local') return join(root, 'deps', manager, 'zverify');
  if (manager === 'pnpm') {
    const data = windows ? process.env.LOCALAPPDATA || homedir() :
      process.env.XDG_DATA_HOME || join(homedir(), '.local/share');
    return join(process.env.PNPM_HOME || join(data, 'pnpm'), 'zverify');
  }
  return join(windows ? process.env.APPDATA || homedir() : join(homedir(), '.local'), 'npm', 'zverify');
}

const shellQuote = value => "'" + value.replaceAll("'", "'\\''") + "'";
const batch = value => {
  if (/["\r\n]/.test(value)) throw new Error('Windows launcher paths cannot contain quotes or newlines');
  return value.replaceAll('%', '%%');
};

function install() {
  if (!['local', 'user', 'system'].includes(values.scope)) throw new Error('Expected --scope local, user or system');
  if (values.manager && !['pnpm', 'npm'].includes(values.manager)) throw new Error('Expected --manager pnpm or npm');
  const manager = (values.manager ? [values.manager] : ['pnpm', 'npm'])
    .find(name => packageCommand(name, ['--version']).status === 0);
  if (!manager) throw new Error('Install pnpm or npm to provision zverify');
  const prefix = resolve(values.prefix ?? defaultPrefix(manager, values.scope));
  const files = readdirSync(project).filter(file => file.endsWith('.mjs') ||
    ['package.json', 'package-lock.json', 'pnpm-lock.yaml'].includes(file)).sort();
  const hash = createHash('sha256');
  for (const file of files) hash.update(file + '\0').update(readFileSync(join(project, file)));
  const version = hash.digest('hex').slice(0, 20);
  const destination = join(prefix, manager + '-' + version);
  const manifest = JSON.parse(readFileSync(join(project, 'package.json'), 'utf8'));
  const entry = join(destination, manifest.bin.zverify);
  mkdirSync(prefix, { recursive: true });
  if (!existsSync(entry)) {
    const stage = mkdtempSync(join(prefix, '.install-'));
    try {
      for (const file of files) copyFileSync(join(project, file), join(stage, file));
      const args = manager === 'pnpm' ? ['install', '--frozen-lockfile', '--ignore-scripts'] :
        ['ci', '--ignore-scripts', '--no-fund', '--no-audit'];
      if (values.offline) args.push('--offline');
      const result = packageCommand(manager, args, { cwd: stage, stdio: ['ignore', 2, 2] });
      if (result.status !== 0) throw new Error(result.error?.message || `${manager} installation failed (${result.status})`);
      try {
        renameSync(stage, destination);
      } catch (error) {
        if (!existsSync(entry)) throw error;
      }
    } finally {
      rmSync(stage, { recursive: true, force: true });
    }
  }

  const paths = [...values['tool-path'] ?? [], join(root, 'deps', 'bin')].join(delimiter);
  const launcher = join(root, 'scripts', windows ? 'zverify.cmd' : 'zverify');
  const contents = windows ?
    `@echo off\r\nsetlocal DisableDelayedExpansion\r\nset "ZVERIFY_ROOT=${batch(root)}"\r\n` +
      `set "PATH=${batch(paths)};%PATH%"\r\n"${batch(process.execPath)}" "${batch(entry)}" %*\r\nexit /b %errorlevel%\r\n` :
    `#!/bin/sh\nexport ZVERIFY_ROOT=${shellQuote(root)}\n` +
      `export PATH=${shellQuote(paths)}:"$PATH"\nexec ${shellQuote(process.execPath)} ${shellQuote(entry)} "$@"\n`;
  mkdirSync(dirname(launcher), { recursive: true });
  atomicWrite(launcher, contents, { mode: 0o755 });
  console.log(launcher);
}

try {
  install();
} catch (error) {
  console.error(`zverify setup: ${error.message}`);
  process.exitCode = 1;
}
