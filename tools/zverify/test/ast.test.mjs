import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { existsSync, readdirSync, readFileSync, rmSync, symlinkSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';
import { pathToFileURL } from 'node:url';
import { serialize } from 'node:v8';
import { gzipSync } from 'node:zlib';
import { projectAst, readAst, writeAstGzip } from '../ast.mjs';
import { fixture, rules, windows } from './fixture.mjs';

test('writes multiple bounded gzip members and reads the complete AST', t => {
  const f = fixture(t);
  const path = join(f.root, 'ast.gz');
  const ast = { kind: 'TranslationUnitDecl', inner: [{ kind: 'VarDecl', name: 'example' }] };
  const bytes = serialize({ dependencies: [], ast });
  const chunkSize = 11;
  const members = [];
  for (let offset = 0; offset < bytes.length; offset += chunkSize) {
    members.push(gzipSync(bytes.subarray(offset, offset + chunkSize), { level: 1 }));
  }
  assert.ok(members.length > 1);
  writeAstGzip(path, bytes, chunkSize);
  assert.deepEqual(readFileSync(path), Buffer.concat(members));
  assert.deepEqual(readAst(path), ast);
});

test('projects nested AST declarations without parsing an entire subtree at once', async t => {
  const root = '/checkout';
  const unit = root + '/za/src/ZaLarge.cc';
  const external = '/sdk/include/system.hh';
  const children = Array.from({ length: 100 }, (_, offset) => ({
    kind: 'VarDecl', name: 'external' + offset, loc: { offset }
  }));
  const ast = {
    kind: 'TranslationUnitDecl',
    inner: [{
      kind: 'NamespaceDecl', name: 'nested', loc: { file: unit, offset: 0 },
      inner: [{
        kind: 'ClassTemplateDecl', loc: { file: external, offset: 0 },
        inner: children
      }, {
        kind: 'FunctionDecl', name: 'réparer', loc: { file: unit, offset: 10 },
        inner: [{}, { kind: 'ParmVarDecl', loc: { offset: 15 } }]
      }]
    }]
  };
  const bytes = Buffer.from(JSON.stringify(ast, null, 2));
  assert.ok(bytes.length > 4096);
  const parse = JSON.parse;
  const limit = t.mock.method(JSON, 'parse', text => {
    assert.ok(text.length < 4096, 'each parse contains metadata for one node');
    return parse(text);
  });
  async function* chunks() {
    for (let index = 0; index < bytes.length; index += 13)
      yield bytes.subarray(index, index + 13);
  }
  const result = await projectAst(chunks(), root, unit);
  limit.mock.restore();
  const siblings = result.inner[0].inner;
  assert.equal(siblings.length, 1);
  assert.equal(siblings[0].name, 'réparer');
  assert.deepEqual(siblings[0].inner, [{}, { kind: 'ParmVarDecl', loc: { offset: 15, file: unit } }]);
});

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
  const entry = readdirSync(cache).find(name => name.endsWith('.ast.gz'));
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

test('selected compilation database supplies per-unit context and tracks overrides', t => {
  const f = fixture(t);
  const unit = 'za/src/ZaBuild.cc';
  const other = 'za/src/ZaStandalone.cc';
  f.write(unit, '#include "config.hh"\nstatic_assert(N == VALUE);\n');
  f.write('config dir/config.hh', '#define VALUE 2\n');
  f.write(other, '#ifdef N\n#error leaked flag\n#endif\n');
  const directory = join(f.root, 'build');
  const command = { directory, file: '../' + unit,
    command: 'clang++ -I"../config dir" -DN=2 -MD -MF unused.d -c ../' + unit + ' -o unused.o' };
  const write = entries => f.write('build/compile_commands.json', JSON.stringify(entries));
  write([command]);
  const args = ['--compile-commands', 'build', unit, other];
  const recorded = f.check(args);
  assert.deepEqual(recorded.errors, []);
  assert.equal(recorded.coverage.compilations[unit].source, 'recorded');
  assert.equal(recorded.coverage.compilations[other].source, 'standalone');
  assert.equal(existsSync(join(directory, 'unused.o')), false);
  assert.equal(existsSync(join(directory, 'unused.d')), false);
  const overrides = f.check([...args, '--clang-arg=-DOVERRIDE']);
  assert.deepEqual(overrides.errors, []);
  assert.deepEqual(overrides.coverage.compilations[unit].overrides, ['-DOVERRIDE']);
  assert.equal(f.check(args).coverage.ast.hits, 2);
  const wrong = { directory, file: command.file, arguments: ['clang++', '-I../config dir', '-DN=3', '-c', command.file] };
  write([wrong]);
  assert.equal(f.check(args).status, 2);
  write([wrong, command]);
  assert.match(f.check(args).stderr, /Conflicting compilation commands/);
});
