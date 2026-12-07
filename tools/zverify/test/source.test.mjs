import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';
import { fixture, rules } from './fixture.mjs';

test('configuration-independent source findings and idempotent guard repair', t => {
  const f = fixture(t);
  const file = f.write('za/src/ZaGuard.hh',
    '\ufeff#ifndef ZaGuard_HH\r\n#define ZaGuard_HH\r\n\r\n#endif /* Wrong_HH */\r\n');
  const initial = f.check();
  assert.deepEqual(rules(initial), ['header_guard']);
  assert.equal(initial.findings[0].location.line, 4);
  assert.equal(initial.findings[0].edit.expected, 'Wrong_HH');
  const repair = f.check(['--apply']);
  assert.equal(repair.status, 0, repair.stderr);
  assert.deepEqual(repair.changed, ['za/src/ZaGuard.hh']);
  assert.equal(readFileSync(file, 'utf8'),
    '\ufeff#ifndef ZaGuard_HH\r\n#define ZaGuard_HH\r\n\r\n#endif /* ZaGuard_HH */\r\n');
  assert.deepEqual(f.check(['--apply']).changed, []);
});

test('filename scope, line width, program and C header naming', t => {
  const f = fixture(t);
  f.write('za/src/ZaLayout.cc', '\t//' + 'x'.repeat(88) + '\n\t//' + 'x'.repeat(89) + '\n');
  f.write('za/src/Other.cc', '\n');
  f.write('za/src/foo.cc', 'int main() {}\n');
  f.write('za/src/za_c.h', '#pragma once\n');
  f.write('za/src/za_c.cc', '#include "za_c.h"\n');
  f.write('za/src/za_schema.fbs', 'table Value {}\n');
  f.write('za/example/Bad.cc', '\n');
  f.write('za/src/za_generated.h', '#error excluded\n');
  const report = f.check();
  assert.equal(report.status, 1, report.stderr);
  assert.deepEqual(report.findings.map(finding => [finding.rule, finding.location.file, finding.location.line]), [
    ['filename_case', 'za/example/Bad.cc', 1],
    ['filename_prefix', 'za/src/Other.cc', 1],
    ['line_width', 'za/src/ZaLayout.cc', 2]
  ]);
});

test('filename casing follows the directory role for files with main and build entries', t => {
  const f = fixture(t);
  f.write('za/CMakeLists.txt', 'add_library(Za src/ZaWorker.cc)\n');
  f.write('za/src/ZaWorker.hh', [
    '#ifndef ZaWorker_HH', '#define ZaWorker_HH',
    'struct ZaWorker { bool main() const; };', '#endif'
  ].join('\n'));
  f.write('za/src/ZaWorker.cc', '#include "ZaWorker.hh"\nbool ZaWorker::main() const { return true; }\n');
  f.write('za/src/za_tool.cc', 'int main() { return 0; }\n');
  f.write('za/test/ZaWorkerTest.cc', 'int main() { return 0; }\n');
  f.write('za/test/za_worker_test.cc', 'int main() { return 0; }\n');
  for (const role of ['util', 'itest', 'interop', 'example', 'bench']) {
    f.write(`za/${role}/za_tool.cc`, 'int main() { return 0; }\n');
    f.write(`za/${role}/ZaTool.cc`, 'int main() { return 0; }\n');
  }
  const report = f.check();
  assert.deepEqual(report.findings.filter(finding => finding.rule === 'filename_case')
    .map(finding => finding.location.file), [
    'za/bench/ZaTool.cc', 'za/example/ZaTool.cc', 'za/interop/ZaTool.cc',
    'za/itest/ZaTool.cc', 'za/test/za_worker_test.cc', 'za/util/ZaTool.cc'
  ], report.stderr);
  assert.deepEqual(report.errors, [], report.stderr);
});

test('Zpkt backend sources are selected and checked as library code', t => {
  const f = fixture(t);
  const backends = ['Afp', 'Dpdk', 'Mlx', 'Sf', 'Xdp'];
  const sources = backends.map(name => `zpkt/${name.toLowerCase()}/Zpkt${name}.cc`);
  for (const file of sources) f.write(file, 'int value;\n');
  const xdpHeader = 'zpkt/xdp/ZpktXdpLib.hh';
  f.write(xdpHeader, '#ifndef ZpktXdpLib_HH\n#define ZpktXdpLib_HH\n#define XDP_VALUE 1\n#endif\n');
  f.write('zpkt/xdp/ZpktXdp.cc', '#include <zof/ZpktXdpLib.hh>\nint value = XDP_VALUE;\n');
  const badSource = 'zpkt/mlx/other_tool.cc';
  f.write(badSource, 'enum Named { Item };\n');
  f.write('zpkt/xdp/generated/ZpktGenerated.cc', '#error excluded\n');
  f.write('za/xdp/ZaOther.cc', '#error excluded\n');

  const report = f.check(['--module', 'zpkt']);
  assert.deepEqual(report.coverage.selected, [...sources, badSource, xdpHeader].sort(), report.stderr);
  assert.deepEqual(report.errors, [], report.stderr);
  assert.deepEqual(Object.keys(report.coverage.compilations), [...sources, badSource].sort());
  assert.ok(report.coverage.compilations['zpkt/xdp/ZpktXdp.cc'].includes.includes(xdpHeader));
  assert.deepEqual(rules(report), ['filename_case', 'filename_prefix', 'named_or_scoped_enum']);

  const explicit = f.check([badSource]);
  assert.deepEqual(explicit.coverage.selected, [badSource], explicit.stderr);
  assert.deepEqual(explicit.findings, report.findings);
  assert.deepEqual(f.check(['za/xdp']).coverage.selected, []);
});

test('line width excludes only the ZtREGEX pattern literal', t => {
  const f = fixture(t);
  const long = 'x'.repeat(110);
  f.write('za/src/ZaRegex.cc', [
    '#define ZtREGEX(pattern_, ...) 0',
    `int a = ZtREGEX("${long}");`,
    'int b = ZtREGEX(',
    `  "${long}");`,
    `int c = ZtREGEX("${long}", "${long}");`,
    `// ZtREGEX("${long}")`,
    `const char *other = "${long}";`,
    `int d = ZtREGEX(/* pattern */ "${long}");`
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(report.errors, [], report.stderr);
  assert.deepEqual(report.findings.map(({ rule, location }) => [rule, location.line]), [
    ['line_width', 5], ['line_width', 6], ['line_width', 7]
  ], report.stderr);
  assert.equal(report.findings[0].location.column, 99 + long.length + 2);
});

test('C++ source and test filenames allow trailing underscores or one lowercase suffix', t => {
  const f = fixture(t);
  const accepted = ['za/src/ZaFP_', 'za/src/ZaTrace__', 'za/src/Za_aton', 'za/test/ZaTrace_print'];
  const rejected = ['za/src/Za_Print', 'za/src/Za__print', 'za/src/Za_print2', 'za/src/Za_print_more'];
  for (const path of [...accepted, ...rejected]) {
    const guard = path.split('/').at(-1) + '_HH';
    f.write(path + '.hh', `#ifndef ${guard}\n#define ${guard}\n#endif\n`);
  }
  const report = f.check();
  assert.equal(report.status, 1, report.stderr);
  assert.deepEqual(rules(report), rejected.map(() => 'filename_case'));
  assert.deepEqual(report.findings.map(finding => finding.location.file).sort(),
    rejected.map(path => path + '.hh').sort());
});

test('Ztc filenames are exempt from the module-prefix check', t => {
  const f = fixture(t);
  f.write('zm/src/ZtcThread.cc', '\n');
  f.write('zm/src/ZtcThread_bad_name.cc', '\n');
  f.write('zm/src/ZtdThread.cc', '\n');
  f.write('zdb/test/ZtcDBTest.cc', '\n');
  const report = f.check();
  assert.equal(report.status, 1, report.stderr);
  assert.deepEqual(report.findings.map(finding => [finding.rule, finding.location.file]), [
    ['filename_case', 'zm/src/ZtcThread_bad_name.cc'],
    ['filename_prefix', 'zm/src/ZtdThread.cc']
  ]);
});

test('collision reaches its other path beyond an explicit filename', t => {
  if (process.platform === 'win32') return t.skip('Requires a case-sensitive filesystem');
  const f = fixture(t);
  f.write('za/src/ZaFile.cc', '\n');
  f.write('za/src/Zafile.cc', '\n');
  assert.deepEqual(rules(f.check(['za/src/ZaFile.cc'])), ['filename_collision']);
});
