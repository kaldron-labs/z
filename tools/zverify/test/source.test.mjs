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
