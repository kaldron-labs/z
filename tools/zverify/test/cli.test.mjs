import assert from 'node:assert/strict';
import { chmodSync, readFileSync } from 'node:fs';
import { test } from 'node:test';
import { baseline, fixture, rules, skill, windows } from './fixture.mjs';

test('positional targets accept file lists and directories within the checkout', t => {
  const f = fixture(t);
  f.write('za/src/ZaFirst.cc', 'int first;\n');
  f.write('za/src/ZaSecond.cc', 'int second;\n');
  const note = f.write('docs/with spaces.md', '# Notes\n');
  f.write('docs/selected/nested.md', '# Selected directory\n');
  f.write('docs/other.md', '[Unselected](missing.md)\n');

  const args = ['za/src/ZaFirst.cc', './za/src/ZaSecond.cc', note, 'docs/selected'];
  const positional = f.check(args);
  assert.equal(positional.status, 0, positional.stderr);
  assert.deepEqual(positional.coverage.selected, [
    'docs/selected/nested.md', 'docs/with spaces.md', 'za/src/ZaFirst.cc', 'za/src/ZaSecond.cc'
  ]);
  const legacy = f.check(['--path', 'docs/selected']);
  assert.equal(legacy.status, 2);
  assert.match(legacy.stderr, /Unknown option '--path'/);
  const outside = f.check(['../outside.md']);
  assert.equal(outside.status, 2);
  assert.match(outside.stderr, /Target paths must be within the checkout/);
});

test('one report spans an ordinary document, source, skill and reference', t => {
  const f = fixture(t);
  f.write('skills/z-skills/SKILL.md', skill('z-skills', '[Audit](../audit/SKILL.md)'));
  f.write('skills/audit/SKILL.md', skill('audit', '[Ref](references/notes.md)'));
  f.write('skills/audit/references/notes.md', '# Notes\n');
  f.write('docs/current.md', '# Current\n');
  const base = baseline(f);
  f.write('za/src/ZaMixed.cc', 'int abcdefghijklmnopqrstuvwxyzabc;\n');
  f.write('docs/current.md', '[Gone](gone.md)\n');
  f.git('add', 'docs/current.md');
  f.write('skills/audit/SKILL.md', skill('wrong', [
    '[Broken](gone.md) [Ref](references/notes.md)', '', '<!-- zverify(disable: local_link_target) -->'
  ].join('\n')));
  f.write('skills/audit/references/notes.md', '[Gone](gone.md)\n');
  f.write('tools/dummy/docs/invalid.md', '[Gone](gone.md)\n');
  f.write('tools/dummy/za/src/ZaBroken.cc', '#error excluded\n');
  f.write('scripts/ignored.md', '[Gone](gone.md)\n');
  const report = f.check(['--change', base]);
  assert.equal(report.status, 1, report.stderr);
  assert.deepEqual(report.findings.map(({ rule, location }) => [rule, location.file, location.line, location.column]), [
    ['local_link_target', 'docs/current.md', 1, 1],
    ['skill_directory_name', 'skills/audit/SKILL.md', 2, 1],
    ['local_link_target', 'skills/audit/SKILL.md', 8, 1],
    ['local_link_target', 'skills/audit/references/notes.md', 1, 1],
    ['identifier_length', 'za/src/ZaMixed.cc', 1, 5]
  ]);
  assert.deepEqual(f.check(['--change', base, 'tools', 'scripts']).coverage.selected, []);
});

test('text and JSON report tool failure and a proven source violation', t => {
  const f = fixture(t);
  f.write('za/src/badName.cc', 'int value;\n');
  const report = f.check([], { ZVERIFY_CLANG: 'zverify-missing-clang' });
  assert.equal(report.status, 2);
  assert.deepEqual(rules(report), ['filename_case', 'filename_prefix']);
  assert.match(report.stderr, /zverify-missing-clang/);
  assert.match(report.stderr, /za\/src\/badName.cc:1:1: filename_case/);
  assert.equal(report.coverage.gaps.length, 1);
});

test('review suggestions alone return status zero', t => {
  const f = fixture(t);
  f.write('skills/z-skills/SKILL.md', skill('z-skills', '', 'Helps.'));
  const report = f.check();
  assert.deepEqual(rules(report), ['skill_trigger']);
  assert.equal(report.findings[0].status, 'needs_review');
  assert.equal(report.status, 0);
  assert.equal(report.stderr, '');
});

test('source directives compose and restore state across nested comments', t => {
  const f = fixture(t);
  f.write('za/src/ZaOther.cc', 'int anotherLongIdentifierNameHere;\n');
  f.write('za/src/ZaDirectives.cc', [
    '#include "ZaHeader.hh"',
    '// zverify(disable: identifier_length)',
    '// zverify(push)',
    '// zverify(push; pop)',
    'int hiddenLongIdentifierNameHere;',
    '/* zverify(enable: identifier_length line_width) */ int visibleLongIdentifierNameHere;',
    '// zverify(pop)',
    'int hiddenAgainIdentifierNameHere;',
    '// zverify(enable: identifier_length)',
    'const char *text = "/* zverify(disable: identifier_length) */";',
    'const char *raw = R"tag(/* zverify(disable: identifier_length) */)tag";',
    '// zverify(disable: identifier_length) zverify(push)',
    '// zverify(disable: identifier_length) extra prose',
    'int stillVisibleIdentifierNameHere;',
    '#define DECL(X) int X;',
    '/* zverify(push; disable: identifier_length) */ DECL(hiddenMacroIdentifierNameHere)',
    '// zverify(pop)',
    'DECL(visibleMacroIdentifierNameHere)',
    '// zverify(push; disable: identifier_length)'
  ].join('\n') + '\n');
  const guard = f.write('za/src/ZaHeader.hh', [
    '#ifndef ZaHeader_HH', '#define ZaHeader_HH', 'int headerLongIdentifierNameHereX;',
    '// zverify(disable: header_guard)', '#endif /* Wrong_HH */'
  ].join('\n') + '\n');
  const report = f.check(['--apply']);
  assert.equal(report.status, 1, report.stderr);
  assert.deepEqual(report.findings.map(f => [f.rule, f.location.file, f.location.line]), [
    ['identifier_length', 'za/src/ZaDirectives.cc', 6],
    ['identifier_length', 'za/src/ZaDirectives.cc', 14],
    ['identifier_length', 'za/src/ZaDirectives.cc', 18],
    ['identifier_length', 'za/src/ZaHeader.hh', 3],
    ['identifier_length', 'za/src/ZaOther.cc', 1]
  ]);
  assert.match(readFileSync(guard, 'utf8'), /Wrong_HH/);
});

test('suppress applies to the whole source line and preserves the surrounding state', t => {
  const f = fixture(t);
  f.write('za/src/ZaSuppress.cc', [
    'enum TaggedLongIdentifier0123456789 { A };' +
      ' // zverify(suppress: named_or_scoped_enum, identifier_length, line_width)',
    'int visibleLongIdentifierNameHere;',
    'enum Next { B };',
    '// zverify(push; disable: identifier_length)',
    'enum Nested { C }; // zverify(suppress: named_or_scoped_enum)',
    'enum After { D };',
    'int hiddenLongIdentifierNameHere;',
    '// zverify(pop)',
    'int visibleAgainIdentifierNameHere;',
    'enum Invalid { E }; // zverify(suppress: named_or_scoped_enum, unknown_check)',
    '/* zverify(suppress: named_or_scoped_enum) */ enum Before { F };',
    'enum Block { G }; /* zverify(suppress: named_or_scoped_enum) */'
  ].join('\r\n'));
  const report = f.check();
  assert.deepEqual(report.findings.map(({ rule, location }) => [rule, location.line]), [
    ['identifier_length', 2], ['named_or_scoped_enum', 3], ['named_or_scoped_enum', 6],
    ['identifier_length', 9], ['named_or_scoped_enum', 10]
  ], report.stderr);
});

test('stale edits are rejected even when external analysis finished', t => {
  if (windows) return t.skip('This fixture wraps Clang with a POSIX shell');
  const f = fixture(t);
  const path = f.write('za/src/ZaGuard.hh', '#ifndef ZaGuard_HH\n#define ZaGuard_HH\n#endif // Old_HH\n');
  const fake = f.write('clang-wrapper', [
    '#!/bin/sh', 'if [ "$1" != --version ]; then',
    '  printf "%s\\n" "// concurrent edit" >> "$ZVERIFY_TEST_FILE"', 'fi', 'exec clang++ "$@"'
  ].join('\n'));
  chmodSync(fake, 0o755);
  const report = f.check(['--apply'], { ZVERIFY_CLANG: fake, ZVERIFY_TEST_FILE: path });
  assert.equal(report.status, 2);
  assert.match(report.stderr, /Source changed since inspection/);
  assert.deepEqual(report.changed, []);
  assert.match(readFileSync(path, 'utf8'), /Old_HH/);
});
