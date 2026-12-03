import assert from 'node:assert/strict';
import { test } from 'node:test';
import { fixture, rules, skill } from './fixture.mjs';

test('entry points, YAML, directory names, and discovery through cyclic routes', t => {
  const f = fixture(t);
  f.write('skills/z-skills/SKILL.md', skill('z-skills', '[Route](../audit/SKILL.md)'));
  f.write('skills/audit/SKILL.md', skill('wrong', '[Cycle](../z-skills/SKILL.md)'));
  f.write('skills/audit/references/rules.md', '# Rules\n');
  f.write('skills/other/SKILL.md', '---\nname: [unterminated\n---\n# Other\n');
  f.write('skills/empty/references/rules.md', '# Rules\n');
  f.write('skills/README.md', '[Other](other/SKILL.md)\n');
  const broken = f.check(['--path', 'skills']);
  assert.deepEqual(new Set(rules(broken)), new Set([
    'skill_directory_name', 'reference_reachability', 'skill_entry_file', 'skill_frontmatter', 'workflow_reachability'
  ]));
  f.write('skills/z-skills/SKILL.md', skill('z-skills',
    '[Route](../audit/SKILL.md) [Other](../other/SKILL.md) [Empty](../empty/SKILL.md)'));
  f.write('skills/audit/SKILL.md', skill('audit',
    '[Cycle](../z-skills/SKILL.md) [Rules](references/rules.md)'));
  f.write('skills/other/SKILL.md', skill('other'));
  f.write('skills/empty/SKILL.md', skill('empty', '[Rules](references/rules.md)'));
  assert.equal(f.check(['--path', 'skills']).status, 0);
});

test('incoming route can change independently of selected workflow', t => {
  const f = fixture(t);
  f.write('skills/z-skills/SKILL.md', skill('z-skills', '[Route](../bridge/SKILL.md)'));
  f.write('skills/bridge/SKILL.md', skill('bridge', '[Audit](../audit/SKILL.md)'));
  f.write('skills/audit/SKILL.md', skill('audit'));
  const args = ['--path', 'skills/audit/SKILL.md'];
  assert.equal(f.check(args).status, 0);
  f.write('skills/bridge/SKILL.md', skill('bridge'));
  assert.deepEqual(rules(f.check(args)), ['workflow_reachability']);
  f.write('skills/bridge/SKILL.md', skill('bridge', '[Audit](../audit/SKILL.md)'));
  assert.equal(f.check(args).status, 0);
});

test('HTML directives share one state across skill and documentation checks', t => {
  const f = fixture(t);
  f.write('skills/z-skills/SKILL.md', skill('z-skills', '[Audit](../audit/SKILL.md)'));
  const writeEntry = (command = '') => f.write('skills/audit/SKILL.md', skill('audit', [
    '<!-- zverify(disable: local_link_target progressive_disclosure) -->', '',
    '[Hidden](absent.md) [Reference](references/ref.md)', '',
    command, '',
    '<!-- zverify(enable: local_link_target) extra prose -->', '',
    '[Still hidden](absent.md)', '',
    ...Array(500).fill('Workflow detail.')
  ].join('\n')));
  writeEntry();
  f.write('skills/audit/references/ref.md', '[Visible](absent.md)\n');
  assert.deepEqual(rules(f.check(['--path', 'skills'])), ['local_link_target']);
  writeEntry('<!-- zverify(enable: progressive_disclosure) -->');
  assert.deepEqual(rules(f.check(['--path', 'skills'])), ['progressive_disclosure', 'local_link_target']);
});
