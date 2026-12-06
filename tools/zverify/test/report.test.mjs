import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';
import { pathToFileURL } from 'node:url';
import { parseOptions } from 'zprove/src/cli.js';
import { TapParser } from 'zprove/src/tap-parser.js';
import { cppChecks, documentationChecks, skillChecks } from '../directives.mjs';
import { VerificationDisplay } from '../report.mjs';
import { fixture, project, skill } from './fixture.mjs';

function invoke(root, args, env = {}, node = []) {
  const result = spawnSync(process.execPath,
    [...node, join(project, 'cli.mjs'), '--norc', '--root', root, ...args],
    { encoding: 'utf8', env: { ...process.env, HARNESS_ACTIVE: '', HARNESS_OPTIONS: '', HARNESS_RULESFILE: '', ...env } });
  assert.ifError(result.error);
  return result;
}

test('TAP emits a fixed catalog for every selected source, document and skill', t => {
  const f = fixture(t);
  f.write('za/src/ZaGood.cc', 'int good;\n');
  f.write('za/src/ZaBad.cc', 'int abcdefghijklmnopqrstuvwxyzabc;\n');
  f.write('docs/good.md', '# Good\n');
  f.write('docs/bad.md', '[Missing](missing.md)\n');
  f.write('skills/z-skills/SKILL.md', skill('z-skills', '[Route](../audit/SKILL.md)'));
  f.write('skills/audit/SKILL.md', skill('audit', '[Note](references/note.md)'));
  f.write('skills/audit/references/note.md', '# Note\n');

  const result = invoke(f.root, ['--tap', '-j2']);
  assert.equal(result.status, 1, result.stderr);
  assert.match(result.stdout, /^TAP version 14\n1\.\.8\n/);
  const subtests = new Map();
  const parser = new TapParser({
    onEvent(event) {
      if (event.type === 'subtest-end') subtests.set(event.name, event);
    }
  });
  parser.write(Buffer.from(result.stdout));
  const verdict = parser.finish();
  assert.deepEqual(verdict.errors, []);
  assert.equal(verdict.failed.length, 2);
  for (const [path, expected] of [
    ['za/src/ZaGood.cc', cppChecks.length], ['za/src/ZaBad.cc', cppChecks.length],
    ['docs/good.md', documentationChecks.length], ['docs/bad.md', documentationChecks.length],
    ['skills/z-skills/SKILL.md', documentationChecks.length + skillChecks.length],
    ['skills/audit/SKILL.md', documentationChecks.length + skillChecks.length],
    ['skills/audit/references/note.md', documentationChecks.length + skillChecks.length]
  ]) {
    const subtest = subtests.get(path);
    assert.equal(subtest.plan, expected, path);
    assert.equal(subtest.count, expected, path);
    assert.deepEqual(subtest.problems, [], path);
  }

  const harnessed = invoke(f.root, ['docs/good.md'], { HARNESS_ACTIVE: '1' });
  assert.equal(harnessed.status, 0);
  assert.match(harnessed.stdout, /^TAP version 14\n1\.\.2\n/);
  assert.match(harnessed.stdout, /ok 2 - related checks # SKIP no related findings/);

  const uncovered = invoke(f.root, ['--tap', 'za/src/ZaGood.cc'], { ZVERIFY_CLANG: 'zverify-missing-clang' });
  assert.equal(uncovered.status, 2);
  assert.match(uncovered.stdout, /ok 6 - returned_local_borrow # SKIP Clang analysis unavailable/);
  assert.match(uncovered.stdout, /Bail out! zverify analysis could not complete/);
});

test('the run TAP plan precedes preparation and accounts for related failures', t => {
  const f = fixture(t);
  f.write('za/src/ZaGood.cc', 'int value;\n');
  f.write('docs/source.md', '[Source](../za/src/ZaGood.cc#missing)\n');
  const preload = f.write('observe.mjs', `
import assert from 'node:assert/strict';
import childProcess from 'node:child_process';
import { syncBuiltinESMExports } from 'node:module';
import { isMainThread } from 'node:worker_threads';
if (isMainThread) {
  let output = '';
  const write = process.stdout.write;
  process.stdout.write = function (chunk, ...args) {
    output += chunk;
    return write.call(this, chunk, ...args);
  };
  const spawnSync = childProcess.spawnSync;
  childProcess.spawnSync = function (command, args, ...rest) {
    if (command === 'global' && args[0] === '--version') assert.match(output, /^TAP version 14\\n1\\.\\.2\\n/);
    return spawnSync(command, args, ...rest);
  };
  syncBuiltinESMExports();
}
`);
  const args = ['--import', pathToFileURL(preload).href];
  const prepared = invoke(f.root, ['--tap', 'za/src/ZaGood.cc'], {}, args);
  assert.equal(prepared.status, 0, prepared.stderr);

  f.write('docs/target.md', '# Target\n');
  f.write('docs/source.md', '[Missing](target.md#missing)\n');
  const related = invoke(f.root, ['--tap', 'docs/target.md']);
  assert.equal(related.status, 1, related.stderr);
  assert.match(related.stdout, /^TAP version 14\n1\.\.2\n/);
  assert.match(related.stdout, /# Subtest: related checks\n    1\.\.1\n    # Subtest: docs\/source\.md\n        1\.\.7/);
  assert.match(related.stdout, /not ok 2 - related checks/);
  const parser = new TapParser();
  parser.write(Buffer.from(related.stdout));
  assert.deepEqual(parser.finish().errors, []);
});

test('startup errors use the parsed report mode', t => {
  const f = fixture(t);
  const json = invoke(f.root, ['--unknown', '--json']);
  assert.equal(json.status, 2);
  assert.equal(JSON.parse(json.stdout).status, 2);

  const tap = invoke(f.root, ['--unknown', '--tap']);
  assert.equal(tap.status, 2);
  assert.match(tap.stdout, /^TAP version 14\n# .*Unknown option.*\nBail out!/);

  const positional = invoke(f.root, ['--rules', 'invalid', '--', '--json']);
  assert.equal(positional.status, 2);
  assert.equal(positional.stdout, '');
  assert.match(positional.stderr, /Invalid scheduling rule/);
});

test('zprove formatter controls plain text, colors, timing and quiet output', t => {
  const f = fixture(t);
  f.write('docs/example.md', '# Example\n');
  const colors = { NO_COLOR: undefined, ANSI_COLORS_DISABLED: '0', HARNESS_NOTTY: '0',
    HARNESS_COLOR: '0', HARNESS_TIMER: '0', HARNESS_VERBOSE: undefined,
    HARNESS_SUMMARY_COLOR_SUCCESS: 'green', HARNESS_SUMMARY_COLOR_FAIL: 'red' };
  const plain = invoke(f.root, ['--timer'], colors);
  assert.equal(plain.status, 0, plain.stderr);
  assert.match(plain.stdout, /docs\/example\.md \.{3,} ok /);
  assert.match(plain.stdout, /Files=1, Tests=7, (?:<1|\d+)ms wallclock .*\nResult: PASS/);
  assert.ok(!plain.stdout.includes('\x1b['));
  const terminal = ['--formatter=TAP::Formatter::Console', '--color', '--timer'];
  const colored = invoke(f.root, terminal, colors);
  assert.match(colored.stdout, /\x1b\[32m✓\x1b\[39m/);
  assert.match(colored.stdout, /\x1b\[33m(?:<1|\d+)\x1b\[39m\x1b\[33m\x1b\[2mms/);
  for (const extra of [['--no-color'], ['--nocolour']]) {
    const disabled = invoke(f.root, [...terminal, ...extra], colors);
    assert.ok(!disabled.stdout.includes('\x1b['));
  }
  assert.ok(!invoke(f.root, terminal, { ...colors, NO_COLOR: '' }).stdout.includes('\x1b['));
  assert.ok(!invoke(f.root, terminal, { ...colors, ANSI_COLORS_DISABLED: '1' }).stdout.includes('\x1b['));
  assert.match(invoke(f.root, [...terminal, '--noutf'], colors).stdout, /\x1b\[32mok\x1b\[39m/);
  const quiet = invoke(f.root, ['--QUIET'], colors);
  assert.ok(!quiet.stdout.includes('docs/example.md'));
  assert.match(quiet.stdout, /Result: PASS/);
  const machine = invoke(f.root, [...terminal, '--json'], colors);
  assert.equal(JSON.parse(machine.stdout).status, 0);
  assert.ok(!machine.stdout.includes('\x1b['));
});

test('AST progress displays a single filename or a concurrent batch count', () => {
  const file = 'za/src/ZaLongTranslationUnit.cc';
  let output = '';
  const terminal = { isTTY: true, columns: 100, write: text => { output += text; } };
  const options = parseOptions(['--norc', '-j2', '--timer', '--nocolor'], {});
  const display = new VerificationDisplay(options, [file], terminal);
  try {
    display.beginBatch(100, 'AST ');
    display.startAst(file);
    assert.match(output, /\[\d\d:\d\d:\d\d\] AST za\/src\/ZaLongTranslationUnit\.cc \.{3,} (?:<1|\d+)ms/);
    const other = 'za/src/ZaOther.cc';
    display.startAst(other);
    assert.match(output, /AST \[000\/100\] ⠇/);
    display.endAst(file);
    assert.match(output, /AST \[001\/100\] ⠇/);
    display.endAst(other);
    display.endBatch();
    for (const name of [file, 'docs/example.md', 'skills/example/SKILL.md']) {
      display.startActivity(name);
      display.endActivity(name);
    }
    assert.match(output, new RegExp(`0/${cppChecks.length}\\b`));
    assert.match(output, /0\/7/);
    assert.match(output, /0\/16/);
    assert.ok(!output.includes('/?'));
    assert.ok(!output.includes('===('));
  } finally {
    display.cleanup();
  }
});

test('AST and verification each honor the scheduler and verification waits for preparation', t => {
  const f = fixture(t);
  f.write('za/src/ZaOne.cc', 'int one;\n');
  f.write('za/src/ZaTwo.cc', 'int two;\n');
  const trace = f.write('trace.txt', '');
  const probe = f.write('observe.mjs', `
import assert from 'node:assert/strict';
import childProcess from 'node:child_process';
import fs from 'node:fs';
import { syncBuiltinESMExports } from 'node:module';
import { basename, join } from 'node:path';
import { isMainThread } from 'node:worker_threads';
const { ZVERIFY_TEST_ROOT: root, ZVERIFY_TEST_TRACE: trace, ZVERIFY_TEST_PARALLEL, ZVERIFY_TEST_ASTS } = process.env;
if (!isMainThread) {
  const read = fs.readFileSync;
  const observed = new Set();
  const wait = new Int32Array(new SharedArrayBuffer(4));
  function overlap(phase) {
    if (ZVERIFY_TEST_PARALLEL !== 'yes') return;
    const deadline = Date.now() + 5000;
    while (read(trace, 'utf8').split('\\n').filter(line => line.startsWith(phase + ' start ')).length < 2) {
      assert.ok(Date.now() < deadline, 'expected two ' + phase + ' workers to overlap');
      Atomics.wait(wait, 0, 0, 10);
    }
  }
  const spawn = childProcess.spawn;
  childProcess.spawn = function (command, args, options) {
    const child = spawn(command, args, options);
    if (args.includes('-ast-dump=json')) {
      assert.ok(fs.existsSync(join(root, 'GTAGS')));
      assert.equal(options.stdio[1], 'pipe');
      const file = basename(args.at(-1));
      fs.appendFileSync(trace, 'AST start ' + file + '\\n');
      child.once('close', () => fs.appendFileSync(trace, 'AST end ' + file + '\\n'));
      overlap('AST');
    }
    return child;
  };
  fs.readFileSync = function (path, ...args) {
    if (typeof path === 'string' && /^Za(?:One|Two)\\.cc$/.test(basename(path)) && !observed.has(path)) {
      observed.add(path);
      assert.ok(fs.existsSync(join(root, 'GTAGS')));
      assert.equal(fs.readdirSync(join(root, '.zverify', 'ast')).filter(name => name.endsWith('.json.gz')).length,
        Number(ZVERIFY_TEST_ASTS));
      fs.appendFileSync(trace, 'verify start ' + basename(path) + '\\n');
      overlap('verify');
      fs.appendFileSync(trace, 'verify end ' + basename(path) + '\\n');
    }
    return read.call(this, path, ...args);
  };
  syncBuiltinESMExports();
}
`);
  const env = { ZVERIFY_TEST_ROOT: f.root, ZVERIFY_TEST_TRACE: trace };
  const preload = ['--import', pathToFileURL(probe).href];
  const parallel = invoke(f.root, ['--json', '--jobs', '2', '--rules', 'par=**'],
    { ...env, ZVERIFY_TEST_PARALLEL: 'yes', ZVERIFY_TEST_ASTS: '2' }, preload);
  assert.equal(parallel.status, 0, parallel.stderr);
  assert.deepEqual(readFileSync(trace, 'utf8').trim().split('\n').map(line => line.replace(/ Za.*$/, '')), [
    'AST start', 'AST start', 'AST end', 'AST end', 'verify start', 'verify start', 'verify end', 'verify end'
  ]);
  for (const [index, options] of [['-j1'], ['-j2', '--rules', 'seq=**']].entries()) {
    f.write('trace.txt', '');
    const serial = invoke(f.root, ['--json', `--clang-arg=-DZVERIFY_CONTEXT=${index}`, ...options],
      { ...env, ZVERIFY_TEST_ASTS: String(4 + index * 2) }, preload);
    assert.equal(serial.status, 0, serial.stderr);
    assert.deepEqual(readFileSync(trace, 'utf8').trim().split('\n'), [
      'AST start ZaOne.cc', 'AST end ZaOne.cc', 'AST start ZaTwo.cc', 'AST end ZaTwo.cc',
      'verify start ZaOne.cc', 'verify end ZaOne.cc', 'verify start ZaTwo.cc', 'verify end ZaTwo.cc'
    ]);
  }
});
