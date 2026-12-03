import { Display } from 'zprove/src/display.js';
import { TapParser } from 'zprove/src/tap-parser.js';
import { cppChecks, documentationChecks, skillChecks } from './directives.mjs';
import { isCpp } from './source.mjs';

const sourceChecks = new Set([
  'filename_collision', 'filename_case', 'filename_prefix', 'header_guard', 'line_width',
  'default_lambda_capture', 'anonymous_namespace', 'named_or_scoped_enum', 'integer_constant_macro'
]);

const skillCatalog = [...documentationChecks, ...skillChecks];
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

function observations(report, order = []) {
  const selected = new Set(report.coverage.selected);
  const rows = new Map();
  function row(file) {
    if (!rows.has(file)) rows.set(file, { file, findings: new Map(), errors: [], gaps: [] });
    return rows.get(file);
  }
  for (const file of order) if (selected.has(file)) row(file);
  for (const file of selected) row(file);
  for (const finding of report.findings) {
    const findings = row(finding.location.file).findings;
    if (!findings.has(finding.rule)) findings.set(finding.rule, []);
    findings.get(finding.rule).push(finding);
  }
  for (const error of report.errors) if (error.file) row(error.file).errors.push(error);
  for (const gap of report.coverage.gaps) row(gap.file).gaps.push(gap);
  return [...rows.values()].map(({ file, findings, errors, gaps }) => {
    const cpp = isCpp(file);
    const catalog = cpp ? cppChecks : file.startsWith('skills/') && !/^skills\/[^/]+\.md$/i.test(file) ?
      skillCatalog : documentationChecks;
    const lines = [`1..${catalog.length}`];
    let failed = false;
    for (const [index, rule] of catalog.entries()) {
      const found = findings.get(rule) ?? [];
      const proven = found.some(finding => finding.status === 'proven');
      const skipped = !found.length && (!selected.has(file) ? 'outside selected scope' :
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

export function writeTap(report, order) {
  const entries = observations(report, order);
  const lines = ['TAP version 14', `1..${entries.length}`];
  for (const [index, entry] of entries.entries()) {
    const description = entry.name.replace(/[\\#]/g, '\\$&');
    lines.push(`# Subtest: ${entry.name}`, ...entry.lines.map(line => '    ' + line),
      `${entry.failed ? 'not ok' : 'ok'} ${index + 1} - ${description}`);
  }
  const globalErrors = report.errors.filter(error => !error.file);
  for (const error of globalErrors) lines.push(...comments(errorText(error)));
  if (globalErrors.length) lines.push('Bail out! zverify analysis could not complete');
  process.stdout.write(lines.join('\n') + '\n');
}

// zprove owns the formatter, parser, timing palette and terminal lifecycle.
// Only the translation from findings to per-file TAP belongs here.
export class VerificationDisplay {
  constructor(options, names, stdout, stderr) {
    this.options = options;
    this.display = new Display(names.map(nameText), options, stdout, stderr);
    this.active = new Map();
    this.timings = new Map();
  }

  activity(name) {
    this.endActivity(this.phase);
    this.phase = name;
    if (!name) return;
    const display = this.display;
    const label = this.options.timer ? `${display.clock()} ${nameText(name)}` : nameText(name);
    if (Array.from(label).length > display.longestName) this.measure([label]);
    this.startActivity(name);
  }

  measure(names) {
    const display = this.display;
    const measures = new Display(names, this.options, display.stdout, display.stderr);
    display.width = measures.width;
    display.longestName = measures.longestName;
    measures.cleanup();
  }

  startActivity(name) {
    const display = this.display;
    this.active.set(name, { started: performance.now(), cpu: process.cpuUsage() });
    const label = nameText(name);
    display.start(label);
    if (display.timer) {
      const job = display.jobs.get(label);
      job.count = 1;
      display.redraw();
    }
  }

  endActivity(name) {
    const timing = this.active.get(name);
    if (!timing) return;
    this.active.delete(name);
    this.display.jobs.delete(nameText(name));
    this.timings.set(name, { elapsed: performance.now() - timing.started, cpu: process.cpuUsage(timing.cpu) });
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
