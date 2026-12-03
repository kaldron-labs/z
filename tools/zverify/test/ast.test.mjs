import assert from 'node:assert/strict';
import { readdirSync, rmSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';
import { fixture, rules } from './fixture.mjs';

test('cache tracks sources, transitive dependencies and the explicit analysis context', t => {
  const f = fixture(t);
  f.write('za/src/ZaFirst.cc', '#include <zof/ZaOuter.hh>\nint n = NUMBER;\n');
  f.write('za/src/ZaSecond.cc', 'int n = 0;\n');
  f.write('za/src/ZaOuter.hh', '#include <zof/ZaMacro.hh>\n');
  f.write('zb/src/ZaMacro.hh', '#define NUMBER 7\n');
  const args = ['--path', 'za/src/ZaFirst.cc', '--path', 'za/src/ZaSecond.cc'];
  const cold = f.check(args);
  assert.equal(cold.status, 0, cold.stderr);
  assert.deepEqual(cold.coverage.ast, { hits: 0, misses: 2 });
  assert.deepEqual(f.check(args, { Z_BUILD_DIR: 'unrelated build', CXX: 'false', CXXFLAGS: '-DNUMBER=0' })
    .coverage.ast, { hits: 2, misses: 0 });
  f.write('zb/src/ZaMacro.hh', '#define NUMBER 123\n');
  assert.deepEqual(f.check(args).coverage.ast, { hits: 1, misses: 1 });
  const cache = join(f.root, '.zverify/ast');
  const entry = readdirSync(cache).find(name => name.endsWith('.json.gz'));
  rmSync(join(cache, entry));
  assert.deepEqual(f.check(args).coverage.ast, { hits: 1, misses: 1 });
  assert.deepEqual(f.check([...args, '--clang-arg=-DANALYSIS=1']).coverage.ast, { hits: 0, misses: 2 });
  f.write('zb/src/ZaMacro.hh', '#define NUMBER invalid\n');
  const failed = f.check(args);
  assert.equal(failed.status, 2);
  assert.match(failed.stderr, /invalid/);
  assert.match(failed.errors[0].log, /\.zverify\/ast\/.+\.log$/);
  assert.equal(failed.coverage.gaps[0].file, 'za/src/ZaFirst.cc');
  assert.deepEqual(f.check(args).coverage.ast, { hits: 1, misses: 1 });
  f.write('zb/src/ZaMacro.hh', '#define NUMBER 4567\n');
  const recovered = f.check(args);
  assert.deepEqual(rules(recovered), []);
  assert.equal(recovered.status, 0, recovered.stderr);
  assert.deepEqual(recovered.coverage.ast, { hits: 1, misses: 1 });
});
