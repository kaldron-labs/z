import { spawn, spawnSync } from 'node:child_process';
import { once } from 'node:events';
import { createHash, randomUUID } from 'node:crypto';
import { closeSync, existsSync, fstatSync, openSync, mkdirSync, readdirSync, readFileSync, renameSync, rmSync, statSync,
  symlinkSync, writeFileSync } from 'node:fs';
import { basename, delimiter, dirname, join, resolve } from 'node:path';
import { StringDecoder } from 'node:string_decoder';
import { Worker } from 'node:worker_threads';
import { gzipSync, gunzipSync } from 'node:zlib';
import { isHeader } from './source.mjs';

function atomicReplace(path, write) {
  const temp = join(dirname(path), `.zverify-${randomUUID()}.tmp`);
  try {
    const result = write(temp);
    renameSync(temp, path);
    return result;
  } finally {
    rmSync(temp, { force: true });
  }
}

export function atomicWrite(path, data, options) {
  atomicReplace(path, temp => writeFileSync(temp, data, { ...options, flag: 'wx' }));
}

function run(program, args, cwd, options = {}) {
  return spawnSync(program, args, { cwd, encoding: 'utf8', maxBuffer: 32 * 1024 * 1024, ...options });
}

async function runClang(program, args, cwd, unit) {
  const child = spawn(program, args, { cwd, stdio: ['ignore', 'pipe', 'pipe'] });
  let stderr = '';
  let overflow = false;
  child.stderr.setEncoding('utf8').on('data', chunk => {
    if (overflow) return;
    if (stderr.length + chunk.length > 32 * 1024 * 1024) {
      overflow = true;
      child.kill();
    } else stderr += chunk;
  });
  const completion = once(child, 'close').then(([status, signal]) => ({ status, signal }), error => ({ error }));
  let ast;
  let projectionError;
  try {
    ast = await projectAst(child.stdout.iterator({ destroyOnReturn: false }), cwd, unit);
  } catch (error) {
    projectionError = error;
    child.stdout.resume();
  }
  const result = await completion;
  return { ...result, ast, projectionError, stdout: '', stderr,
    ...(overflow ? { error: new Error('Clang diagnostics exceeded the capture limit') } : {}) };
}

function diagnostic(result) {
  return result.error?.message || result.stderr.trim() || result.stdout.trim() ||
    `exit ${result.status ?? result.signal}`;
}

export function globalIndex(context) {
  const env = { ...process.env };
  for (const name of ['GTAGSROOT', 'GTAGSDBPATH', 'GTAGSOBJDIR', 'GTAGSOBJDIRPREFIX',
    'GTAGSLABEL', 'GTAGSLIBPATH', 'GTAGSCONF']) delete env[name];
  const invoke = (program, args) => run(program, args, context.root, { env });
  const { root } = context;
  for (const program of ['global', 'gtags', 'ctags']) {
    const result = invoke(program, ['--version']);
    if (result.status !== 0 || (program === 'ctags' && !/Universal Ctags/.test(result.stdout))) {
      context.error('', program, result.status === 0 ? 'Universal Ctags is required' : diagnostic(result));
      return;
    }
  }
  const base = context.exists('gtags.conf') ? context.read('gtags.conf').text :
    'default:\\\n\t:tc=universal-ctags@/etc/gtags/gtags.conf:\n';
  const sysconf = invoke('gtags', ['--config=sysconfdir']).stdout.trim();
  const datadir = invoke('gtags', ['--config=datadir']).stdout.trim();
  const binPrefixes = (process.env.PATH ?? '').split(delimiter)
    .filter(bin => existsSync(join(bin, process.platform === 'win32' ? 'gtags.exe' : 'gtags')))
    .map(bin => resolve(bin, '../share'));
  const installed = [process.env.GTAGSCONF, ...[sysconf, datadir, ...binPrefixes].flatMap(dir =>
    [join(dir, 'gtags.conf'), join(dir, 'gtags/gtags.conf')]), '/etc/gtags/gtags.conf']
    .find(path => path && existsSync(path) && /\buniversal-ctags[|:]/.test(readFileSync(path, 'utf8')));
  if (!installed) {
    context.error('', 'gtags', 'Cannot locate the installed GNU Global Universal Ctags configuration. Set GTAGSCONF to its path.');
    return;
  }
  const conf = join(root, '.zverify', 'gtags.conf');
  mkdirSync(dirname(conf), { recursive: true });
  const optionsDirectory = join(root, '.ctags.d');
  const rules = existsSync(optionsDirectory) ? readdirSync(optionsDirectory)
    .filter(name => name.endsWith('.ctags')).sort() : [];
  const digest = createHash('sha256');
  for (const name of rules) digest.update(name).update(readFileSync(join(optionsDirectory, name)));
  let installedConfig = readFileSync(installed, 'utf8')
    .replace(/^default:/m, 'zverify-installed-default:')
    .replace(/:ctagscom=[^:\r\n]*:/g, ':ctagscom=ctags:');
  if (process.platform === 'win32') {
    const pluginDirectory = resolve(dirname(installed), '../../lib/gtags');
    if (existsSync(join(pluginDirectory, 'universal-ctags.dll'))) {
      installedConfig = installedConfig.replace(
        ':ctagslib=$libdir/gtags/universal-ctags.la:', ':ctagslib=universal-ctags.dll:');
      env.LTDL_LIBRARY_PATH = [pluginDirectory, env.LTDL_LIBRARY_PATH].filter(Boolean).join(delimiter);
    }
  }
  const repositoryConfig = base.replaceAll('universal-ctags@/etc/gtags/gtags.conf', 'universal-ctags')
    .replace(/^[^\n]*:gtags_hook=[^\n]*\n?/gm, '')
    .replace(/\\\s*$/, '');
  const config = `# Repository Ctags options ${digest.digest('hex')}\n${repositoryConfig}\n${installedConfig}`;
  // Supply precisely the checkout files in the hook's source classes. This
  // also works when Global has no POSIX shell on native Windows.
  const list = join(root, 'gtags.files');
  const paths = context.paths.filter(path => /\.(?:h|hh|c|cc|cpp|hpp|fbs|sql)$/.test(path) &&
    !/\n/.test(path) && !/^(?:arc|tools|scripts|packaging)\//.test(path));
  const listing = paths.map(path => './' + path).join('\n') + '\n';
  if (!existsSync(list) || readFileSync(list, 'utf8') !== listing) atomicWrite(list, listing);
  const previous = existsSync(conf) && readFileSync(conf, 'utf8') === config;
  const located = invoke('global', ['-p']);
  const local = located.status === 0 && resolve(located.stdout.trim()) === root &&
    ['GTAGS', 'GRTAGS', 'GPATH'].every(name => existsSync(join(root, name)));
  const incremental = local && previous;
  try {
    if (incremental) {
      const result = invoke('global', [`--gtagsconf=${conf}`, '-u']);
      if (result.status !== 0) throw new Error(diagnostic(result));
    } else {
      atomicReplace(conf, temp => {
        writeFileSync(temp, config, { flag: 'wx' });
        const result = invoke('gtags', [`--gtagsconf=${temp}`, '-f', list]);
        if (result.status !== 0) throw new Error(diagnostic(result));
      });
    }
  } catch (error) {
    context.error('', incremental ? 'global' : 'gtags', error.message);
    return;
  }
  const indexed = invoke('global', ['-P']);
  if (indexed.status !== 0) {
    context.error('', 'global', diagnostic(indexed));
    return;
  }
  const cache = new Map();
  return {
    paths: new Set(indexed.stdout.trimEnd().split(/\r?\n/).map(path => path.replaceAll('\\', '/'))),
    query(symbol, reference = false) {
      const key = `${reference}:${symbol}`;
      if (!cache.has(key)) {
        const hits = invoke('global', [reference ? '-rx' : '-dx', '--result=grep', '--', symbol]);
        if (hits.status !== 0 && hits.status !== 1)
          context.error('', 'global', diagnostic(hits));
        cache.set(key, hits.stdout.split(/\r?\n/).flatMap(line => {
          const match = /^(.*?):(\d+):(.*)$/.exec(line);
          return match ? [{ file: match[1].replaceAll('\\', '/').replace(/^\.\//, ''), line: Number(match[2]), text: match[3] }] : [];
        }));
      }
      return cache.get(key);
    }
  };
}

function includeView(context) {
  const view = join(context.root, '.zverify', 'include', 'zof');
  mkdirSync(view, { recursive: true });
  const mapping = {};
  for (const path of context.cppPaths) {
    if (!/^[^/]+\/src\/[^/]+$/.test(path) || !isHeader(path)) continue;
    const name = basename(path);
    if (!Object.hasOwn(mapping, name)) mapping[name] = path;
  }
  // A separate immutable view keeps simultaneous contexts from changing
  // another parse's header resolution.
  const key = createHash('sha256').update(JSON.stringify(mapping)).digest('hex').slice(0, 24);
  const directory = join(dirname(view), key);
  const zof = join(directory, 'zof');
  mkdirSync(zof, { recursive: true });
  for (const [name, path] of Object.entries(mapping)) {
    const destination = join(zof, name);
    if (existsSync(destination)) continue;
    try {
      symlinkSync(join(context.root, path), destination, 'file');
    } catch (error) {
      if (error.code === 'EEXIST') continue;
      if (!['EPERM', 'EACCES', 'ENOTSUP'].includes(error.code)) throw error;
      // Windows without symlink privilege can use an include forwarding file.
      const target = join(context.root, path).replaceAll('\\', '/');
      atomicWrite(destination, `#include "${target}"\n`);
    }
  }
  const inputs = ['VERSION', 'zu/src/ZVersion.hh.in', 'zu/src/ZBuildConfig.hh.in']
    .filter(path => context.exists(path));
  const version = inputs.includes('VERSION') ? context.read('VERSION').text.trim().split('.') : [0, 0, 0];
  const vars = {
    Z_VMAJOR: version[0], Z_VMINOR: version[1], Z_VPATCH: version[2],
    ZBuildDebug: 0, ZiMultiplexFilter: 0, ZquicQlog: 0
  };
  for (const path of inputs.filter(path => path.endsWith('.in'))) {
    const text = context.read(path).text.replace(/@(\w+)@/g, (match, variable) => vars[variable] ?? match);
    const destination = join(zof, basename(path, '.in'));
    if (!existsSync(destination) || readFileSync(destination, 'utf8') !== text)
      atomicWrite(destination, text);
  }
  return { directory, mapping, inputs };
}

function dependencyPaths(makefile) {
  // We set a fixed target name. Clang escapes spaces and #, doubles $, and
  // uses backslash/newline for physical line continuation.
  const body = makefile.replace(/^zverify:\s*/, '').replace(/\\\r?\n/g, '');
  return (body.match(/(?:\\[ #\\]|\$\$|[^\s])+/g) ?? [])
      .map(path => path.replace(/\\([ #\\])/g, '$1').replaceAll('$$', '$'));
}

function stamp(path) {
  const info = statSync(path, { bigint: true, throwIfNoEntry: false });
  return info && [info.mtimeNs.toString(), info.size.toString()];
}

function entryId(info) {
  // Bind the preparation data to the AST file across atomic replacements.
  return [info.dev, info.ino, info.mtimeNs, info.size].join(':');
}

function readCache(reader) {
  try {
    return reader();
  } catch (error) {
    // Interrupted, obsolete, or corrupted entries are disposable.
    if (!(error instanceof SyntaxError) && !['Z_DATA_ERROR', 'Z_BUF_ERROR', 'ENOENT'].includes(error.code))
      throw error;
  }
}

function validDependencies(dependencies) {
  return Array.isArray(dependencies) && dependencies.every(([path, time, size]) => {
    const value = stamp(path);
    return value && value[0] === time && value[1] === size;
  });
}

// Clang can dump gigabytes of system and instantiated declarations for a
// single source file. Decode one top-level subtree at a time and retain the
// checkout's authored nodes and their binding IDs.
async function projectAst(stream, root, unit) {
  const decoder = new StringDecoder('utf8');
  const ast = { kind: 'TranslationUnitDecl', inner: [] };
  let incoming = '';
  let parts = [];
  let started = false;
  let current = unit;
  const prefix = root.replaceAll('\\', '/') + '/';
  const authoredPaths = new Map();

  function authoredPath(path) {
    if (!authoredPaths.has(path)) authoredPaths.set(path, path.replaceAll('\\', '/').startsWith(prefix));
    return authoredPaths.get(path);
  }

  function locate(site) {
    if (!site) return;
    if (site.spellingLoc) locate(site.spellingLoc);
    if (site.expansionLoc) return locate(site.expansionLoc);
    if (site.file) current = site.file;
    return site.offset === undefined ? undefined : current;
  }
  function prune(node, surrounding) {
    const named = locate(node.loc);
    const start = locate(node.range?.begin);
    locate(node.range?.end);
    const path = named ?? start;
    const authored = path === undefined ? surrounding : authoredPath(path);
    if (node.inner) {
      node.inner = node.inner.filter(child => prune(child, authored));
      if (!node.inner.length) delete node.inner;
    }
    if (!authored && !node.inner?.length) return false;
    const site = node.loc?.expansionLoc ?? node.loc ?? node.range?.begin?.expansionLoc ?? node.range?.begin;
    // The original dump elides file names based on prior visits, including
    // visits to discarded subtrees. Restore the context of each kept node.
    if (site?.offset !== undefined && !site.file) site.file = named ?? start;
    return true;
  }

  function consume() {
    const text = parts.join('');
    parts = [];
    const node = JSON.parse(text);
    if (prune(node)) ast.inner.push(node);
  }
  for await (const buffer of stream) {
    incoming += decoder.write(buffer);
    if (!started) {
      const start = incoming.indexOf('\n    {');
      if (start < 0) continue;
      started = true;
      incoming = incoming.slice(start + 1);
    }
    const boundary = /\n {4}}(?=,?\n)/g;
    let next;
    let used = 0;
    while ((next = boundary.exec(incoming))) {
      parts.push(incoming.slice(used, next.index + next[0].length));
      consume();
      used = next.index + next[0].length;
      if (incoming[used] === ',') used++;
    }
    incoming = incoming.slice(used);
    if (incoming.length > 24) {
      // Leave enough input to recognize a boundary split across reads.
      parts.push(incoming.slice(0, -24));
      incoming = incoming.slice(-24);
    }
  }
  const tail = (parts.join('') + incoming + decoder.end()).trim();
  if (started && !/^]\s*}$/.test(tail)) throw new Error('Incomplete Clang JSON AST');
  return ast;
}

function savePreparation(entry, manifest, id, dependencies, summary) {
  atomicWrite(manifest, JSON.stringify({ id, dependencies, summary }));
  return { entry, dependencies, summary };
}

export async function buildAst({ root, clang, args, cache, file, header, inputs, entry, manifest, logfile }, summarize) {
  const depfile = join(cache, randomUUID() + '.d');
  try {
    const unit = join(root, file);
    const result = await runClang(clang, [...args, '-MD', '-MF', depfile, '-MT', 'zverify',
      '-Xclang', '-ast-dump=json', ...(header ? ['-x', 'c++-header'] : []), unit], root, unit);
    if (result.status !== 0 || result.error) {
      const detail = diagnostic(result);
      atomicWrite(logfile, detail + '\n');
      return { failure: detail };
    }
    if (result.projectionError) throw result.projectionError;
    const paths = new Set([unit, ...inputs.map(path => join(root, path)),
      ...dependencyPaths(readFileSync(depfile, 'utf8')).map(path => resolve(root, path))]);
    const dependencies = [...paths].map(path => {
      const value = stamp(path);
      if (!value) throw new Error(`Clang dependency disappeared during analysis: ${path}`);
      return [path, ...value];
    });
    const { ast } = result;
    const id = atomicReplace(entry, temp => {
      writeFileSync(temp, gzipSync(JSON.stringify({ dependencies, ast }), { level: 1 }), { flag: 'wx' });
      return entryId(statSync(temp, { bigint: true }));
    });
    rmSync(logfile, { force: true });
    return savePreparation(entry, manifest, id, dependencies, summarize(ast));
  } finally {
    rmSync(depfile, { force: true });
  }
}

export function clangCache(context, summarize) {
  const { root } = context;
  const clang = process.env.ZVERIFY_CLANG || 'clang++';
  const probe = run(clang, ['--version'], root);
  if (probe.status !== 0) {
    context.error('', clang, diagnostic(probe));
    return;
  }
  const { directory, mapping, inputs } = includeView(context);
  const cache = join(root, '.zverify', 'ast');
  mkdirSync(cache, { recursive: true });
  const args = ['-std=gnu++23', '-fsyntax-only', '-fno-color-diagnostics', '-fconstexpr-steps=10000000',
    '-Wno-unknown-warning-option', '-D_REENTRANT', '-D_GNU_SOURCE', '-I', directory, '-I', join(directory, 'zof'),
    ...(process.platform === 'win32' ? ['-DUNICODE'] : []), ...context.clangArgs];
  const fingerprint = [4, probe.stdout, args, mapping];
  return async (file, header, generate) => {
    const key = createHash('sha256').update(JSON.stringify([file, header, fingerprint])).digest('hex');
    const entry = join(cache, key + '.json.gz');
    const manifest = join(cache, key + '.prep.json');
    if (existsSync(entry)) {
      const cached = readCache(() => {
        const descriptor = openSync(entry, 'r');
        try {
          const id = entryId(fstatSync(descriptor, { bigint: true }));
          const preparation = readCache(() => JSON.parse(readFileSync(manifest, 'utf8')));
          if (preparation?.id === id && preparation.summary)
            return validDependencies(preparation.dependencies) ? { ...preparation, entry } : undefined;
          // Reuse existing ASTs when their preparation data is absent.
          const { dependencies, ast } = JSON.parse(gunzipSync(readFileSync(descriptor)));
          if (ast && validDependencies(dependencies))
            return savePreparation(entry, manifest, id, dependencies, summarize(ast));
        } finally {
          closeSync(descriptor);
        }
      });
      if (cached) {
        context.cache.hits++;
        return cached;
      }
    }
    generate();
    context.cache.misses++;
    const logfile = join(cache, key + '.log');
    const worker = new Worker(new URL('./ast-worker.mjs', import.meta.url), { workerData: {
      root, clang, args, cache, file, header, inputs, entry, manifest, logfile, cppSet: context.cppSet
    } });
    const result = await new Promise((resolve, reject) => {
      let result;
      worker.once('message', value => { result = value; });
      worker.once('error', reject);
      worker.once('exit', code => {
        if (code === 0 && result) resolve(result);
        else reject(new Error(`AST worker exited before returning a result (status ${code})`));
      });
    });
    if (!result.failure) return result;
    context.error(file, clang, result.failure, logfile);
  };
}

export function readAst(entry) {
  return JSON.parse(gunzipSync(readFileSync(entry))).ast;
}
