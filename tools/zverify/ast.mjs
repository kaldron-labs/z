import { spawn, spawnSync } from 'node:child_process';
import { once } from 'node:events';
import { createHash, randomUUID } from 'node:crypto';
import { closeSync, existsSync, fstatSync, openSync, mkdirSync, readdirSync, readFileSync, renameSync, rmSync, statSync,
  symlinkSync, writeFileSync } from 'node:fs';
import { basename, delimiter, dirname, isAbsolute, join, resolve } from 'node:path';
import { StringDecoder } from 'node:string_decoder';
import { cachedDataVersionTag, deserialize, serialize } from 'node:v8';
import { Worker } from 'node:worker_threads';
import { gzipSync, gunzipSync } from 'node:zlib';
import { compilationDatabase } from './compilation.mjs';
import { isHeader, isPacketBackend } from './source.mjs';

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

async function runClang(program, args, cwd, unit, root) {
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
    ast = await projectAst(child.stdout.iterator({ destroyOnReturn: false }), root, unit, cwd);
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
  return {
    query(symbol) {
      const hits = invoke('global', ['-dx', '--result=grep', '--', symbol]);
      if (hits.status !== 0 && hits.status !== 1)
        context.error('', 'global', diagnostic(hits));
      return hits.stdout.split(/\r?\n/).flatMap(line => {
        const match = /^(.*?):(\d+):(.*)$/.exec(line);
        return match ? [{ file: match[1].replaceAll('\\', '/').replace(/^\.\//, ''), line: Number(match[2]), text: match[3] }] : [];
      });
    }
  };
}

function includeView(context, packetBackends = false) {
  const view = join(context.root, '.zverify', 'include', 'zof');
  mkdirSync(view, { recursive: true });
  const mapping = {};
  for (const path of context.cppPaths) {
    if (!isHeader(path)) continue;
    const [module, role, name, ...rest] = path.split('/');
    if (!name || rest.length || (role !== 'src' && !(packetBackends && isPacketBackend(module, role))))
      continue;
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

// Clang can emit gigabytes of declarations under a single namespace or
// template. Read each node's metadata separately from its `inner` array so
// even a large subtree never has to fit in one JavaScript string.
export async function projectAst(stream, root, unit, cwd = root) {
  const decoder = new StringDecoder('utf8');
  const ast = { kind: 'TranslationUnitDecl', inner: [] };
  const stack = [];
  const prefix = root.replaceAll('\\', '/') + '/';
  const authoredPaths = new Map();
  let current = unit;
  let carry = '';
  let rootEnded = false;

  function locate(site) {
    if (!site) return;
    if (site.spellingLoc) locate(site.spellingLoc);
    if (site.expansionLoc) return locate(site.expansionLoc);
    if (site.file) {
      current = isAbsolute(site.file) ? site.file : resolve(cwd, site.file);
      site.file = current;
    }
    return site.offset === undefined ? undefined : current;
  }

  function origin(node, surrounding) {
    const named = locate(node.loc);
    const start = locate(node.range?.begin);
    locate(node.range?.end);
    const file = named ?? start;
    // Clang elides file names based on its traversal, even for nodes we drop.
    const site = node.loc?.expansionLoc ?? node.loc ?? node.range?.begin?.expansionLoc ?? node.range?.begin;
    if (site?.offset !== undefined && !site.file) site.file = file;
    if (file === undefined) return surrounding;
    if (!authoredPaths.has(file))
      authoredPaths.set(file, file.replaceAll('\\', '/').startsWith(prefix));
    return authoredPaths.get(file);
  }

  function add(node) {
    const parent = stack.at(-1);
    if (parent) parent.children.push(node);
    else ast.inner.push(node);
  }

  function line(text) {
    if (text.endsWith('\r')) text = text.slice(0, -1);
    const frame = stack.at(-1);
    if (!frame || (frame.children && !frame.closed)) {
      const depth = frame ? frame.depth + 4 : 4;
      const token = text.slice(depth);
      if (token === '{') {
        stack.push({ depth, parts: [text], parent: frame });
      } else if (token === '{}' || token === '{},') {
        // Clang uses an empty object for an absent positional child.
        if (frame?.authored) add({});
      } else if (frame && (text.slice(depth - 2) === ']' || text.slice(depth - 2) === '],')) {
        frame.closed = true;
      } else if (!frame && text === '}') {
        rootEnded = true;
      }
      return;
    }
    const pos = frame.depth;
    if (!frame.closed && text.slice(pos + 2) === '"inner": [') {
      // Resolve this node's location before reading its children.
      const header = frame.parts.join('\n').trimEnd().replace(/,$/, '');
      frame.node = JSON.parse(header + '\n}');
      frame.authored = origin(frame.node, frame.parent?.authored);
      frame.parts = [];
      frame.children = [];
      return;
    }
    if (text[pos] !== '}' || text.length > pos + 2) {
      frame.parts.push(text);
      return;
    }
    stack.pop();
    if (!frame.node) {
      frame.node = JSON.parse(frame.parts.join('\n') + '\n}');
      if (origin(frame.node, frame.parent?.authored)) add(frame.node);
      return;
    }
    if (frame.parts.length) {
      const suffix = JSON.parse('{' + frame.parts.join('\n') + '}');
      Object.assign(frame.node, suffix);
    }
    if (frame.children.length) frame.node.inner = frame.children;
    if (frame.authored || frame.children.length) add(frame.node);
  }

  for await (const buffer of stream) {
    const data = carry + decoder.write(buffer);
    let start = 0;
    for (;;) {
      const end = data.indexOf('\n', start);
      if (end < 0) break;
      line(data.slice(start, end));
      start = end + 1;
    }
    carry = data.slice(start);
  }
  carry += decoder.end();
  if (carry) line(carry);
  if (!rootEnded || stack.length) throw new Error('Incomplete Clang JSON AST');
  return ast;
}

function savePreparation(entry, manifest, id, dependencies, summary) {
  atomicWrite(manifest, JSON.stringify({ id, dependencies, summary }));
  return { entry, dependencies, summary };
}

export function writeAstGzip(path, bytes, chunkSize = 64 * 1024 * 1024) {
  const descriptor = openSync(path, 'wx');
  try {
    // Node's synchronous zlib binding accepts input lengths as uint32.
    // Independent gzip members keep each call within that limit.
    for (let offset = 0; offset < bytes.length; offset += chunkSize) {
      const chunk = bytes.subarray(offset, offset + chunkSize);
      writeFileSync(descriptor, gzipSync(chunk, { level: 1 }));
    }
  } finally {
    closeSync(descriptor);
  }
}

export async function buildAst({ root, cwd = root, clang, args, cache, file, header, inputs, entry, manifest, logfile }, summarize) {
  const depfile = join(cache, randomUUID() + '.d');
  try {
    const unit = join(root, file);
    const result = await runClang(clang, [...args, '-MD', '-MF', depfile, '-MT', 'zverify',
      '-Xclang', '-ast-dump=json', ...(header ? ['-x', 'c++-header'] : []), unit], cwd, unit, root);
    if (result.status !== 0 || result.error) {
      const detail = diagnostic(result);
      atomicWrite(logfile, detail + '\n');
      return { failure: detail };
    }
    if (result.projectionError) throw result.projectionError;
    const paths = new Set([unit, ...inputs.map(path => join(root, path)),
      ...dependencyPaths(readFileSync(depfile, 'utf8')).map(path => resolve(cwd, path))]);
    const dependencies = [...paths].map(path => {
      const value = stamp(path);
      if (!value) throw new Error(`Clang dependency disappeared during analysis: ${path}`);
      return [path, ...value];
    });
    const { ast } = result;
    const id = atomicReplace(entry, temp => {
      writeAstGzip(temp, serialize({ dependencies, ast }));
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
  const standardView = includeView(context);
  let packetView;
  const cache = join(root, '.zverify', 'ast');
  mkdirSync(cache, { recursive: true });
  const database = context.compileCommands && compilationDatabase(resolve(root, context.compileCommands));
  const standalone = ['-std=gnu++23', '-fsyntax-only', '-fno-color-diagnostics', '-fconstexpr-steps=10000000',
    '-Wno-unknown-warning-option', '-D_REENTRANT', '-D_GNU_SOURCE'];
  return (file, header) => {
    const recorded = database?.command(join(root, file));
    const { directory, mapping, inputs } = !recorded && file.startsWith('zpkt/')
      ? (packetView ??= includeView(context, true)) : standardView;
    const baseArgs = recorded ? [...recorded.args, '-fsyntax-only', '-fno-color-diagnostics'] :
      [...standalone, '-I', directory, '-I', join(directory, 'zof'),
        ...(process.platform === 'win32' ? ['-DUNICODE'] : [])];
    const args = [...baseArgs, ...context.clangArgs];
    context.compilations[file] = {
      source: recorded ? 'recorded' : 'standalone',
      ...(database && { database: database.path }),
      overrides: context.clangArgs,
      ...(recorded && { directory: recorded.directory, arguments: recorded.args })
    };
    const fingerprint = [5, cachedDataVersionTag(), probe.stdout, args, mapping, ...(recorded ? [recorded.directory] : [])];
    const key = createHash('sha256').update(JSON.stringify([file, header, fingerprint])).digest('hex');
    const entry = join(cache, key + '.ast.gz');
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
          const { dependencies, ast } = decodeAst(readFileSync(descriptor));
          if (ast && validDependencies(dependencies))
            return savePreparation(entry, manifest, id, dependencies, summarize(ast));
        } finally {
          closeSync(descriptor);
        }
      });
      if (cached) {
        context.cache.hits++;
        return { cached };
      }
    }
    const logfile = join(cache, key + '.log');
    return { generate: () => runAstWorker(context, {
      root, cwd: recorded?.directory, clang, args, cache, file, header, inputs, entry, manifest, logfile, cppSet: context.cppSet
    }) };
  };
}

async function runAstWorker(context, workerData) {
  context.cache.misses++;
  const worker = new Worker(new URL('./ast-worker.mjs', import.meta.url), { workerData });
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
  const { file, clang, logfile } = workerData;
  context.error(file, clang, result.failure, logfile);
}

function decodeAst(bytes) {
  const data = gunzipSync(bytes);
  try {
    return deserialize(data);
  } catch (error) {
    throw new SyntaxError('Invalid serialized AST', { cause: error });
  }
}

export function readAst(entry) {
  return decodeAst(readFileSync(entry)).ast;
}
