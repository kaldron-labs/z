import { Display } from 'zprove/src/display.js';
import { TapParser } from 'zprove/src/tap-parser.js';
import { cppChecks, documentationChecks, skillChecks } from './directives.mjs';
import { isCpp } from './source.mjs';

const sourceChecks = new Set([
  'filename_collision', 'filename_case', 'filename_prefix', 'header_guard', 'line_width',
  'default_lambda_capture', 'anonymous_namespace', 'named_or_scoped_enum', 'integer_constant_macro'
]);

const skillCatalog = [...documentationChecks, ...skillChecks];
const catalogFor = file => isCpp(file) ? cppChecks : /^skills\/[^/]+\/.+/.test(file) ?
  skillCatalog : documentationChecks;
const terminalEscapes = /[\u001b\u009b\u009d]/g;
const visibleText = text => text.replace(terminalEscapes, char => JSON.stringify(char).slice(1, -1));
const nameText = text => visibleText(text).replace(/[\r\n]/g, char => char === '\r' ? '\\r' : '\\n');
const comments = text => visibleText(text).split(/\r?\n/).map(line => '# ' + line);
const site = ({ file, line, column }) => `${nameText(file)}:${line}:${column}`;

export function findingText({ rule, guideline, location, evidence, related, status, severity, edit }) {
  return `${site(location)}: ${rule}: ${visibleText(evidence)} [${severity ? severity + ', ' : ''}${status}, ${guideline}]` +
    (edit ? `\n  replace ${JSON.stringify(edit.expected)} with ${JSON.stringify(edit.replacement)}` : '') +
    related.map(location => `\n  related ${site(location)}`).join('');
}

export function errorText({ file, tool, message, log }) {
  return `${file ? nameText(file) + ': ' : ''}${tool}: ${visibleText(message)}${log ? '\nLog: ' + nameText(log) : ''}`;
}

function compilationText(unit) {
  return unit.source + (unit.database ? ' (' + unit.database + ')' : '') +
    (unit.overrides.length ? ' with explicit overrides ' + unit.overrides.join(' ') : '');
}

function observations(report, order = []) {
  const checked = new Set([...report.coverage.selected, ...report.coverage.dependencies]);
  const rows = new Map();
  function row(file) {
    if (!rows.has(file)) rows.set(file, { file, findings: new Map(), errors: [], gaps: [] });
    return rows.get(file);
  }
  for (const file of order) if (checked.has(file)) row(file);
  for (const file of checked) row(file);
  for (const finding of report.findings) {
    const findings = row(finding.location.file).findings;
    if (!findings.has(finding.rule)) findings.set(finding.rule, []);
    findings.get(finding.rule).push(finding);
  }
  for (const error of report.errors) if (error.file) row(error.file).errors.push(error);
  for (const gap of report.coverage.gaps) row(gap.file).gaps.push(gap);
  return [...rows.values()].map(({ file, findings, errors, gaps }) => {
    const cpp = isCpp(file);
    const catalog = catalogFor(file);
    const lines = [`1..${catalog.length}`];
    const unit = report.coverage.compilations?.[file];
    if (unit) lines.push(...comments('Clang context: ' + compilationText(unit)));
    let failed = false;
    for (const [index, rule] of catalog.entries()) {
      const found = findings.get(rule) ?? [];
      const proven = found.some(finding => finding.status === 'proven');
      const skipped = !found.length && (!checked.has(file) ? 'outside selected scope' :
        cpp && file.endsWith('.fbs') && !rule.startsWith('filename_') ? 'schema file' :
        cpp && gaps.length && !sourceChecks.has(rule) ? 'Clang analysis unavailable' : '');
      const directive = skipped ? ' # SKIP ' + skipped : !proven && found.length ? ' # TODO review' : '';
      lines.push(`${proven || found.length ? 'not ok' : 'ok'} ${index + 1} - ${rule}${directive}`);
      for (const finding of found) lines.push(...comments(findingText(finding)));
      failed ||= proven;
    }
    for (const gap of gaps) lines.push(...comments(`${nameText(file)}: coverage: ${gap.reason}`));
    for (const error of errors) lines.push(...comments(errorText(error)));
    return { file, name: nameText(file), lines, errors, gaps, failed: failed || errors.length > 0 || gaps.length > 0 };
  });
}

function appendTapSubtest(output, name, lines, failed, number) {
  const description = name.replace(/[\\#]/g, '\\$&');
  output.push(`# Subtest: ${name}`);
  for (const line of lines) output.push('    ' + line);
  output.push(`${failed ? 'not ok' : 'ok'} ${number} - ${description}`);
}

export class TapReport {
  start(selection) {
    const { selected, old, selectedDirs } = selection;
    this.hasScope = Boolean(selected.length || old.length || selectedDirs.length);
    this.started = true;
    // Reserve one result for findings on referrers and directories discovered during verification.
    const plan = selected.length + Number(this.hasScope);
    process.stdout.write(`TAP version 14\n1..${plan || '0 # SKIP no files selected'}\n`);
  }

  finish(report, order) {
    if (!this.started) process.stdout.write('TAP version 14\n');
    const entries = observations(report, order);
    const selected = new Set(report.coverage.selected);
    const related = [];
    const lines = [];
    let number = 0;
    for (const entry of entries) {
      if (selected.has(entry.file)) appendTapSubtest(lines, entry.name, entry.lines, entry.failed, ++number);
      else related.push(entry);
    }
    if (this.hasScope) {
      if (related.length) {
        const nested = [`1..${related.length}`];
        for (const [index, entry] of related.entries())
          appendTapSubtest(nested, entry.name, entry.lines, entry.failed, index + 1);
        appendTapSubtest(lines, 'related checks', nested, related.some(entry => entry.failed), ++number);
      } else lines.push(`ok ${++number} - related checks # SKIP no related findings`);
    }
    const globalErrors = report.errors.filter(error => !error.file);
    for (const error of globalErrors) lines.push(...comments(errorText(error)));
    if (globalErrors.length) lines.push('Bail out! zverify analysis could not complete');
    if (lines.length) process.stdout.write(lines.join('\n') + '\n');
  }
}

class PlannedDisplay extends Display {
  redraw(advance = false) {
    const batch = this.batch;
    if (batch && this.jobs.size > 1) batch.concurrent = true;
    if (this.timer && batch?.concurrent) {
      this.clear();
      const width = Math.max(3, String(batch.total).length);
      const count = value => String(value).padStart(width, '0');
      if (advance) this.frame++;
      this.drawLine(`${batch.prefix}[${count(batch.completed)}/${count(batch.total)}] ${this.spinner(this.frame)}`);
      return;
    }
    super.redraw(advance);
    // zprove draws its counter after the first assertion. Show the known plan while waiting.
    if (!this.timer || this.lines || this.jobs.size !== 1 || !this.showCount) return;
    const [[name, job]] = this.jobs;
    if (job.written || job.plan === '?') return;
    if (advance) job.frame++;
    const status = job.ast ? this.time(performance.now() - job.started) : `0/${job.plan}`;
    this.drawLine(this.prefix(name) + status + ' ' + this.spinner(job.frame));
  }

  drawLine(line) {
    if (!this.cursorHidden) {
      this.stdout.write('\x1b[?25l');
      this.cursorHidden = true;
    }
    this.stdout.write(line + '\n');
    this.lines = 1;
  }
}

// zprove owns the formatter, parser, timing palette and terminal lifecycle.
// Only the translation from findings to per-file TAP belongs here.
export class VerificationDisplay {
  constructor(options, names, stdout, stderr) {
    this.options = options;
    this.display = new PlannedDisplay(names.map(nameText), options, stdout, stderr);
    this.active = new Map();
    this.timings = new Map();
  }

  activity(name) {
    this.endActivity(this.phase);
    this.phase = name;
    if (name) this.startActivity(name, 1);
  }

  measure(names) {
    const display = this.display;
    const measures = new Display(names, this.options, display.stdout, display.stderr);
    display.width = measures.width;
    display.longestName = measures.longestName;
    measures.cleanup();
  }

  beginBatch(total, prefix = '') {
    this.display.batch = { total, prefix, completed: 0, concurrent: false };
  }

  endBatch() {
    this.display.batch = undefined;
    this.display.clear();
    this.display.showCursor();
  }

  startAst(file) {
    this.startActivity(`AST ${file}`, 1, true);
  }

  endAst(file) {
    this.endActivity(`AST ${file}`);
  }

  startActivity(name, plan = catalogFor(name).length, ast = false) {
    const display = this.display;
    this.active.set(name, { started: performance.now(), cpu: process.cpuUsage() });
    const label = nameText(name);
    const measured = this.options.timer ? `${display.clock()} ${label}` : label;
    if (Array.from(measured).length > display.longestName) this.measure([measured]);
    display.start(label);
    display.jobs.get(label).ast = ast;
    display.event(label, { type: 'plan', depth: 0, count: plan });
    display.redraw();
  }

  endActivity(name) {
    const timing = this.active.get(name);
    if (!timing) return;
    this.active.delete(name);
    this.display.jobs.delete(nameText(name));
    this.timings.set(name, { elapsed: performance.now() - timing.started, cpu: process.cpuUsage(timing.cpu) });
    if (this.display.batch) this.display.batch.completed++;
    this.display.clear();
    this.display.showCursor();
    this.display.redraw();
  }

  finish(report, order) {
    this.activity();
    const display = this.display;
    const entries = observations(report, order);
    this.measure(entries.map(entry => entry.name));
    const results = [];
    for (const entry of entries) {
      display.start(entry.name);
      const timing = this.timings.get(entry.file);
      if (this.options.timer && timing) {
        const job = display.jobs.get(entry.name);
        job.started = performance.now() - timing.elapsed;
        const current = process.cpuUsage();
        job.cpu = { user: current.user - timing.cpu.user, system: current.system - timing.cpu.system };
      }
      const parser = new TapParser({ ...this.options, onEvent: event => display.event(entry.name, event) });
      parser.write(Buffer.from(entry.lines.join('\n') + '\n'));
      const coverageError = entry.errors[0]?.tool ?? (entry.gaps.length ? 'coverage incomplete' : undefined);
      const verdict = parser.finish({ launchError: coverageError });
      results.push({ name: entry.name, verdict });
      display.end(entry.name, verdict);
    }

    // A checkout-wide tooling error can leave every per-file plan skipped.
    // Keep those plans intact and use the tool verdict for the run result.
    const globalErrors = report.errors.filter(error => !error.file);
    if (globalErrors.length) {
      results.push({ name: 'zverify', verdict: new TapParser().finish({ launchError: globalErrors[0].tool }) });
    }
    for (const [file, unit] of Object.entries(report.coverage.compilations ?? {}))
      if (unit.database || unit.overrides.length || this.options.verbose)
        display.diagnostic(nameText(file) + ': ' + visibleText(compilationText(unit)) + '\n');
    for (const finding of report.findings) {
      const style = finding.status === 'proven' ? display.failureColor : display.colors.yellow;
      display.diagnostic(style(findingText(finding)) + '\n');
    }
    for (const gap of report.coverage.gaps)
      display.diagnostic(display.colors.yellow(`${nameText(gap.file)}: coverage: ${gap.reason}`) + '\n');
    for (const error of report.errors) display.diagnostic(display.failureColor(errorText(error)) + '\n');
    if (report.changed.length)
      display.output(display.successColor('Repaired ') + report.changed.map(nameText).join(', ') + '\n');
    display.finish(results, null);
  }

  cleanup() {
    this.display.cleanup();
  }
}
