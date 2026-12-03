import { createHash } from 'node:crypto';
import { existsSync, readFileSync, statSync } from 'node:fs';
import { basename, join, relative, sep } from 'node:path';
import { TextDecoder } from 'node:util';
import { checks, directiveState } from './directives.mjs';
import { cppText, isCpp, isHeader } from './source.mjs';

export const slash = path => process.platform === 'win32' ? path.split(sep).join('/') : path;
export const digest = buffer => createHash('sha256').update(buffer).digest('hex');

export function makeContext(options, selection, markdown) {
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
      context.record({ rule, guideline, ...(severity ? { severity } : {}), status, location, evidence,
        related, ...(edit ? { edit } : {}) });
    },
    record(finding) {
      const key = JSON.stringify([finding.rule, finding.location, finding.evidence]);
      if (reported.has(key)) return;
      reported.add(key);
      findings.push(finding);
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
