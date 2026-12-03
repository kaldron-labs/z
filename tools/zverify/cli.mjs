#!/usr/bin/env node
import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { existsSync, lstatSync, readFileSync, readdirSync, realpathSync, statSync,
  unlinkSync } from 'node:fs';
import { basename, isAbsolute, join, relative, resolve, sep } from 'node:path';
import { parseArgs, TextDecoder } from 'node:util';
import { atomicWrite } from './ast.mjs';
import { inspectCpp } from './cpp.mjs';
import { checks, directiveState } from './directives.mjs';
import { cppText, isCpp, isHeader } from './source.mjs';

const windows = process.platform === 'win32';
const slash = path => windows ? path.split(sep).join('/') : path;
const sort = (a, b) => a < b ? -1 : a === b ? 0 : 1;
const excluded = /(?:^|\/)(?:\.[^/]+|node_modules|build(?:-[^/]+)?|cmake-build-[^/]+|CMakeFiles|Testing|deps|review_context)(?:\/|$)/;
const outside = path => path === '..' || path.startsWith('../') || isAbsolute(path);
const within = (path, limit) => !limit || path === limit || path.startsWith(limit + '/');
const digest = buffer => createHash('sha256').update(buffer).digest('hex');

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

function parameters() {
  const { values, positionals } = parseArgs({
    allowPositionals: true,
    args: process.argv.slice(2),
    options: {
      root: { type: 'string' },
      module: { type: 'string', multiple: true }, change: { type: 'string' },
      'clang-arg': { type: 'string', multiple: true }, json: { type: 'boolean' },
      apply: { type: 'boolean' }, clean: { type: 'boolean' }, help: { type: 'boolean', short: 'h' }
    }
  });
  if (values.help) return values;
  if (values.clean && (positionals.length || values.module || values.change !== undefined ||
      values['clang-arg'] || values.apply))
    throw new Error('--clean can only be combined with --root and --json');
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
  return { ...values, root, limits, modules, clangArgs };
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

function makeContext(options, selection, markdown) {
  const { root } = options;
  const { paths, directories, selected, old, selectedDirs } = selection;
  const findings = [];
  const errors = [];
  const gaps = [];
  const consulted = new Set();
  const files = new Map();
  const cppPaths = paths.filter(isCpp);
  const cppNames = new Map();
  const headerPaths = new Map();
  for (const file of cppPaths) {
    const key = file.toLowerCase();
    const names = cppNames.get(key) ?? [];
    names.push(file);
    cppNames.set(key, names);
    if (isHeader(file) && /^z[^/]+\/src\/[^/]+$/.test(file)) headerPaths.set(basename(file), file);
  }
  const reported = new Set();
  const context = {
    root, paths, directories, selected, old, selectedDirs, cppPaths, cppSet: new Set(cppPaths), cppNames, headerPaths,
    clangArgs: options.clangArgs, consulted, findings, errors, gaps, cache: { hits: 0, misses: 0 },
    exists(file) {
      return existsSync(join(root, file));
    },
    read(file) {
      if (!files.has(file)) {
        const path = join(root, file);
        const bytes = readFileSync(path);
        // Keep the BOM when present so offsets and edits preserve the encoding.
        const text = new TextDecoder('utf-8', { fatal: true, ignoreBOM: true }).decode(bytes);
        const source = {
          text, digest: digest(bytes), ascii: bytes.length === text.length, lineStarts: [0], byteOffsets: new Map(),
          get cpp() { return this.cppValue ??= cppText(text); },
          get markdown() { return this.mdValue ??= markdown(text); },
          get enabled() {
            return this.directiveValue ??= directiveState(isCpp(file) ? this.cpp.comments :
              /\.md$/i.test(file) && markdown ? this.markdown.comments : []);
          }
        };
        for (const line of text.matchAll(/\n/g)) source.lineStarts.push(line.index + 1);
        files.set(file, source);
      }
      consulted.add(file);
      return files.get(file);
    },
    offset(file, bytes) {
      const source = context.read(file);
      if (source.ascii) return bytes;
      if (!source.byteBuffer) source.byteBuffer = Buffer.from(source.text);
      if (!source.byteOffsets.has(bytes))
        source.byteOffsets.set(bytes, source.byteBuffer.subarray(0, bytes).toString('utf8').length);
      return source.byteOffsets.get(bytes);
    },
    location(file, offset) {
      if (!context.exists(file) || !statSync(join(root, file)).isFile()) return { file, line: 1, column: 1 };
      const starts = context.read(file).lineStarts;
      let low = 0;
      let high = starts.length;
      while (low < high) {
        const middle = (low + high) >>> 1;
        if (starts[middle] <= offset) low = middle + 1;
        else high = middle;
      }
      return { file, line: low, column: offset - starts[low - 1] + 1 };
    },
    find(rule, file, offset, guideline, evidence, {
      status = 'proven', severity, related = [], edit
    } = {}) {
      if (!checks.has(rule)) throw new Error(`Unknown check ${rule}`);
      if (context.exists(file) && statSync(join(root, file)).isFile() && !context.read(file).enabled(rule, offset))
        return;
      const location = context.location(file, offset);
      const key = JSON.stringify([rule, location, evidence]);
      if (reported.has(key)) return;
      reported.add(key);
      findings.push({ rule, guideline, ...(severity ? { severity } : {}), status, location, evidence,
        related, ...(edit ? { edit } : {}) });
    },
    error(file, tool, message, log) {
      errors.push({ file, tool, message, ...(log ? { log: slash(relative(root, log)) } : {}) });
    },
    gap(file, reason) {
      gaps.push({ file, reason });
    }
  };
  return context;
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

async function main() {
  const options = parameters();
  if (options.help) {
    console.log('Usage: zverify [--root CHECKOUT] [--change BASE] [--module ZMODULE]\n' +
      '               [--clang-arg=ARG] [--json] [--apply] [PATH ...]\n' +
      '       zverify --clean [--root CHECKOUT] [--json]\n' +
      'Pass files or directories as target paths. Relative paths use the selected checkout.\n' +
      'Use --clean to remove previous logs from .zverify.');
    return;
  }
  if (options.clean) {
    const removedLogs = cleanLogs(options.root);
    if (options.json) console.log(JSON.stringify({ removedLogs, status: 0 }, null, 2));
    else console.log(`Removed ${removedLogs.length} zverify log file(s)`);
    return;
  }
  const selection = select(options);
  const { selected, old, selectedDirs } = selection;
  const documents = selected.filter(path => group(path) !== 'cpp');
  const oldDocuments = old;
  const hasDocs = documents.length || oldDocuments.length || selectedDirs.length;
  const markdown = hasDocs ? (await import('./markdown.mjs')).parseMarkdown : undefined;
  const docs = hasDocs ? (await import('./docs.mjs')).inspectDocs : undefined;
  const hasSkills = [...documents, ...oldDocuments].some(path => group(path) === 'skill') ||
    selectedDirs.some(path => path.startsWith('skills/'));
  const skills = hasSkills ? (await import('./skills.mjs')).inspectSkills : undefined;
  function inspect() {
    const context = makeContext(options, selection, markdown);
    inspectCpp(context, selected.filter(isCpp), old.filter(isCpp));
    docs?.(context, documents, oldDocuments, selectedDirs);
    skills?.(context, documents.filter(path => group(path) === 'skill'),
      selectedDirs.filter(path => path.startsWith('skills/')));
    return context;
  }
  let context = inspect();
  const changed = [];
  if (options.apply) {
    repairs(context, changed);
    if (changed.length) {
      const previous = context.errors.filter(error => error.tool === 'repair');
      context = inspect();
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
  const coverage = { selected, directories: selectedDirs, removed: old,
    consulted: [...context.consulted].filter(path => !selected.includes(path)).sort(sort), gaps,
    ast: context.cache };
  if (options.json) console.log(JSON.stringify({ findings, errors, coverage, changed, status }, null, 2));
  else {
    for (const finding of findings.filter(item => item.status !== 'proven'))
      console.log(format(finding));
    for (const gap of gaps) console.log(`${gap.file}: coverage: ${gap.reason}`);
    console.log(`Checked ${selected.length} file(s), consulted ${coverage.consulted.length}, ${findings.length} finding(s)`);
  }
  for (const finding of findings.filter(item => item.status === 'proven')) console.error(format(finding));
  for (const error of errors)
    console.error(`${error.file ? error.file + ': ' : ''}${error.tool}: ${error.message}${error.log ? '\nLog: ' + error.log : ''}`);
  if (changed.length && !options.json) console.log(`Repaired ${changed.join(', ')}`);
  process.exitCode = status;
}

function format({ rule, guideline, location, evidence, related, status, severity, edit }) {
  return `${location.file}:${location.line}:${location.column}: ${rule}: ${evidence} [${severity ? severity + ', ' : ''}${status}, ${guideline}]` +
    (edit ? `\n  replace ${JSON.stringify(edit.expected)} with ${JSON.stringify(edit.replacement)}` : '') +
    related.map(site => `\n  related ${site.file}:${site.line}:${site.column}`).join('');
}

try {
  await main();
} catch (error) {
  console.error(`zverify: ${error.message}`);
  if (process.argv.includes('--json'))
    console.log(JSON.stringify({ findings: [], errors: [{ tool: 'zverify', message: error.message }],
      coverage: { selected: [], directories: [], removed: [], consulted: [], gaps: [], ast: { hits: 0, misses: 0 } },
      changed: [], status: 2 }));
  process.exitCode = 2;
}
