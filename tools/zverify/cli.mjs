#!/usr/bin/env node
import { spawnSync } from 'node:child_process';
import { once } from 'node:events';
import { Worker } from 'node:worker_threads';
import { existsSync, lstatSync, readFileSync, readdirSync, realpathSync, statSync,
  unlinkSync } from 'node:fs';
import { isAbsolute, join, relative, resolve } from 'node:path';
import { parseArgs } from 'node:util';
import { parseOptions as parseZproveOptions } from 'zprove/src/cli.js';
import { loadRules, makeSchedule, runSchedule } from 'zprove/src/scheduler.js';
import { atomicWrite } from './ast.mjs';
import { prepareCpp } from './cpp.mjs';
import { digest, makeContext, slash } from './context.mjs';
import { errorText, findingText, TapReport, VerificationDisplay } from './report.mjs';
import { isCpp } from './source.mjs';

const sort = (a, b) => a < b ? -1 : a === b ? 0 : 1;
const excluded = /(?:^|\/)(?:\.[^/]+|node_modules|build(?:-[^/]+)?|cmake-build-[^/]+|CMakeFiles|Testing|deps|review_context)(?:\/|$)/;
const outside = path => path === '..' || path.startsWith('../') || isAbsolute(path);
const within = (path, limit) => !limit || path === limit || path.startsWith(limit + '/');

function git(cwd, args) {
  const result = spawnSync('git', args, { cwd, encoding: 'utf8', maxBuffer: 32 * 1024 * 1024 });
  if (result.status === 0) return result.stdout;
  throw new Error(result.error?.message || result.stderr.trim() || `git exited ${result.status}`);
}

function trackedPaths(root) {
  try {
    if (realpathSync(git(root, ['rev-parse', '--show-toplevel']).trim()) === root)
      return new Set(git(root, ['ls-files', '-z', '--cached', '--others', '--exclude-standard'])
        .split('\0').filter(Boolean));
  } catch (error) {
    if (!/not a git repository|ENOENT/i.test(error.message)) throw error;
  }
}

function changes(root, baseline) {
  const untracked = git(root, ['ls-files', '--others', '--exclude-standard', '-z']).split('\0').filter(Boolean);
  const current = new Set(untracked);
  const old = new Set();
  const renamed = new Map();
  const changes = git(root, ['diff', '--name-status', '-z', '-M', baseline, '--']).split('\0');
  for (let i = 0; i < changes.length && changes[i];) {
    const status = changes[i++];
    const path = changes[i++];
    if (status.startsWith('R')) {
      old.add(path);
      const replacement = changes[i++];
      renamed.set(path, replacement);
      current.add(replacement);
    } else if (status.startsWith('C')) current.add(changes[i++]);
    else if (status === 'D') {
      old.add(path);
      // A staged deletion may have a newly created replacement.
      if (existsSync(join(root, path))) current.add(path);
    } else current.add(path);
  }
  return { current, old, renamed, untracked };
}

function discover(root, tracked) {
  const paths = [];
  const dirs = [];
  function visit(directory) {
    for (const entry of readdirSync(join(root, directory), { withFileTypes: true })) {
      const path = directory ? directory + '/' + entry.name : entry.name;
      if (excluded.test(path) || /^(?:tools|packaging|cmake|scripts|old|draft|logs|packages)(?:\/|$)/.test(path))
        continue;
      if (entry.isDirectory()) {
        dirs.push(path);
        visit(path);
      } else if (entry.isFile() && (!tracked || tracked.has(path) ||
          /^skills\//.test(path) && path.endsWith('.md'))) {
        paths.push(path);
      }
    }
  }
  visit('');
  return { paths: paths.sort(sort), dirs: dirs.sort(sort) };
}

function group(path) {
  if (isCpp(path)) return 'cpp';
  if (!/\.md$/i.test(path) || excluded.test(path)) return;
  if (/^(?:tools|scripts|packaging|cmake|old|draft|logs|packages)(?:\/|$)/.test(path)) return;
  return /^skills\/[^/]+\/.+/.test(path) ? 'skill' : 'docs';
}

const zproveFlags = {
  color: 'c', colour: '', utf: '', count: '', timer: '', quiet: 'q', QUIET: 'Q',
  verbose: 'v', comments: 'o', failures: 'f', directives: '', normalize: '', parse: 'p',
  shuffle: 's', reverse: '', norc: '', x: 'x'
};
const zproveValues = { jobs: 'j', rules: '', width: '', poll: '', formatter: '', expand: '', rc: '' };
const displayOptions = Object.fromEntries([
  ...Object.entries(zproveFlags).map(([name, short]) => [name, { type: 'boolean', ...(short && { short }) }]),
  ...Object.entries(zproveValues).map(([name, short]) =>
    [name, { type: 'string', multiple: name === 'rules' || name === 'rc', ...(short && { short }) }]),
  ...['color', 'colour', 'count', 'utf'].flatMap(name => ['no', 'no-'].map(prefix =>
    [prefix + name, { type: 'boolean' }]))
]);

const cliOptions = {
  root: { type: 'string' },
  module: { type: 'string', multiple: true }, change: { type: 'string' },
  'compile-commands': { type: 'string' }, 'clang-arg': { type: 'string', multiple: true }, json: { type: 'boolean' },
  tap: { type: 'boolean' }, apply: { type: 'boolean' }, clean: { type: 'boolean' },
  help: { type: 'boolean', short: 'h' }, ...displayOptions
};

function parameters({ values, positionals, tokens }, format) {
  const zproveArgs = [];
  for (const token of tokens) {
    if (token.kind !== 'option') continue;
    const { name, rawName, value, inlineValue } = token;
    if (!Object.hasOwn(cliOptions, name)) throw new Error(`Unknown option '${rawName}'`);
    if (cliOptions[name].type === 'boolean' && value !== undefined)
      throw new Error(`Option '${rawName}' does not take an argument`);
    if (cliOptions[name].type === 'string' && value === undefined)
      throw new Error(`Option '${rawName}' requires an argument`);
    if (inlineValue === false && value.length > 1 && value.startsWith('-'))
      throw new Error(`Option '${rawName}' has an ambiguous argument. Use --${name}=VALUE for values starting with '-'`);
    if (Object.hasOwn(displayOptions, name)) zproveArgs.push(`--${name}${value === undefined ? '' : '=' + value}`);
  }
  if (values.help) return values;
  if (values.tap && values.json) throw new Error('Choose either --tap or --json');
  if (values.clean && (positionals.length || values.module || values.change !== undefined ||
      values['compile-commands'] || values['clang-arg'] || values.apply || format === 'tap'))
    throw new Error('--clean cannot be combined with verification targets, --apply or --tap');
  const runOptions = values.clean ? undefined : parseZproveOptions(zproveArgs);
  const rules = values.clean ? undefined : loadRules(runOptions.rules);
  if (values.change?.startsWith('-') || values.change === '') throw new Error('Expected a Git baseline for --change');
  const root = realpathSync(values.root ?? process.env.ZVERIFY_ROOT ?? process.cwd());
  const limits = positionals.map(path => slash(relative(root, resolve(root, path))));
  if (limits.some(outside)) throw new Error('Target paths must be within the checkout');
  const modules = (values.module ?? []).map(module => {
    if (!/^z[a-z0-9_]+$/.test(module) || !statSync(join(root, module), { throwIfNoEntry: false })?.isDirectory())
      throw new Error(`Unknown module: ${module}`);
    return module;
  });
  const clangArgs = values['clang-arg'] ?? [];
  return { ...values, format, root, limits, modules, clangArgs, runOptions, rules };
}

function select(options) {
  const { root, limits, modules } = options;
  const changeset = options.change ? changes(root, options.change) : undefined;
  const tracked = trackedPaths(root);
  const { paths, dirs } = discover(root, tracked);
  // An explicitly named maintained file can be checked while the author is
  // still drafting it, even when Git ignores private drafts by default.
  for (const path of limits) {
    if (path && group(path) && !paths.includes(path) && lstatSync(join(root, path), { throwIfNoEntry: false })?.isFile() &&
        !outside(slash(relative(root, realpathSync(join(root, path)))))) paths.push(path);
  }
  const eligible = path => (!limits.length || limits.some(limit => within(path, limit))) &&
    (!modules.length || modules.some(module => within(path, module)));
  const selected = paths.filter(path => group(path) && eligible(path) &&
    (!changeset || changeset.current.has(path))).sort(sort);
  // Git has no index entry for the destination of an unstaged move. Match
  // an identical untracked replacement when a scope limit would otherwise
  // discard the old path. Do not attribute ambiguous matches.
  if (changeset && (options.limits.length || options.modules.length)) {
    const candidates = new Map();
    const removed = [...changeset.old].filter(path => !eligible(path) && !changeset.renamed.has(path));
    if (removed.length) {
      for (const file of changeset.untracked.filter(path => eligible(path) && (group(path) || /^docs\//.test(path)))) {
        if (!paths.includes(file)) continue;
        const hash = git(root, ['hash-object', '--no-filters', '--', file]).trim();
        const matches = candidates.get(hash) ?? [];
        matches.push(file);
        candidates.set(hash, matches);
      }
      const matchesByHash = new Map();
      if (candidates.size) {
        for (const path of removed) {
          const hash = git(root, ['rev-parse', `${options.change}:${path}`]).trim();
          if (candidates.get(hash)?.length !== 1) continue;
          const matches = matchesByHash.get(hash) ?? [];
          matches.push(path);
          matchesByHash.set(hash, matches);
        }
      }
      for (const [hash, paths] of matchesByHash)
        if (paths.length === 1) changeset.renamed.set(paths[0], candidates.get(hash)[0]);
    }
  }
  const old = [...changeset?.old ?? []].filter(path => (group(path) || /^(?:docs|arc)\//.test(path)) &&
    (eligible(path) || (changeset.renamed.has(path) && eligible(changeset.renamed.get(path))))).sort(sort);
  const selectedDirs = dirs.filter(path => eligible(path) &&
    /^(?:arc\/[^/]+(?:\/[^/]+)?|skills\/[^/]+)$/.test(path) &&
    (!changeset || [...selected, ...old].some(file => within(file, path))));
  return { paths, directories: dirs, selected, old, selectedDirs };
}


function repairs(context, changed) {
  const edits = new Map();
  for (const { location: { file }, edit, status } of context.findings) {
    if (!edit || status !== 'proven' || !context.selected.includes(file) || !isCpp(file)) continue;
    const list = edits.get(file) ?? [];
    list.push(edit);
    edits.set(file, list);
  }
  for (const [file, list] of edits) {
    try {
      const path = join(context.root, file);
      const buffer = readFileSync(path);
      const { text, digest: expected } = context.read(file);
      if (digest(buffer) !== expected) throw new Error('Source changed since inspection');
      list.sort((a, b) => b.start - a.start);
      if (list.some(({ start, end, expected }, index) =>
        text.slice(start, end) !== expected || (index > 0 && end > list[index - 1].start)))
        throw new Error('Replacement ranges overlap or no longer match');
      let updated = text;
      for (const edit of list) updated = updated.slice(0, edit.start) + edit.replacement + updated.slice(edit.end);
      atomicWrite(path, updated, { mode: statSync(path).mode });
      changed.push(file);
    } catch (error) {
      context.error(file, 'repair', error.message);
      break;
    }
  }
}

function cleanLogs(root) {
  const removedLogs = [];
  function visit(directory) {
    if (!lstatSync(directory, { throwIfNoEntry: false })?.isDirectory()) return;
    let entries;
    try {
      entries = readdirSync(directory, { withFileTypes: true });
    } catch (error) {
      if (error.code === 'ENOENT') return;
      throw error;
    }
    for (const entry of entries) {
      const path = join(directory, entry.name);
      if (entry.isDirectory()) visit(path);
      else if (entry.isFile() && entry.name.endsWith('.log')) {
        try {
          unlinkSync(path);
          removedLogs.push(slash(relative(root, path)));
        } catch (error) {
          if (error.code !== 'ENOENT') throw error;
        }
      }
    }
  }
  visit(join(root, '.zverify'));
  return removedLogs.sort(sort);
}

async function scheduleFiles(paths, options, execute) {
  const files = [...paths];
  if (!files.length) return files;
  if (options.runOptions.shuffle) {
    for (let i = files.length - 1; i > 0; i--) {
      const other = Math.floor(Math.random() * (i + 1));
      [files[i], files[other]] = [files[other], files[i]];
    }
  }
  if (options.runOptions.reverse) files.reverse();
  const schedule = makeSchedule(files, options.rules);
  await runSchedule(schedule, options.runOptions.jobs, execute, new AbortController().signal);
  return files;
}

async function verifyPrepared(context, selection, options, prepared, docs, display) {
  const { tasks, active, evidence } = prepared;
  const workers = new Set();
  const idle = [];
  const results = new Map();
  async function execute(file) {
    display?.startActivity(file);
    let worker;
    try {
      worker = idle.pop() ?? new Worker(new URL('./verify-worker.mjs', import.meta.url), {
        workerData: { root: options.root, selection, active, evidence, docs }
      });
      workers.add(worker);
      const cancellation = new AbortController();
      try {
        const wait = Promise.race([
          once(worker, 'message', { signal: cancellation.signal }).then(([result]) => result),
          once(worker, 'exit', { signal: cancellation.signal }).then(([status]) => {
            throw new Error(`Verification worker exited with status ${status}`);
          })
        ]);
        worker.postMessage(tasks.get(file));
        results.set(file, await wait);
        idle.push(worker);
      } finally {
        cancellation.abort();
      }
    } catch (error) {
      if (worker) await worker.terminate();
      results.set(file, { findings: [], consulted: [],
        errors: [{ file, tool: 'verification', message: error.message }],
        gaps: [{ file, reason: 'Source verification could not complete' }] });
    } finally {
      display?.endActivity(file);
    }
  }
  let files;
  display?.beginBatch(tasks.size);
  try {
    files = await scheduleFiles(tasks.keys(), options, execute);
  } finally {
    display?.endBatch();
    await Promise.all([...workers].map(worker => worker.terminate()));
  }
  for (const file of files) {
    const result = results.get(file);
    for (const finding of result.findings) context.record(finding);
    context.errors.push(...result.errors);
    context.gaps.push(...result.gaps);
    for (const consulted of result.consulted) context.consulted.add(consulted);
  }
  return [...results.keys()];
}

const verificationHelp = `Usage: zverify [OPTION]... [PATH ...]
       zverify --clean [--root CHECKOUT] [--json]
Pass files or directories relative to the selected checkout.

Verification:
      --root CHECKOUT      Select a checkout
      --change BASE        Check files changed since BASE
      --module ZMODULE     Select a module (repeatable)
      --compile-commands PATH  Use this compilation database or build directory
      --clang-arg ARG      Pass an extra Clang analysis argument (repeatable)
      --apply              Apply eligible C++ repairs
      --clean              Remove previous logs from .zverify
      --json               Print the structured report
      --tap                Print TAP with one catalog plan per file

Scheduling:
  -j, --jobs N             Run up to N checks concurrently (default: 1)
      --rules RULE         Schedule matching files with seq=GLOB or par=GLOB
      --reverse            Reverse the file order
  -s, --shuffle            Shuffle the file order

Display:
  -c, --color              Enable color (disable with --nocolor)
      --count, --nocount   Enable or disable live counts
      --directives         Show assertions with TAP directives
  -x, --expand N           Use the expanded console width
  -f, --failures           Show failing assertions
      --formatter NAME     Select TAP::Formatter::Console or TAP::Formatter::File
      --normalize          Normalize displayed TAP assertions
  -o, --comments           Show TAP comments
  -p, --parse              Show all TAP parse errors
      --poll MS            Refresh live counts every MS milliseconds
  -q, --quiet              Suppress TAP details
  -Q, --QUIET              Show the summary only
      --timer              Show per-file elapsed times
      --utf, --noutf       Use Unicode or ASCII indicators
  -v, --verbose            Show TAP output
      --width N            Set the progress display width

Configuration:
      --norc               Skip zprove's default options files
      --rc FILE            Load options from FILE
  -h, --help               Display this help and exit
`;

async function main(options, tap) {
  if (options.help) {
    process.stdout.write(verificationHelp);
    return;
  }
  if (options.clean) {
    const removedLogs = cleanLogs(options.root);
    if (options.format === 'json') console.log(JSON.stringify({ removedLogs, status: 0 }, null, 2));
    else console.log(`Removed ${removedLogs.length} zverify log file(s)`);
    return;
  }
  const selection = select(options);
  if (options.format === 'tap') tap.start(selection);
  const { selected, old, selectedDirs } = selection;
  const documents = selected.filter(path => group(path) !== 'cpp');
  const oldDocuments = old;
  const hasDocs = documents.length || oldDocuments.length || selectedDirs.length;
  const markdown = hasDocs ? (await import('./markdown.mjs')).parseMarkdown : undefined;
  const docs = hasDocs ? await import('./docs.mjs') : undefined;
  const hasSkills = [...documents, ...oldDocuments].some(path => group(path) === 'skill') ||
    selectedDirs.some(path => path.startsWith('skills/'));
  const skills = hasSkills ? (await import('./skills.mjs')).inspectSkills : undefined;
  const display = options.format === 'text' ? new VerificationDisplay(options.runOptions, selected) : undefined;
  const interrupted = () => {
    display?.cleanup();
    process.kill(process.pid, 'SIGINT');
  };
  if (display) process.once('SIGINT', interrupted);
  async function inspect() {
    const context = makeContext(options, selection, markdown);
    const sources = selected.filter(isCpp);
    if (options.apply) for (const file of sources) context.read(file);
    const prepared = await prepareCpp(context, sources,
      (files, execute) => scheduleFiles(files, options, execute), display);
    if (docs) display?.activity('Markdown links');
    const readBaseline = options.change && (path => {
      try { return git(options.root, ['show', `${options.change}:${path}`]); }
      catch { return undefined; }
    });
    const docTargets = docs?.prepareDocs(context, documents, oldDocuments, readBaseline);
    for (const file of docTargets?.referrers ?? []) prepared.tasks.set(file, { file, markdown: true });
    display?.activity();
    const order = await verifyPrepared(context, selection, options, prepared, docTargets, display);
    docs?.inspectOrganization(context, documents, selectedDirs);
    skills?.(context, documents.filter(path => group(path) === 'skill'),
      selectedDirs.filter(path => path.startsWith('skills/')));
    return { context, order, dependencies: prepared.dependencies };
  }
  try {
    await verifyAndReport();
  } finally {
    process.off('SIGINT', interrupted);
    display?.cleanup();
  }

  async function verifyAndReport() {
    let { context, order, dependencies } = await inspect();
    const changed = [];
    if (options.apply) {
      repairs(context, changed);
      if (changed.length) {
        const previous = context.errors.filter(error => error.tool === 'repair');
        ({ context, order, dependencies } = await inspect());
        context.errors.push(...previous);
        for (const file of changed) {
          if (context.findings.some(finding => finding.location.file === file && finding.edit))
            context.error(file, 'repair', 'Repair did not settle after rechecking');
        }
      }
    }
    const { findings, errors, gaps } = context;
    findings.sort((a, b) => sort(a.location.file, b.location.file) ||
      a.location.line - b.location.line || a.location.column - b.location.column || sort(a.rule, b.rule));
    const status = errors.length ? 2 : findings.some(finding => finding.status === 'proven') ? 1 : 0;
    const coverage = { selected, dependencies: [...dependencies].sort(sort), directories: selectedDirs, removed: old,
      consulted: [...context.consulted].filter(path => !selected.includes(path)).sort(sort), gaps,
      compilations: context.compilations, ast: context.cache };
    const report = { findings, errors, coverage, changed, status };
    if (options.format !== 'text') {
      if (options.format === 'json') console.log(JSON.stringify(report, null, 2));
      else tap.finish(report, order);
      for (const finding of findings.filter(item => item.status === 'proven')) console.error(findingText(finding));
      for (const error of errors) console.error(errorText(error));
    } else display.finish(report, order);
    process.exitCode = status;
  }
}

const tap = new TapReport();
// Keep the parsed output mode available even if an option fails validation.
const parsed = parseArgs({ args: process.argv.slice(2), options: cliOptions,
  allowPositionals: true, tokens: true, strict: false });
const { json, tap: rawTap, clean } = parsed.values;
const format = json === true ? 'json' : rawTap === true || (!clean && process.env.HARNESS_ACTIVE === '1') ? 'tap' : 'text';
try {
  await main(parameters(parsed, format), tap);
} catch (error) {
  console.error(`zverify: ${error.message}`);
  const report = { findings: [], errors: [{ tool: 'zverify', message: error.message }],
    coverage: { selected: [], dependencies: [], directories: [], removed: [], consulted: [], gaps: [], compilations: {}, ast: { hits: 0, misses: 0 } },
    changed: [], status: 2 };
  if (format === 'json') console.log(JSON.stringify(report));
  else if (format === 'tap') tap.finish(report);
  process.exitCode = 2;
}
