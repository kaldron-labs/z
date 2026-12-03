import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

export const project = fileURLToPath(new URL('..', import.meta.url));
export const repository = fileURLToPath(new URL('../../..', import.meta.url));
export const windows = process.platform === 'win32';

export function fixture(t) {
  const root = mkdtempSync(join(tmpdir(), 'zverify checkout '));
  t.after(() => rmSync(root, { recursive: true, force: true }));
  return {
    root,
    write(file, text) {
      const path = join(root, file);
      mkdirSync(dirname(path), { recursive: true });
      writeFileSync(path, text);
      return path;
    },
    git(...args) {
      const result = spawnSync('git', args, { cwd: root, encoding: 'utf8' });
      assert.equal(result.status, 0, result.stderr || result.error?.message);
      return result.stdout.trim();
    },
    check(args = [], env = {}) {
      return verify(process.execPath, [join(project, 'cli.mjs'), 'check', '--root', root, ...args],
        { env });
    }
  };
}

export function verify(program, args, options = {}) {
  const result = spawnSync(program, [...args, '--json'], {
    ...options, env: { ...process.env, ...options.env }, encoding: 'utf8', maxBuffer: 16 * 1024 * 1024
  });
  assert.ok(result.stdout, result.stderr || result.error?.message || String(result.status));
  const report = JSON.parse(result.stdout);
  assert.equal(report.status, result.status, result.stderr);
  if (result.status) assert.ok(result.stderr);
  return { ...report, stderr: result.stderr };
}

export const rules = report => report.findings.map(finding => finding.rule);
export const skill = (name, body = '', description = 'Check project files when reviewing a change.') =>
  `---\nname: ${name}\ndescription: ${description}\n---\n\n# ${name}\n\n${body}\n`;

export function baseline(fixture) {
  fixture.git('init', '-q');
  fixture.git('add', '.');
  fixture.git('-c', 'user.name=Verifier Test', '-c', 'user.email=verify@example.invalid', 'commit', '-qm', 'baseline');
  return fixture.git('rev-parse', 'HEAD');
}
