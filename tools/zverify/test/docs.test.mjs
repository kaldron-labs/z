import assert from 'node:assert/strict';
import { existsSync, renameSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';
import { baseline, fixture, rules } from './fixture.mjs';

test('Markdown resolves reference links, images, GFM slugs and authored HTML', t => {
  const f = fixture(t);
  f.write('docs/ref.md', [
    '# Source', '[valid][id] ![image](img%20space.png)', '[duplicate](target.md#repeat-1)',
    '<a href="target.md#manual">HTML</a>', '`[ignored](missing.md)`',
    '~~~md', '[ignored](missing.md)', '~~~', '', '[id]: target.md#heading'
  ].join('\n'));
  f.write('docs/img space.png', '');
  f.write('docs/target.md', '# Heading\n\n## Repeat\n\n## Repeat\n\n<a id="manual"></a>\n');
  const args = ['docs/ref.md'];
  const result = f.check(args, { ZVERIFY_CLANG: 'unavailable-clang' });
  assert.equal(result.status, 0, result.stderr);
  assert.ok(!existsSync(join(f.root, '.zverify')));
  f.write('docs/target.md', '# New heading\n\n## Repeat\n\n## Repeat\n\n<a id="manual"></a>\n');
  const broken = f.check(args);
  assert.deepEqual(rules(broken), ['local_link_anchor']);
  assert.deepEqual(broken.findings[0].location, { file: 'docs/ref.md', line: 2, column: 1 });
  assert.equal(broken.status, 1);
  f.write('docs/target.md', '# Heading\n\n## Repeat\n\n## Repeat\n\n<a id="manual"></a>\n');
  assert.equal(f.check(args).status, 0);
});

test('renames and heading edits check unchanged incoming links', t => {
  const f = fixture(t);
  f.write('docs/ref.md', '[Overview](target.md#overview)\n');
  const target = f.write('docs/target.md', '# Overview\n');
  const base = baseline(f);
  f.write('docs/target.md', '# New title\n');
  assert.deepEqual(rules(f.check(['--change', base])), ['local_link_anchor']);
  f.write('docs/target.md', '# Overview\n');
  renameSync(target, join(f.root, 'docs/new.md'));
  for (const staged of [false, true]) {
    if (staged) f.git('add', '-A');
    const renamed = f.check(['--change', base, 'docs/new.md']);
    assert.deepEqual(renamed.coverage.removed, ['docs/target.md']);
    assert.deepEqual(rules(renamed), ['local_link_target']);
    assert.equal(renamed.findings[0].location.file, 'docs/ref.md');
  }
  f.write('docs/ref.md', '[Overview](new.md#overview)\n');
  assert.equal(f.check(['--change', base]).status, 0);
});

test('change audit reports newly broken anchors in unchanged referrers', t => {
  const f = fixture(t);
  f.write('docs/ref.md', '[existing](target.md#already-missing)\n[new](target.md#overview)\n');
  f.write('docs/target.md', '# Overview\n');
  const base = baseline(f);
  f.write('docs/target.md', '# New title\n');
  const report = f.check(['--change', base]);
  assert.deepEqual(rules(report), ['local_link_anchor']);
  assert.equal(report.findings[0].location.line, 2);
  assert.deepEqual(rules(f.check(['docs/ref.md'])), ['local_link_anchor', 'local_link_anchor']);
});

test('directives have file-local scope and code examples are inert', t => {
  const f = fixture(t);
  f.write('docs/a.md', [
    '<!-- @z{push; disable: local_link_target} -->', '', '[hidden](missing.md)', '',
    '<!-- @z{pop} -->', '', '[visible](missing.md)', '',
    '`<!-- @z{disable: local_link_target} -->`', '',
    '~~~md', '<!-- @z{disable: local_link_target} -->', '~~~', '',
    '[visible](missing.md)', '', '[hidden](missing.md) <!-- @z{suppress: local_link_target} -->',
    '', '[visible](missing.md)', '', '<!-- @z{disable: local_link_target} -->', ''
  ].join('\n'));
  f.write('docs/b.md', '[visible](missing.md)\n');
  assert.deepEqual(f.check().findings.map(f => [f.location.file, f.location.line]),
    [['docs/a.md', 7], ['docs/a.md', 15], ['docs/a.md', 19], ['docs/b.md', 1]]);
});

test('archive phase needs a valid name and index navigation', t => {
  const f = fixture(t);
  f.write('arc/index.md', '[Example](example/index.md)\n');
  f.write('arc/example/index.md', '# Example\n');
  f.write('arc/example/invalid/plan.md', '# Plan\n');
  const result = f.check(['arc/example/invalid']);
  assert.deepEqual(rules(result), ['archive_index_entry', 'archive_index_file', 'archive_phase_name']);
  renameSync(join(f.root, 'arc/example/invalid'), join(f.root, 'arc/example/000_work'));
  f.write('arc/example/index.md', '[Phase](000_work/index.md)\n');
  f.write('arc/example/000_work/index.md', '[Plan](plan.md)\n');
  assert.equal(f.check(['arc']).status, 0);
});

test('archive placement and document roles follow the maintained entry points', t => {
  const f = fixture(t);
  f.write('arc/index.md', '[Project](project/index.md)\n');
  f.write('arc/project/index.md', '[First phase](000_work/index.md)\n');
  f.write('arc/project/000_work/index.md', '# First phase\n');
  f.write('arc/project/plan.md', '# Plan\n');
  f.write('docs/readme.md', '# Human guide\n');
  f.write('docs/EGM.md', '# Contract\n\n## System Overview\n\n## Global Invariants\n');
  assert.deepEqual(rules(f.check()), ['archive_placement', 'document_role']);
  renameSync(join(f.root, 'docs/readme.md'), join(f.root, 'docs/guide.md'));
  renameSync(join(f.root, 'docs/guide.md'), join(f.root, 'docs/README.md'));
  renameSync(join(f.root, 'arc/project/plan.md'), join(f.root, 'arc/project/000_work/plan.md'));
  f.write('arc/project/000_work/index.md', '[Plan](plan.md)\n');
  assert.equal(f.check().status, 0);
});
