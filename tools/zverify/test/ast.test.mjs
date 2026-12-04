import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { existsSync, readdirSync, rmSync, symlinkSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';
import { pathToFileURL } from 'node:url';
import { fixture, rules, windows } from './fixture.mjs';

test('cache tracks sources, transitive dependencies and the explicit analysis context', t => {
  const f = fixture(t);
  f.write('za/src/ZaFirst.cc', '#include <zof/ZaOuter.hh>\nint n = NUMBER;\n');
  f.write('za/src/ZaSecond.cc', 'int n = 0;\n');
  f.write('za/src/ZaOuter.hh', '#ifndef ZaOuter_HH\n#define ZaOuter_HH\n#include <zof/ZbMacro.hh>\n#endif\n');
  const macro = value => f.write('zb/src/ZbMacro.hh', `#ifndef ZbMacro_HH\n#define ZbMacro_HH\n#define NUMBER ${value}\n#endif\n`);
  macro(7);
  const args = ['za/src/ZaFirst.cc', 'za/src/ZaSecond.cc'];
  const cold = f.check(args);
  assert.equal(cold.status, 0, cold.stderr);
  assert.deepEqual(cold.coverage.ast, { hits: 0, misses: 2 });
  assert.deepEqual(cold.coverage.dependencies, ['za/src/ZaOuter.hh', 'zb/src/ZbMacro.hh']);
  const preload = f.write('observe.mjs', `
import { syncBuiltinESMExports } from 'node:module';
import { isMainThread } from 'node:worker_threads';
import zlib from 'node:zlib';
if (isMainThread) {
  zlib.gunzipSync = () => { throw new Error('The parent must use the cached AST preparation data'); };
  syncBuiltinESMExports();
}
`);
  const warm = f.check(args, { Z_BUILD_DIR: 'unrelated build', CXX: 'false', CXXFLAGS: '-DNUMBER=0',
    NODE_OPTIONS: `--import=${pathToFileURL(preload).href}` });
  assert.equal(warm.status, 0, warm.stderr);
  assert.deepEqual(warm.coverage.ast, { hits: 2, misses: 0 });
  macro(123);
  assert.deepEqual(f.check(args).coverage.ast, { hits: 1, misses: 1 });
  const cache = join(f.root, '.zverify/ast');
  const entry = readdirSync(cache).find(name => name.endsWith('.json.gz'));
  rmSync(join(cache, entry));
  assert.deepEqual(f.check(args).coverage.ast, { hits: 1, misses: 1 });
  assert.deepEqual(f.check([...args, '--clang-arg=-DANALYSIS=1']).coverage.ast, { hits: 0, misses: 2 });
  macro('invalid');
  const failed = f.check(args);
  assert.equal(failed.status, 2);
  assert.match(failed.stderr, /invalid/);
  assert.match(failed.errors[0].log, /\.zverify\/ast\/.+\.log$/);
  assert.equal(failed.coverage.gaps[0].file, 'za/src/ZaFirst.cc');
  assert.deepEqual(f.check(args).coverage.ast, { hits: 1, misses: 1 });
  macro(4567);
  const recovered = f.check(args);
  assert.deepEqual(rules(recovered), []);
  assert.equal(recovered.status, 0, recovered.stderr);
  assert.deepEqual(recovered.coverage.ast, { hits: 1, misses: 1 });
});

test('incremental tag updates reflect additions and deletions', t => {
  const f = fixture(t);
  const first = f.write('za/src/ZaFirst.cc', 'int firstValue;\n');
  const kept = 'za/src/ZaKept.cc';
  f.write(kept, 'int keptValue;\n');
  assert.equal(f.check([kept]).status, 0);
  rmSync(first);
  f.write('za/src/ZaAdded.cc', 'int addedValue;\n');
  const updated = f.check([kept]);
  assert.equal(updated.status, 0, updated.stderr);
  assert.deepEqual(updated.coverage.ast, { hits: 1, misses: 0 });
  const tags = spawnSync('global', ['-P'], { cwd: f.root, encoding: 'utf8' });
  assert.equal(tags.status, 0, tags.stderr);
  assert.deepEqual(tags.stdout.trim().split(/\r?\n/).sort(), ['za/src/ZaAdded.cc', kept]);
});

test('clean removes previous logs and keeps cached ASTs', t => {
  const f = fixture(t);
  assert.deepEqual(f.check(['--clean']).removedLogs, []);
  assert.ok(!existsSync(join(f.root, '.zverify')));

  const source = 'za/src/ZaValid.cc';
  const invalid = 'za/src/ZaInvalid.cc';
  f.write(source, 'int value;\n');
  f.write(invalid, '#error Expected parse failure\n');
  assert.equal(f.check([source]).status, 0);
  const failed = f.check([invalid]);
  assert.equal(failed.status, 2);
  const diagnostic = failed.errors[0].log;
  const nested = '.zverify/reports/previous.log';
  f.write(nested, 'Previous report');
  const outside = f.write('reports/keep.log', 'Outside the verifier directory');
  if (!windows) symlinkSync(join(f.root, 'reports'), join(f.root, '.zverify/external'));

  const invalidCleanup = f.check(['--clean', source]);
  assert.equal(invalidCleanup.status, 2);
  assert.ok(existsSync(join(f.root, diagnostic)));
  const cleaned = f.check(['--clean'], { ZVERIFY_CLANG: 'zverify-missing-clang' });
  assert.equal(cleaned.status, 0, cleaned.stderr);
  assert.deepEqual(cleaned.removedLogs, [diagnostic, nested]);
  assert.ok(!existsSync(join(f.root, diagnostic)));
  assert.ok(!existsSync(join(f.root, nested)));
  assert.ok(existsSync(outside));
  assert.deepEqual(f.check([source]).coverage.ast, { hits: 1, misses: 0 });
  assert.deepEqual(f.check(['--clean']).removedLogs, []);
});
