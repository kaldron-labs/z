import { existsSync, realpathSync } from 'node:fs';
import { isAbsolute, relative, resolve } from 'node:path';
import { clangCache, globalIndex, readAst } from './ast.mjs';
import { inspectSource, isHeader } from './source.mjs';

const naming = 'docs/style.md#length-and-abbreviations';
const language = 'docs/cpp.md#core-language';
const shape = 'docs/style.md#class-and-struct-shape';
const constraints = 'docs/cpp.md#static-polymorphism-and-constraints';
const sfinaeHelpers = new Map([
  ['ZuIfT', 'ZuIfT_'], ['ZuMutable', 'ZuMutable_'],
  ['MatchRef', 'MatchRef_'], ['MatchOtherRef', 'MatchOtherRef_'],
  ['MatchZuPtr', 'MatchZuPtr_'], ['MatchOtherPtr', 'MatchOtherPtr_'],
  ['ZuBox_MatchCharPtr', 'ZuBox_MatchCharPtr_']
]);
const lifetime = 'docs/io.md#lifetime';
const storage = 'docs/framework.md#storage-and-lifetime';
const callbacks = 'docs/framework.md#callbacks';
const control = 'skills/audit/references/control-flow.md';
const memory = 'skills/audit/references/memory.md';
const children = node => node?.inner ?? [];
const type = node => node?.type?.desugaredQualType ?? node?.type?.qualType ?? '';
const multiplexerType = /^(?:(?:const|volatile|class|struct)\s+)*(?:::)?ZiMultiplex(?:\s*\[\d*\])*$/;
// Clang can spell a deduced array reference as T &[N].
const reference = value => /\(&&?\)|&\s*(?:\[[^\]]*\]\s*)*$/.test(value);
const span = value =>
  /^(?:(?:const|volatile|struct|class)\s+)*(?:::)?(?:\w+::)*ZuSpan\s*</.test(value);
function captureMode(field) {
  const name = type(field);
  if (reference(name)) return 'object';
  if (/\*\s*(?:const)?\s*$/.test(name)) return 'pointer';
  if (span(name)) return 'view';
}
const functions = /^(?:Function|CXXMethod|CXXConstructor|CXXDestructor|CXXConversion)Decl$/;
const records = /^(?:CXXRecordDecl|RecordDecl|ClassTemplateSpecializationDecl)$/;
const callKinds = /^(?:CallExpr|CXXMemberCallExpr|CXXOperatorCallExpr)$/;
const loops = /^(?:ForStmt|CXXForRangeStmt|WhileStmt|DoStmt)$/;
const transparent = /^(?:ParenExpr|ImplicitCastExpr|CXXBindTemporaryExpr|MaterializeTemporaryExpr|ExprWithCleanups|ConstantExpr|CXXFunctionalCastExpr)$/;
const nonRuntimeParents = new Set([
  'ConstantExpr', 'StaticAssertDecl', 'EnumConstantDecl', 'RequiresExpr', 'DecltypeType',
  'CXXNoexceptExpr', 'TypeTraitExpr', 'UnaryExprOrTypeTraitExpr', 'CXXTypeidExpr'
]);

function *walk(node) {
  if (!node) return;
  yield node;
  for (const child of children(node)) yield* walk(child);
}

function unwrap(node) {
  while (node && transparent.test(node.kind) && children(node).length === 1) [node] = node.inner;
  return node;
}

function suffixAdvice(name) {
  return name.endsWith('__') ? '. Shorten the stem and preserve the trailing underscores' : '';
}

function repeats(node) {
  if (!loops.test(node.kind)) return false;
  if (node.kind !== 'DoStmt') return true;
  // A do statement with a false literal condition runs its body only once.
  const condition = unwrap(children(node).at(-1));
  return !(condition?.kind === 'IntegerLiteral' && condition.value === '0') &&
    !(condition?.kind === 'CXXBoolLiteralExpr' && condition.value === false);
}

function aliasApplication(node) {
  while (node?.kind === 'ElaboratedType') [node] = children(node);
  if (node?.kind === 'TemplateSpecializationType' && node.isAlias) return node;
}

function argumentType(node) {
  while (node?.kind === 'SubstTemplateTypeParmType') [node] = children(node);
  return node;
}

function forwardsSfinaeResult(alias, result) {
  for (let expr = aliasApplication(children(alias)[0]); expr;
    expr = aliasApplication(children(expr).at(-1))) {
    if (expr.templateName !== 'ZuIfT') continue;
    const args = children(expr).filter(child => child.kind === 'TemplateArgument');
    return args.length === 2 && argumentType(children(args[1])[0])?.decl?.id === result.id;
  }
  // These Z wrappers project a conditional helper's member type.
  const helper = sfinaeHelpers.get(alias.name);
  const spelling = alias.type?.qualType.replace(/^typename\s+/, '');
  return helper && spelling?.startsWith(`${helper}<`) && spelling.endsWith('>::T');
}

function booleanPredicate(expression, boolParams) {
  // A call or construction probe can depend on well-formedness alone. Start
  // with Boolean template parameters and the Z traits used as predicates.
  const test = expression.trim();
  if (boolParams.has(test)) return true;
  const trait = '(?:ZuIsSame|ZuIsBase|ZuIsConvertible|ZuIsConstructible|ZuIsConst|ZuIsVolatile)';
  const operand = `!?(?:${trait})<[\\w: ,&*]+>\\s*\\{\\s*\\}`;
  return new RegExp(`^(?:${operand}|\\(\\s*${operand}\\s*(?:&&|\\|\\|)\\s*\\.\\.\\.\\s*\\))$`).test(test);
}

function redundantSfinaeProbe(expression) {
  const gate = /^(?:::)?ZuIfT<(.*),\s*int>\s*(?:\{\}|\(\))$/.exec(expression.trim());
  if (!gate) return false;
  // Ignore grouped expressions before checking the outer template argument.
  // A cast or comma expression following the gate would change the probe.
  let condition = gate[1];
  for (;;) {
    const reduced = condition.replace(/\([^()[\]{}]*\)|\[[^()[\]{}]*\]|\{[^()[\]{}]*\}/g, '');
    if (reduced === condition) break;
    condition = reduced;
  }
  let depth = 0;
  for (const token of condition) {
    if (token === '<') depth++;
    else if (token === '>') {
      if (!depth) return false;
      depth--;
    } else if (token === ',' && !depth) return false;
    else if ('()[]{}'.includes(token)) return false;
  }
  return depth === 0;
}

function ref(node) {
  return unwrap(node)?.referencedDecl?.id;
}

function callee(node) {
  const expression = unwrap(children(node)[0]);
  return expression?.referencedMemberDecl ?? expression?.referencedDecl?.id;
}

function retainsListValues(value) {
  const opening = /^(?:(?:const|volatile|class|struct)\s+)*(?:::)?ZmList\s*<\s*(?:::)?ZmRef\s*</.exec(value);
  if (!opening) return false;
  let depth = 2;
  let firstArgument = true;
  for (let index = opening[0].length; index < value.length; index++) {
    if (value[index] === '<') depth++;
    if (value[index] !== '>') continue;
    depth--;
    if (depth === 1 && firstArgument) {
      // The first argument must be the reference wrapper itself.
      if (!/^\s*[,>]/.test(value.slice(index + 1))) return false;
      firstArgument = false;
    }
    if (!depth) return /^\s*(?:(?:const|volatile)\b\s*)*$/.test(value.slice(index + 1));
  }
  return false;
}

function sourcePath(root, file, paths) {
  if (!paths.has(file)) {
    const absolute = isAbsolute(file) ? file : resolve(root, file);
    const real = existsSync(absolute) ? realpathSync.native(absolute) : absolute;
    paths.set(file, relative(root, real).replaceAll('\\', '/'));
  }
  return paths.get(file);
}

function indexAst(context, ast, file) {
  const locations = new WeakMap();
  const declarations = new Map();
  const entries = [];
  const paths = new Map();
  let current = file;
  function locate(location) {
    if (!location) return;
    if (location.spellingLoc) locate(location.spellingLoc);
    if (location.expansionLoc) return locate(location.expansionLoc);
    if (location.file) current = sourcePath(context.root, location.file, paths);
    if (location.offset === undefined) return;
    return { file: current, bytes: location.offset, length: location.tokLen ?? 0 };
  }
  function visit(node, env) {
    const declaration = node.loc ?? node.range?.begin;
    const spelling = locate(declaration?.spellingLoc);
    const location = locate(node.loc);
    const start = locate(node.range?.begin);
    const end = locate(node.range?.end);
    const site = location ?? start;
    if (site && context.cppSet.has(site.file)) {
      locations.set(node, { site, start, end, spelling, macro: Boolean(declaration?.expansionLoc) });
      entries.push({ node, ...env });
    }
    // A specialization can reappear as a bare declaration stub in the AST.
    if (node.id && node.kind?.endsWith('Decl') && (site || !declarations.has(node.id)))
      declarations.set(node.id, { node, ...env });
    const isFunction = functions.test(node.kind) || node.kind === 'LambdaExpr';
    const next = {
      parent: node,
      scope: (node.kind === 'NamespaceDecl' || records.test(node.kind)) &&
        node.name && !node.isImplicit ? (env.scope ?? '') + node.name + '::' : env.scope,
      fn: functions.test(node.kind) ? node : env.fn,
      record: records.test(node.kind) && !node.isImplicit ? node : env.record,
      loop: repeats(node) ? node : isFunction ? undefined : env.loop,
      // Clang embeds the declaration expression under a locationless default argument.
      defaultArgCall: isFunction ? undefined : env.defaultArgCall ??
        (node.kind === 'CXXDefaultArgExpr' ? env.parent : undefined)
    };
    const body = node.kind === 'LambdaExpr' ? children(node).at(-1) : undefined;
    if (body?.kind !== 'CompoundStmt') {
      for (const child of children(node)) visit(child, next);
      return;
    }
    // Clang repeats the call operator's body under LambdaExpr. Captures
    // still use the enclosing function, but the body has its own return type.
    const operators = children(children(node)[0]).flatMap(child =>
      child.kind === 'FunctionTemplateDecl' ? children(child) : [child]);
    const call = operators.find(method => method.name === 'operator()' &&
      children(method).some(child => child.id === body.id));
    for (const child of children(node))
      visit(child, child === body ? { ...next, fn: call } : next);
  }
  visit(ast, {});
  function position(node, part = 'site') {
    const place = locations.get(node)?.[part];
    if (!place) return;
    return { file: place.file, offset: context.offset(place.file, place.bytes),
      end: context.offset(place.file, place.bytes + place.length) };
  }
  return { entries, declarations, locations, position };
}

function syntax(context, file) {
  const { masked } = context.read(file).cpp;
  const patterns = [
    ['integer_constant_macro', /\b(?:U?INT(?:8|16|32|64|MAX)_C)\s*(?=\()/g],
    ['named_or_scoped_enum', /\benum(?:\s*:(?!:)|\s+(?:class\b|struct\b|[A-Za-z_]\w*\s*(?=[{;:](?!:))))/g],
    ['default_lambda_capture', /\[\s*[&=]\s*(?=[,\]])/g]
  ];
  if (file.endsWith('.cc')) patterns.push(['anonymous_namespace', /\bnamespace\s*(?=\{)/g]);
  for (const [rule, pattern] of patterns)
    for (const match of masked.matchAll(pattern))
      context.find(rule, file, match.index, language, `Written construct ${match[0].trim()}`);
  // Identifiers embedded in an inactive branch of a function or class can
  // be absent from both an instantiated AST and the Global index. Only
  // recognize spellings with an explicit, unambiguous declaration keyword.
  let conditionalDepth = 0;
  let lineOffset = 0;
  for (const line of masked.split(/(?<=\n)/)) {
    const directive = /^[ \t]*#[ \t]*(ifn?def|if|endif|else|elif)\b/.exec(line)?.[1];
    if (directive?.startsWith('if')) conditionalDepth++;
    else if (directive === 'endif') conditionalDepth = Math.max(0, conditionalDepth - 1);
    if (conditionalDepth && !directive) {
      for (const declaration of line.matchAll(/\b(?:struct|class|namespace)\s+([\p{ID_Start}_][\p{ID_Continue}_]*)\s*(?=[{;])/gu)) {
        const name = declaration[1];
        const length = Buffer.byteLength(name);
        if (length > 28)
          context.find('identifier_length', file, lineOffset + declaration.index + declaration[0].indexOf(name), naming,
            `Declaration ${name} (${length} bytes)` + suffixAdvice(name));
      }
    }
    lineOffset += line.length;
  }
  // These tokens are authored even when a conditional branch was skipped.
  for (const match of masked.matchAll(/^\s*#\s*define\s+([\p{ID_Start}_][\p{ID_Continue}_]*)/gmu)) {
    const name = match[1];
    if (Buffer.byteLength(name) > 28)
      context.find('identifier_length', file, match.index + match[0].lastIndexOf(name), naming,
        `Macro ${name} is ${Buffer.byteLength(name)} bytes` + suffixAdvice(name));
  }
}

function inspectAst(context, ast, file, active, tags) {
  const { entries, declarations, locations, position } = indexAst(context, ast, file);
  const access = new Map();
  const methodOwners = new Map();
  const singletonAccessors = new Map();
  let parents;
  let callbackDefinitions;
  let callableRecords;
  let multiplexer;
  let blockTemplate;
  const callbackEffects = new WeakMap();
  const parameterDelimiter = /\s*[,)]/y;
  const activeCallbacks = new Set();
  const namedCallbacks = new Map();
  const blockingPosts = new Map();
  let callbackCycles = 0;
  const sfinaeAliases = new Map();
  const names = new Map();
  const muxUses = new Map();
  const muxOwners = new Set();
  for (const { node, fn, parent, scope } of entries) {
    if (node.kind === 'DeclRefExpr' && multiplexerType.test(type(node))) {
      const owner = declarations.get(ref(node));
      if (owner?.fn === fn && owner?.node.kind === 'VarDecl') {
        const uses = muxUses.get(owner.node) ?? [];
        uses.push({ node, parent });
        muxUses.set(owner.node, uses);
      }
    }
    if (node.kind === 'ClassTemplateDecl' && node.name === 'ZmBlock' &&
        blockTemplate?.id !== node.id)
      blockTemplate = blockTemplate === undefined ? node : null;
    if (node.kind === 'TypeAliasTemplateDecl') {
      const params = children(node).slice(0, -1);
      const alias = children(node).at(-1);
      const result = params.at(-1);
      const suitable = result?.kind === 'TemplateTypeParmDecl' && !result.isParameterPack &&
        type(result.defaultArg) === 'void' && forwardsSfinaeResult(alias, result);
      const definitions = sfinaeAliases.get(node.name) ?? [];
      definitions.push(suitable ? params.length : 0);
      sfinaeAliases.set(node.name, definitions);
    }
    if (node.kind === 'VarDecl' && node.init) rememberCallback(node.id, children(node)[0]);
    if (node.kind === 'CXXOperatorCallExpr' && /^ZmFn</.test(type(children(node)[1]))) {
      const [lhs, rhs] = assignment(node);
      if (lhs) rememberCallback(backing(lhs, 'object', fn, node)?.id, rhs);
    }
    if (records.test(node.kind) && !node.isImplicit && node.completeDefinition) {
      if (node.name && children(node).some(child =>
        child.kind === 'FieldDecl' && multiplexerType.test(type(child))))
        muxOwners.add((scope ?? '') + node.name);
      let visibility = node.tagUsed === 'class' ? 'private' : 'public';
      let method;
      const data = new Map();
      for (const child of children(node)) {
        if (child.kind === 'AccessSpecDecl') visibility = child.access;
        if (!child.isImplicit && functions.test(child.kind)) {
          method ??= child;
          methodOwners.set(child.id, node);
        }
        if (child.kind !== 'FieldDecl' || child.isImplicit) continue;
        access.set(child.id, { visibility, owner: node, node: child });
        data.set(visibility, child);
        if (visibility === 'private' && child.name && !child.name.startsWith('m_'))
          report('private_member_prefix', child, shape, `Private field ${child.name} requires m_`);
        if (node.tagUsed === 'struct' && visibility === 'public' && method)
          report('struct_field_order', child, shape, `Public field ${child.name} follows a member function`, [method]);
      }
      if (data.has('public') && data.has('private'))
        report('mixed_member_access', node, shape, `${node.name} mixes public and private data`, [...data.values()]);
      if (node.name === 'ZiMultiplex' && multiplexer?.id !== node.id)
        multiplexer = multiplexer === undefined ? node : null;
      if (node.name) names.set(node.name, node);
    }
  }
  for (const { node, fn, record, loop, defaultArgCall, scope } of entries) {
    if (node.isImplicit || !active.has(position(node)?.file)) continue;
    if (/^(?:CXXConstructExpr|CXXTemporaryObjectExpr|CXXUnresolvedConstructExpr|CallExpr)$/.test(node.kind))
      inspectZmFnCapture(node);
    if (node.kind === 'FunctionTemplateDecl') inspectSfinae(node);
    if (node.kind.endsWith('Decl') && node.name && /^[\p{ID_Start}_][\p{ID_Continue}_]*$/u.test(node.name)) {
      const pos = position(node);
      const { macro, spelling } = locations.get(node);
      const source = context.read(pos.file).text;
      const length = Buffer.byteLength(node.name);
      if (length > 28) {
        // Pasted identifiers are spelled in Clang's scratch space.
        const authored = macro ? active.has(spelling?.file) && position(node, 'spelling') : pos;
        if (authored && context.read(authored.file).text.slice(authored.offset, authored.end) === node.name) {
          const tag = macro && tags.get(node.name)?.find(hit => hit.file === pos.file &&
            hit.line === context.location(pos.file, pos.offset).line);
          context.find('identifier_length', authored.file, authored.offset, naming,
            `Declaration ${node.name} (${length} bytes)` +
            (tag ? ' indexed by GNU Global at the invocation' : '') + suffixAdvice(node.name));
        }
      }
      if (macro || source.slice(pos.offset, pos.end) === node.name) {
        const words = node.name.replace(/([A-Z])([A-Z][a-z])/g, '$1 $2')
          .replace(/([a-z0-9])([A-Z])/g, '$1 $2').toLowerCase().split(/[ _0-9]+/);
        if (words.some(word => /^(?:acked|nack|nackd|nacked)$/.test(word)))
          report('ack_nak_spelling', node, naming, `${node.name} uses a nonstandard ACK/NAK spelling`);
      }
    }
    if (node.kind === 'VarDecl' && node.constexpr && span(type(node)) && !/[&*]\s*$/.test(type(node))) {
      const alias = declarations.get(node.type?.typeAliasDeclId)?.node;
      report('constexpr_span', node, 'docs/cpp.md#constant-literals',
        `constexpr object ${node.name} resolves to ${type(node)}`, [alias]);
    }
    if (node.kind === 'CallExpr' && fn && isFrameworkCall(node, fn, 'ZuAddr') && runtimeContext(node, fn))
      report('runtime_zuaddr', node, language, 'ZuAddr is reserved for constant evaluation');

    if (node.kind === 'ReturnStmt' && fn) {
      const value = children(node)[0];
      const signature = type(fn);
      const arrow = signature.startsWith('auto (') ? signature.lastIndexOf(' -> ') : -1;
      const returnType = arrow >= 0 ? signature.slice(arrow + 4) : signature.split(/\s*\(/)[0];
      const mode = /&\s*$/.test(returnType) ? 'object' : span(returnType) ? 'view' :
        /\*\s*$/.test(returnType) ? 'pointer' : '';
      const owner = mode && backing(value, mode, fn, node);
      if (owner) report('returned_local_borrow', node, lifetime,
        `Returned ${mode} refers to ${owner.name}, whose storage expires on return`, [owner]);
    }
    if (node.kind === 'MemberExpr' && node.name?.startsWith('m_')) {
      const field = access.get(node.referencedMemberDecl);
      // Clang can repeat an inline method's body outside its declaring record.
      const caller = declarations.get(fn?.parentDeclContextId)?.node ??
        methodOwners.get(fn?.id) ?? record;
      if (field?.visibility === 'private' && !implementationAccess(caller, field.owner) &&
          !ownsEnclosingLambdaAccess(node, field.owner)) {
        report('friend_member_access', node, shape, `Direct access to private ${field.owner.name}::${node.name}`,
          [field.node]);
      }
    }

    if (callKinds.test(node.kind)) {
      const target = declarations.get(callee(node));
      const cls = target?.record;
      if (cls?.name === 'ZmSingleton' && cls.kind === 'ClassTemplateSpecializationDecl' &&
          ['instance', 'get', 'operator*'].includes(target.node.name)) {
        const argument = children(cls).find(child => child.kind === 'TemplateArgument');
        const owner = argument?.type?.qualType;
        const ownerId = children(argument).find(child => child.kind === 'RecordType')?.decl?.id;
        const caller = declarations.get(fn?.parentDeclContextId)?.node ?? record;
        const location = position(node);
        const ownsSingleton = ownerId ? canonicalDeclId(caller?.id) === canonicalDeclId(ownerId) :
          caller?.name === owner?.split('::').at(-1);
        const ownerDecl = declarations.get(ownerId)?.node;
        const body = children(callbackBody(fn));
        const localAccessor = fn?.kind === 'FunctionDecl' && fn.storageClass === 'static' &&
          ownerDecl?.completeDefinition && position(ownerDecl)?.file === location.file &&
          body.length === 1 && body[0].kind === 'ReturnStmt' && children(body[0])[0] === node;
        if (owner && (isHeader(location.file) || (!ownsSingleton && !localAccessor)))
          report('singleton_lookup', node, storage, `Concrete ${owner} singleton lookup outside its owning .cc accessor`,
            [target.node], { severity: 'red' });
        else if (fn && ownerId && (ownsSingleton || localAccessor)) {
          const id = canonicalDeclId(ownerId);
          const accessors = singletonAccessors.get(id) ?? new Map();
          accessors.set(fn.id, { node, fn, localAccessor, owner });
          singletonAccessors.set(id, accessors);
        }
      }
      if (loop && allocating(node))
        report('allocation_in_loop', defaultArgCall ?? node, memory + '#heap-allocation',
          'Call executes an allocating new expression inside this loop',
          [loop, defaultArgCall && node, target?.node], { severity: 'amber' });
    }
    if (node.kind === 'CXXNewExpr' && loop && !node.isPlacement)
      report('allocation_in_loop', defaultArgCall ?? node, memory + '#heap-allocation',
        'Allocating new expression inside this loop', [loop, defaultArgCall && node], { severity: 'amber' });
    if (node.kind === 'VarDecl' || node.kind === 'FieldDecl') {
      if (node.kind === 'VarDecl' && node.storageClass !== 'extern' &&
          (node.storageClass === 'static' || node.tls || !fn) && ownsMultiplexer(type(node), scope))
        report('multiplexer_lifetime', node, 'docs/io.md#allocator-registration',
          `${node.name} has static or thread storage. Own the multiplexer in the workload`);
      else if (node.kind === 'VarDecl' && multiplexerType.test(type(node))) {
        const uses = muxUses.get(node);
        if (uses?.length && uses.every(allocatorOnlyUse))
          report('multiplexer_lifetime', node, 'docs/io.md#allocator-registration',
            `${node.name} is used only for allocator registration or lookup. Use the workload multiplexer`);
      }
      if (retainsListValues(type(node))) {
        const list = names.get('ZmList');
        const listFile = context.cppPaths.find(path => path.endsWith('/ZmList.hh'));
        const related = listFile ? context.location(listFile,
          Math.max(0, context.read(listFile).text.search(/\busing\s+Node\s*=/))) : undefined;
        report('extra_container_node', node, memory + '#containers-and-intrusion',
          `${node.name} holds a retained reference in a separate ZmList node; review shared ownership`,
          [list], { status: 'needs_review', severity: 'amber', extra: related ? [related] : [] });
      }
    }
    if (node.kind === 'MaterializeTemporaryExpr' && ownsMultiplexer(type(node), scope) &&
        (!fn || runtimeContext(node, fn)))
      report('multiplexer_lifetime', node, 'docs/io.md#allocator-registration',
        'Temporary ZiMultiplex. Use the workload multiplexer and pass its registered allocator handles');
    if (node.kind === 'CXXNewExpr' &&
        (ownsMultiplexer(type(node).replace(/\s*\*$/, ''), scope) ||
         children(node).some(child =>
           child.kind === 'CXXConstructExpr' && ownsMultiplexer(type(child), scope)))) {
      const owner = callbackParents(node, fn).find(parent => parent.kind === 'VarDecl');
      if (owner && (owner.storageClass === 'static' || owner.tls || !fn))
        report('multiplexer_lifetime', node, 'docs/io.md#allocator-registration',
          'ZiMultiplex allocated for static or thread storage. Own the multiplexer in the workload');
    }
    if (node.kind === 'LambdaExpr') inspectLambda(node, fn);
    if (fn && node.kind === 'DeclRefExpr' && declarations.get(ref(node))?.fn === fn) {
      for (const closure of namedCallbacks.get(ref(node)) ?? []) {
        const fields = children(children(closure)[0]).filter(child => child.kind === 'FieldDecl');
        const parents = callbackParents(node, fn);
        if (fields.length) inspectCallbackArgument(closure, node, fn, parents, fields);
        if (type(node).startsWith('(lambda at ')) {
          const dispatch = shardDispatch(node, parents);
          if (dispatch) checkShardAccess(closure, dispatch);
        }
      }
    }
    if (node.kind === 'IfStmt') inspectNullBranch(node);
    if (node.kind === 'WhileStmt') inspectIterator(node);
    if (node.kind === 'CompoundStmt') inspectBlock(node);
  }
  for (const accessors of singletonAccessors.values()) {
    if (accessors.size < 2) continue;
    for (const { node, fn, localAccessor, owner } of accessors.values())
      if (localAccessor) report('singleton_lookup', node, storage,
        `File-local accessor for ${owner} duplicates another singleton accessor`,
        [...accessors.values()].filter(other => other.fn !== fn).map(other => other.fn), { severity: 'red' });
  }
  inspectTimers();

  function ownsMultiplexer(value, scope = '') {
    if (multiplexerType.test(value)) return true;
    const name = value.replace(/^(?:(?:const|volatile|class|struct)\s+)*(?:::)?/, '')
      .replace(/(?:\s*\[\d*\])+$/, '');
    while (scope) {
      if (muxOwners.has(scope + name)) return true;
      const parent = scope.lastIndexOf('::', scope.length - 3);
      scope = parent < 0 ? '' : scope.slice(0, parent + 2);
    }
    return muxOwners.has(name);
  }

  function inspectSfinae(fn) {
    const params = children(fn);
    const boolParams = new Set(params.filter(param =>
      param.kind === 'NonTypeTemplateParmDecl' && type(param) === 'bool').map(param => param.name));
    for (const param of params) {
      if (!param.defaultArg || param.defaultArg['inherited from'] || param.name) continue;
      if (param.kind === 'TemplateTypeParmDecl') {
        const expr = aliasApplication(children(children(param)[0])[0]);
        if (!expr?.isDependent) continue;
        const definitions = sfinaeAliases.get(expr.templateName);
        const args = children(expr).filter(child => child.kind === 'TemplateArgument');
        if (!definitions?.every(n => n > 0 && (args.length < n ||
            (args.length === n && type(args.at(-1)) === 'void')))) continue;
        report('sfinae_default', param, constraints,
          `Caller can bypass ${expr.templateName} by supplying a type. Put the constraint in a defaulted int parameter`);
      } else if (param.kind === 'NonTypeTemplateParmDecl' &&
          children(children(param)[0])[0]?.value === '0') {
        const match = /^decltype\((.*),\s*int\(\)\)$/.exec(type(param));
        if (!match) continue;
        if (sfinaeAliases.get('ZuIfT')?.every(n => n === 2) && redundantSfinaeProbe(match[1])) {
          report('sfinae_predicate', param, constraints,
            'Use the existing ZuIfT as the parameter type');
        } else if (booleanPredicate(match[1], boolParams)) {
          report('sfinae_predicate', param, constraints,
            'decltype checks whether the predicate is well-formed. Use ZuIfT if it must be true',
            [], { status: 'needs_review' });
        }
      }
    }
  }

  function report(rule, node, guideline, evidence, related = [], options = {}) {
    const site = position(node);
    if (!site || !active.has(site.file)) return;
    const refs = related.map(item => position(item)).filter(Boolean)
      .map(item => context.location(item.file, item.offset));
    context.find(rule, site.file, site.offset, guideline, evidence, {
      related: [...refs, ...options.extra ?? []],
      severity: options.severity,
      status: options.status
    });
  }

  function inspectZmFnCapture(node) {
    const args = children(node);
    const [first] = args;
    let argument = first;
    if (node.kind === 'CallExpr') {
      if (args.length !== 2) return;
      const target = declarations.get(callee(node));
      if (!target || !/^(?:fn|mvFn)$/.test(target.node.name)) return;
      const owner = target.record;
      if (owner?.name !== 'ZmFn' && !(owner?.name === 'Lambda' &&
          declarations.get(owner.id)?.record?.name === 'ZmFn')) return;
      argument = args[1];
    } else if (args.length !== 1 || !/^(?:::)?ZmFn\s*</.test(type(node))) return;
    const value = unwrap(argument);
    const closures = value?.kind === 'LambdaExpr' ? [value] :
      type(value).startsWith('(lambda at ') ? namedCallbacks.get(ref(value)) ?? [] : [];
    for (const closure of closures) {
      const members = children(children(closure)[0]);
      const fields = members.filter(member => member.kind === 'FieldDecl');
      if (fields.length !== 1) continue;
      const call = members.map(member => member.kind === 'FunctionTemplateDecl' ?
        children(member).find(child => child.kind === 'CXXMethodDecl') : member)
        .find(member => member?.name === 'operator()');
      // Mutable closures can update their stored capture across invocations.
      if (!/\) const(?: noexcept)?(?: -> |$)/.test(type(call))) continue;
      const captured = type(fields[0]);
      if (/\bvolatile\b/.test(captured)) continue;
      const refCapture = /^(?:const\s+)?(?:::)?ZmRef\s*<.*>\s*(?:const)?$/.test(captured);
      const ptrCapture = /(?<!:)\*\s*(?:const)?$/.test(captured);
      if (!refCapture && !ptrCapture) continue;
      report('zmfn_single_capture', value, callbacks,
        'Use a stateless lambda with ZmFn\'s built-in capture to avoid allocating a closure' +
        (refCapture ? '. Use mvFn for a one-shot transfer of the ZmRef' : ''),
        value === closure ? [] : [closure]);
    }
  }

  function ownsAccess(caller, owner) {
    for (let current = caller; current;) {
      if (sameClass(current, owner)) return true;
      const enclosing = declarations.get(current.parentDeclContextId)?.node;
      current = records.test(enclosing?.kind) ? enclosing : declarations.get(current.id)?.record;
    }
    return false;
  }

  function implementationAccess(caller, owner) {
    return ownsAccess(caller, owner) || relatedClass(caller, owner) || relatedClass(owner, caller);
  }

  function ownsEnclosingLambdaAccess(node, owner) {
    // A closure's call operator does not record the enclosing method's class.
    const byNode = parentMap();
    let insideLambda = false;
    for (let parent = byNode.get(node); parent; parent = byNode.get(parent)) {
      if (parent.kind === 'LambdaExpr') insideLambda = true;
      if (!insideLambda || !functions.test(parent.kind)) continue;
      const caller = declarations.get(parent.parentDeclContextId)?.node ??
        declarations.get(parent.id)?.record;
      if (implementationAccess(caller, owner)) return true;
    }
    return false;
  }

  function sameClass(left, right) {
    if (!left || !right) return false;
    if (left === right || left.id === right.id) return true;
    const a = position(left);
    const b = position(right);
    return a && b && left.name === right.name && a.file === b.file && a.offset === b.offset;
  }

  function canonicalDeclId(id) {
    let previous;
    while ((previous = declarations.get(id)?.node.previousDecl)) id = previous;
    return id;
  }

  function relatedClass(derived, base, seen = new Set()) {
    if (!derived || !base || seen.has(derived)) return false;
    seen.add(derived);
    return derived.bases?.some(entry => {
      const name = type(entry).replace(/<.*$/, '').split('::').at(-1);
      return name === base.name || relatedClass(names.get(name), base, seen);
    }) ?? false;
  }

  function backing(expression, mode, fn, use, seen = new Set()) {
    if (!expression) return;
    if (expression.kind === 'ImplicitCastExpr' && expression.castKind === 'ArrayToPointerDecay')
      return backing(children(expression)[0], 'object', fn, use, seen);
    const node = unwrap(expression);
    if (!node) return;
    if (node !== expression) return backing(node, mode, fn, use, seen);
    if (node.kind === 'UnaryOperator' && node.opcode === '&' && mode === 'pointer')
      return backing(children(node)[0], 'object', fn, use, seen);
    if (node.kind === 'UnaryOperator' && node.opcode === '*' && mode === 'object')
      return backing(children(node)[0], 'pointer', fn, use, seen);
    if (node.kind === 'MemberExpr' && !node.isArrow && mode === 'object')
      return backing(children(node)[0], 'object', fn, use, seen);
    if (node.kind === 'ArraySubscriptExpr' && mode === 'object')
      return backing(children(node)[0], 'pointer', fn, use, seen);
    if (mode === 'view' && ['InitListExpr', 'CXXConstructExpr', 'CXXTemporaryObjectExpr'].includes(node.kind)) {
      const first = children(node)[0];
      if (first && span(type(first))) return backing(first, 'view', fn, use, seen);
      return backing(first, /\[\d*\]$/.test(type(first)) ? 'object' : 'pointer', fn, use, seen);
    }
    if (node.kind !== 'DeclRefExpr') return;
    const id = node.referencedDecl?.id;
    const decl = declarations.get(id);
    if (!decl || decl.fn !== fn || seen.has(id) || decl.node.tls ||
        ['static', 'extern'].includes(decl.node.storageClass)) return;
    seen.add(id);
    const ownerType = type(decl.node);
    if (decl.node.kind === 'ParmVarDecl')
      return mode === 'object' && !reference(ownerType) ? decl.node : undefined;
    if (mode === 'object' && !reference(ownerType)) return decl.node;
    const init = children(decl.node)[0];
    if (!init) return;
    if (mode !== 'object' && !/\bconst\s*$/.test(decl.node.type?.qualType ?? '')) {
      // A mutable alias is only known if this function has no other use of it
      // before the borrow. This also rejects opaque calls and branch mutations.
      const start = position(decl.node);
      const end = position(use);
      if (!start || !end || start.file !== end.file) return;
      for (const child of walk(fn)) {
        if (child.kind !== 'DeclRefExpr' || child.referencedDecl?.id !== id) continue;
        const location = position(child);
        if (location?.file === start.file && location.offset > start.offset && location.offset < end.offset)
          return;
      }
    }
    return backing(init, mode, fn, use, seen);
  }

  function allocating(call) {
    const declaration = declarations.get(callee(call))?.node;
    const body = children(declaration).find(child => child.kind === 'CompoundStmt');
    if (children(body).length !== 1 || children(body)[0].kind !== 'ReturnStmt') return false;
    const value = unwrap(children(children(body)[0])[0]);
    return value?.kind === 'CXXNewExpr' && !value.isPlacement;
  }

  function callbackBody(fn) {
    return children(fn).find(child => child.kind === 'CompoundStmt');
  }

  function callbackDefinition(fn) {
    if (callbackBody(fn)) return fn;
    if (!callbackDefinitions) {
      callbackDefinitions = new Map();
      for (const { node } of declarations.values()) {
        if (!functions.test(node.kind) || !callbackBody(node)) continue;
        for (let id = node.previousDecl; id; id = declarations.get(id)?.node.previousDecl)
          callbackDefinitions.set(id, node);
      }
    }
    return callbackDefinitions.get(fn.id) ?? fn;
  }

  function templateFunction(node) {
    return node?.kind === 'FunctionTemplateDecl' ? children(node).find(child => functions.test(child.kind)) : node;
  }

  function localMemberCandidates(expression, caller) {
    // Clang omits the name and candidates for unresolved implicit member calls.
    if (!caller?.kind?.startsWith('CXX') || children(expression).length || locations.get(expression)?.macro)
      return [];
    const start = position(expression, 'start');
    const end = position(expression, 'end');
    if (!start || start.file !== end?.file) return [];
    const spelling = context.read(start.file).cpp.masked.slice(start.offset, end.end);
    const match = /^([A-Za-z_]\w*)(?:\s*<[^<>]*>)?$/.exec(spelling);
    if (!match) return [];
    const [, name] = match;
    const parent = declarations.get(caller.id)?.parent;
    const owner = declarations.get(caller.parentDeclContextId)?.node ??
      (parent?.kind === 'FunctionTemplateDecl' ? declarations.get(parent.id)?.parent : parent);
    if (!owner?.completeDefinition || owner.isImplicit ||
        (!records.test(owner.kind) && owner.kind !== 'ClassTemplatePartialSpecializationDecl')) return [];
    // A direct method declaration hides base members unless a using-declaration
    // brings them into scope. Leave that lookup unresolved.
    const members = children(owner).filter(child => child.name === name ||
      (child.kind === 'UsingDecl' && child.name?.endsWith(`::${name}`)));
    const candidates = members.map(templateFunction);
    return candidates.every(candidate => candidate?.kind === 'CXXMethodDecl') ? candidates : [];
  }

  function dependentMembers(expression, caller) {
    // Clang's JSON omits the qualifier of a dependent static member. Only
    // resolve a template name declared directly in the caller's namespace.
    const start = position(expression, 'start');
    const end = position(expression, 'end');
    if (!start || start.file !== end?.file) return [];
    const spelling = context.read(start.file).cpp.masked.slice(start.offset, end.end);
    const match = /^([A-Za-z_]\w*)\s*<[\s\S]+>\s*::\s*([A-Za-z_]\w*)$/.exec(spelling);
    if (!match) return [];
    const [, name, member] = match;
    const scopeOf = node => {
      const parent = declarations.get(node?.id)?.parent;
      return parent?.kind === 'FunctionTemplateDecl' ? declarations.get(parent.id)?.parent : parent;
    };
    const scope = scopeOf(caller);
    if (scope?.kind !== 'NamespaceDecl') return [];
    const lexical = declarations.get(caller.id)?.parent;
    if ([...walk(lexical?.kind === 'FunctionTemplateDecl' ? lexical : caller)].some(node =>
      node !== caller && node.kind.endsWith('Decl') && node.name === name)) return [];
    return templateMemberCandidates(name, member, scope);
  }

  function aliasedMemberCandidates(expression) {
    const receiver = unwrap(children(expression)[0]);
    if (expression.isArrow || receiver?.kind !== 'MemberExpr') return [];
    const alias = declarations.get(receiver.type?.typeAliasDeclId)?.node;
    let target = children(alias)[0];
    if (target?.kind === 'ElaboratedType') target = children(target)[0];
    if (target?.kind !== 'TemplateSpecializationType' || target.isAlias || !target.templateName) return [];
    // The alias identifies a class template, but Clang supplies only its name.
    // Include every visible candidate when checking its method contract.
    return templateMemberCandidates(target.templateName, expression.member);
  }

  function templateMemberCandidates(name, member, staticScope) {
    const definitions = [];
    const incomplete = [];
    for (const { node, parent } of declarations.values()) {
      if (node.name !== name) continue;
      if (staticScope && (parent?.kind !== 'NamespaceDecl' ||
          canonicalDeclId(parent.id) !== canonicalDeclId(staticScope.id))) continue;
      if (node.kind === 'TemplateTemplateParmDecl' || node.kind === 'TypeAliasTemplateDecl') return [];
      if (node.kind === 'ClassTemplateDecl') {
        const record = children(node).find(child => child.kind === 'CXXRecordDecl');
        if (record?.completeDefinition) definitions.push(record);
        else if (record && !staticScope) incomplete.push(record);
      } else if (['ClassTemplatePartialSpecializationDecl', 'ClassTemplateSpecializationDecl'].includes(node.kind)) {
        if (node.completeDefinition) definitions.push(node);
        else incomplete.push(node);
      }
    }
    if (!definitions.length || incomplete.some(node =>
      !definitions.some(definition => canonicalDeclId(definition.id) === canonicalDeclId(node.id)))) return [];
    const candidates = [];
    for (const definition of definitions) {
      if (definition.bases?.length) return [];
      const methods = children(definition).map(templateFunction).filter(child => child.name === member);
      if (!methods.length || methods.some(child => child.kind !== 'CXXMethodDecl' ||
          (staticScope && child.storageClass !== 'static')))
        return [];
      candidates.push(...methods);
    }
    return candidates;
  }

  function temporaryCallOperators(expression) {
    // A call with dependent arguments can still construct a known receiver.
    if (!callableRecords) {
      callableRecords = new Map();
      for (const { node, parent } of declarations.values()) {
        if (!node.completeDefinition || node.isImplicit || !records.test(node.kind) || !node.name) continue;
        let name = node.name;
        let scope = node.parentDeclContextId ? declarations.get(node.parentDeclContextId)?.node : parent;
        if (node.kind === 'ClassTemplateSpecializationDecl') {
          const args = children(node).filter(child => child.kind === 'TemplateArgument')
            .flatMap(arg => arg.isPack ? children(arg) : [arg]);
          if (args.some(arg => !type(arg))) continue;
          name += '<' + args.map(type).join(', ') + '>';
          if (scope?.kind === 'ClassTemplateDecl') scope = declarations.get(scope.id)?.parent;
        }
        while (scope?.kind === 'NamespaceDecl' && scope.name) {
          name = scope.name + '::' + name;
          scope = declarations.get(scope.id)?.parent;
        }
        // Local records can have the same type spelling as a namespace record.
        // Leave ambiguous spellings unresolved regardless of declaration order.
        const existing = callableRecords.get(name);
        if (scope?.kind !== 'TranslationUnitDecl' || existing === null ||
            (existing && canonicalDeclId(existing.id) !== canonicalDeclId(node.id)))
          callableRecords.set(name, null);
        else callableRecords.set(name, node);
      }
    }
    const record = callableRecords.get(type(expression));
    if (!record || record.bases?.length) return [];
    const methods = children(record).map(templateFunction);
    if (methods.some(method => method?.kind === 'CXXConversionDecl' || method?.kind === 'UsingDecl')) return [];
    return methods.filter(method => method?.kind === 'CXXMethodDecl' && method.name === 'operator()');
  }

  function callbackCall(call, caller) {
    const expression = unwrap(children(call)[0]);
    const resolved = declarations.get(callee(call))?.node;
    const args = children(call).slice(resolved?.kind === 'CXXMethodDecl' &&
      resolved.storageClass !== 'static' && call.kind === 'CXXOperatorCallExpr' ? 2 : 1);
    let candidates = resolved ? [resolved] : [];
    if (expression?.kind === 'UnresolvedLookupExpr')
      candidates = expression.lookups?.map(lookup => templateFunction(declarations.get(lookup.id)?.node)) ?? [];
    if (expression?.kind === 'UnresolvedMemberExpr') candidates = localMemberCandidates(expression, caller);
    if (expression?.kind === 'DependentScopeDeclRefExpr') candidates = dependentMembers(expression, caller);
    if (expression?.kind === 'CXXDependentScopeMemberExpr') candidates = aliasedMemberCandidates(expression);
    if (!resolved && call.kind === 'CallExpr' && expression?.kind === 'InitListExpr')
      candidates = temporaryCallOperators(expression);
    const targets = [];
    for (const candidate of new Set(candidates)) {
      if (!functions.test(candidate?.kind) || candidate.virtual ||
          children(candidate).some(child => child.kind === 'OverrideAttr')) return { args, targets: [] };
      const fn = callbackDefinition(candidate);
      const params = children(fn).filter(child => child.kind === 'ParmVarDecl');
      const declaredParams = children(candidate).filter(child => child.kind === 'ParmVarDecl');
      if (params.some(param => param.explicitObjectParameter)) return { args, targets: [] };
      const pack = params.findIndex(param => param.isParameterPack);
      if (!resolved && pack < 0 && ((args.length > params.length && !fn.variadic) ||
          params.slice(args.length).some((param, index) =>
            !param.init && !declaredParams[args.length + index]?.init)))
        continue;
      targets.push({ fn, params, pack });
    }
    return { args, targets };
  }

  function forwardsReference(targets) {
    return targets.length > 0 && targets.every(({ fn, params, pack }) => {
      const returnType = type(fn).replace(/^\(lambda at [^)]+\)/, 'lambda').split(/\s*\(/)[0];
      if (params.length !== 1 || pack >= 0 || !reference(type(params[0])) ||
          !reference(returnType)) return false;
      const statements = children(callbackBody(fn));
      if (statements.length !== 1 || statements[0].kind !== 'ReturnStmt') return false;
      let value = unwrap(children(statements[0])[0]);
      if (value?.kind === 'CXXStaticCastExpr' && value.valueCategory !== 'prvalue') {
        const operand = unwrap(children(value)[0]);
        const zuForward = fn.name === 'ZuFwd' && position(fn)?.file === 'zu/src/ZuLib.hh';
        if (value.castKind === 'NoOp' ||
            (value.castKind === 'Dependent' && (type(value) === type(operand) || zuForward))) value = operand;
      }
      return value?.kind === 'DeclRefExpr' && ref(value) === params[0].id;
    });
  }

  function callbackEffect({ fn, params, pack }, index) {
    const param = params[index];
    const body = callbackBody(fn);
    if (!body || !param || (pack >= 0 && index >= pack)) return;
    if (callbackEffects.has(param)) return callbackEffects.get(param);
    // A forwarding cycle adds no escape of its own. Results that depend on
    // the provisional answer must be recomputed when entered independently.
    if (activeCallbacks.has(param)) {
      callbackCycles++;
      return 'synchronous';
    }
    const cycles = callbackCycles;
    activeCallbacks.add(param);
    let effect = 'synchronous';
    function visit(node, ancestors = []) {
      if (node.kind === 'DeclRefExpr' && ref(node) === param.id && node.nonOdrUseReason !== 'unevaluated') {
        const use = callbackUse(node, ancestors, fn);
        if (use === 'retained') effect = use;
        else if (use !== 'synchronous' && effect !== 'retained') effect = undefined;
      }
      ancestors.push(node);
      for (const child of children(node)) visit(child, ancestors);
      ancestors.pop();
    }
    visit(body);
    activeCallbacks.delete(param);
    if (cycles === callbackCycles) callbackEffects.set(param, effect);
    return effect;
  }

  function notRetained(fn, index) {
    const owner = declarations.get(fn.id)?.parent;
    const pattern = owner?.kind === 'FunctionTemplateDecl' ? templateFunction(owner) : fn;
    return parameterNotRetained(fn, index) ||
      (pattern !== fn && parameterNotRetained(pattern, index));
  }

  function parameterNotRetained(fn, index) {
    // Redeclarations can name parameters differently, so match by position.
    for (let current = fn; current; current = declarations.get(current.previousDecl)?.node) {
      const params = children(current).filter(child => child.kind === 'ParmVarDecl');
      if (params.slice(0, index + 1).some(param => param.isParameterPack)) return false;
      const param = params[index];
      const end = position(param, 'end');
      if (!end || position(param)?.file !== end.file || locations.get(param)?.macro) continue;
      const source = context.read(end.file);
      const tags = source.directives.notRetained;
      if (!tags.length) continue;
      parameterDelimiter.lastIndex = end.end;
      if (!parameterDelimiter.test(source.cpp.masked)) continue;
      const limit = parameterDelimiter.lastIndex;
      if (tags.some(start => start >= end.end && start < limit)) return true;
    }
    return false;
  }

  // Only instance methods have a receiver lifetime. Clang also represents
  // static methods called with object syntax and free operators as calls.
  function instanceReceiver(call, targets) {
    const member = unwrap(children(call)[0]);
    if (call.kind === 'CXXMemberCallExpr' && member?.kind === 'BinaryOperator' &&
        ['.*', '->*'].includes(member.opcode))
      return { object: children(member)[0], indirect: member.opcode === '->*' };
    const method = declarations.get(callee(call))?.node;
    const methods = method ? [method] : targets.map(target => target.fn);
    if (!methods.length || !methods.every(fn =>
      fn.kind === 'CXXMethodDecl' && fn.storageClass !== 'static' &&
      !children(fn).some(param => param.explicitObjectParameter))) return;
    if (call.kind === 'CXXOperatorCallExpr') return { object: children(call)[1] };
    if (['MemberExpr', 'CXXDependentScopeMemberExpr'].includes(member?.kind) && children(member).length)
      return { object: children(member)[0], indirect: member.isArrow };
    if (call.kind === 'CallExpr' && member?.kind === 'InitListExpr') return { object: member };
  }

  // A storage path starts with a declaration (or a materialized temporary)
  // and follows non-reference fields. A pointer's variable and its pointee
  // have separate lifetimes.
  function storagePath(expr, indirect, fn, seen = new Set()) {
    if (!expr) return;
    const first = children(expr)[0];
    if (expr.kind === 'MaterializeTemporaryExpr' && !indirect) {
      const owner = declarations.get(expr.extendingDecl?.id)?.node;
      if (owner) return [owner];
      if (expr.storageDuration === 'full expression') return [expr];
      return;
    }
    if (transparent.test(expr.kind) && children(expr).length === 1) {
      if (expr.castKind === 'ArrayToPointerDecay') return storagePath(first, false, fn, seen);
      return storagePath(first, indirect, fn, seen);
    }
    if (expr.kind === 'UnaryOperator' && expr.opcode === (indirect ? '&' : '*'))
      return storagePath(first, !indirect, fn, seen);
    if (expr.kind === 'CXXThisExpr' && indirect) return [fn];
    if (expr.kind === 'CXXStaticCastExpr' && expr.valueCategory !== 'prvalue' &&
        ['NoOp', 'DerivedToBase', 'UncheckedDerivedToBase'].includes(expr.castKind))
      return storagePath(first, indirect, fn, seen);
    if (expr.kind === 'CXXMemberCallExpr' && indirect && children(expr).length === 1) {
      const method = declarations.get(callee(expr))?.node;
      if (!method || method.virtual || children(method).some(n => n.kind === 'OverrideAttr')) return;
      const statements = children(callbackBody(callbackDefinition(method)));
      if (statements.length !== 1 || statements[0].kind !== 'ReturnStmt') return;
      let result = unwrap(children(statements[0])[0]);
      if (result?.kind === 'CXXStaticCastExpr' && ['BaseToDerived', 'NoOp'].includes(result.castKind))
        result = unwrap(children(result)[0]);
      const member = unwrap(first);
      if (result?.kind === 'CXXThisExpr' && member?.kind === 'MemberExpr')
        return storagePath(children(member)[0], member.isArrow, fn, seen);
      return;
    }
    if (expr.kind === 'ArraySubscriptExpr' && !indirect) {
      const array = storagePath(first, true, fn, seen);
      if (array) return [...array, expr];
      return;
    }
    if (expr.kind === 'MemberExpr' && !indirect) {
      const field = declarations.get(expr.referencedMemberDecl)?.node;
      if (field?.kind !== 'FieldDecl' || reference(type(field)) ||
          declarations.get(field.id)?.parent?.tagUsed === 'union') return;
      const base = storagePath(first, expr.isArrow, fn, seen);
      if (base) return [...base, field];
      return;
    }
    if (expr.kind === 'InitListExpr' && expr.valueCategory === 'prvalue' && !indirect) return [expr];
    if (expr.kind !== 'DeclRefExpr') return;
    const decl = declarations.get(ref(expr))?.node;
    if (!decl || seen.has(decl) || !['VarDecl', 'ParmVarDecl', 'BindingDecl'].includes(decl.kind)) return;
    if (!indirect && (!reference(type(decl)) || decl.kind === 'ParmVarDecl')) return [decl];
    seen.add(decl);
    if (indirect && !/\bconst\s*$/.test(type(decl))) {
      // A read of a pointer cannot reseat it. A writable use or
      // escape makes the initializer insufficient evidence of the pointee.
      if (declarations.get(decl.id)?.fn !== fn) return;
      for (const read of walk(fn)) {
        if (read.kind !== 'DeclRefExpr' || ref(read) !== decl.id) continue;
        if (parentMap().get(read)?.castKind !== 'LValueToRValue') return;
      }
    }
    return storagePath(children(decl)[0], indirect, fn, seen);
  }

  function outlives(borrow, receiver, fn) {
    if (!borrow || !receiver) return false;
    const [owner] = borrow;
    const [object] = receiver;
    if (owner === object) {
      const index = borrow.findIndex((part, i) => part !== receiver[i]);
      if (index < 0 || index === receiver.length) return true;
      const field = declarations.get(borrow[index].id);
      const sibling = declarations.get(receiver[index]?.id);
      return field?.parent && field.parent === sibling?.parent && field.parent.tagUsed !== 'union' &&
        children(field.parent).indexOf(field.node) < children(field.parent).indexOf(sibling.node);
    }
    const temporary = node => ['MaterializeTemporaryExpr', 'InitListExpr'].includes(node.kind);
    if (temporary(object)) return !temporary(owner);
    if (object.nrvo || object.tls || ['extern', 'static'].includes(object.storageClass) ||
        declarations.get(object.id)?.fn !== fn ||
        (object.kind === 'ParmVarDecl' && reference(type(object)))) return false;
    if ((owner.kind === 'ParmVarDecl' && object.kind !== 'ParmVarDecl' && declarations.get(owner.id)?.fn === fn) ||
        owner.storageClass === 'static' || owner.tls ||
        (owner.kind === 'VarDecl' && !declarations.get(owner.id)?.fn)) return true;
    if (declarations.get(owner.id)?.fn !== fn) return false;
    // In one block locals are destroyed in reverse construction order.
    // Apply the same ordering to a receiver declared inside a nested block.
    const byNode = parentMap();
    const statement = byNode.get(owner);
    const block = byNode.get(statement);
    if (statement?.kind !== 'DeclStmt') return false;
    if (block?.kind !== 'CompoundStmt' && !(children(block)[0] === statement &&
        ['ForStmt', 'IfStmt', 'SwitchStmt', 'WhileStmt'].includes(block?.kind))) return false;
    for (let branch = object; branch; branch = byNode.get(branch)) {
      if (byNode.get(branch) === statement)
        return children(statement).indexOf(owner) < children(statement).indexOf(branch);
      if (byNode.get(branch) === block)
        return children(block).indexOf(statement) < children(block).indexOf(branch);
    }
    return false;
  }

  function callbackUse(value, ancestors, fn, bound = false) {
    if (ancestors.some(node => node.kind === 'LambdaExpr')) return;
    for (let index = ancestors.length - 1; index >= 0; index--) {
      const use = ancestors[index];
      if (transparent.test(use.kind) && unwrap(use) === unwrap(value)) {
        value = use;
        continue;
      }
      // ZmFn owns the closure. Its temporary carries the borrow to the callee.
      if ((use.kind === 'CXXConstructExpr' || use.kind === 'CXXTemporaryObjectExpr') &&
          children(use).length === 1 && children(use)[0] === value &&
          (/^ZmFn</.test(type(use)) || (/^\(lambda at /.test(type(use)) && type(use) === type(unwrap(value))))) {
        value = use;
        continue;
      }
      if ((use.kind === 'MemberExpr' || use.kind === 'CXXDependentScopeMemberExpr') &&
          !use.isArrow && (use.name ?? use.member) === 'operator()' && children(use)[0] === value) {
        value = use;
        continue;
      }
      if (use.kind === 'VarDecl' && use.storageClass === 'static' && index === 2 &&
          ancestors[1].kind === 'DeclStmt' && children(ancestors[0])[0] === ancestors[1]) return 'retained';
      if (!callKinds.test(use.kind)) return;
      if ((use.kind === 'CallExpr' || use.kind === 'CXXMemberCallExpr') && children(use)[0] === value)
        return 'synchronous';
      if (use.kind === 'CXXOperatorCallExpr' && children(use)[1] === value &&
          declarations.get(callee(use))?.node.name === 'operator()') return 'synchronous';
      const { args, targets } = callbackCall(use, fn);
      const arg = args.indexOf(value);
      if (arg < 0) return;
      if (arg === 0 && forwardsReference(targets)) {
        value = use;
        continue;
      }
      const effects = targets.map(target => callbackEffect(target, arg) ??
        (notRetained(target.fn, arg) ? 'synchronous' : undefined));
      if (effects[0] && effects.every(effect => effect === effects[0])) return effects[0];
      if (bound && index === 0 && !effects.includes('retained')) {
        const method = declarations.get(callee(use))?.node;
        if (!targets.length && method?.kind === 'CXXMethodDecl' && notRetained(method, arg)) return 'synchronous';
        return instanceReceiver(use, targets);
      }
      return;
    }
  }

  function callbackParents(node, fn) {
    const parents = [];
    const byNode = parentMap();
    for (let parent = byNode.get(node); parent && parent !== fn && parent.kind !== 'LambdaExpr';
      parent = byNode.get(parent)) parents.push(parent);
    return parents;
  }

  function allocatorOnlyUse({ node, parent }) {
    if (parent?.kind === 'MemberExpr')
      return ['allocator', 'findAllocator'].includes(parent.name);
    if (parent?.kind !== 'UnaryOperator' || parent.opcode !== '&') return false;
    const parents = callbackParents(node);
    const call = parents.find(parent => callKinds.test(parent.kind));
    if (!call) return false;
    // Only classify a direct argument. Other expressions can use the
    // address while evaluating an unrelated call or building an owner.
    const direct = children(call).slice(1).some(arg => unwrap(arg) === parent);
    return direct && /\bIOBufAllocator\s*\*$/.test(type(call));
  }

  function rememberCallback(id, expression) {
    if (!id) return;
    let value = unwrap(expression);
    if (value && ['CXXConstructExpr', 'CXXTemporaryObjectExpr'].includes(value.kind) &&
        /^(?:ZmFn<|\(lambda at )/.test(type(value)) && children(value).length === 1)
      value = unwrap(children(value)[0]);
    const sources = value?.kind === 'LambdaExpr' ? [value] : namedCallbacks.get(ref(value));
    if (!sources) return;
    if (!namedCallbacks.has(id)) namedCallbacks.set(id, new Set());
    for (const closure of sources) namedCallbacks.get(id).add(closure);
  }

  function isFrameworkCall(node, fn, name) {
    const expression = unwrap(children(node)[0]);
    if ((expression?.name ?? expression?.referencedDecl?.name) !== name) return false;
    const { targets } = callbackCall(node, fn);
    return targets.length > 0 &&
      targets.every(({ fn }) => position(fn)?.file === 'zu/src/ZuLib.hh');
  }

  function runtimeContext(node, fn) {
    if (fn.immediate) return false;
    let runtime = !fn.constexpr;
    const byNode = parentMap();
    for (let child = node, parent = byNode.get(child); parent && parent !== fn;
      child = parent, parent = byNode.get(child)) {
      if (nonRuntimeParents.has(parent.kind)) return false;
      if (parent.kind === 'VarDecl' &&
          (parent.constexpr || children(parent).some(child => child.kind === 'ConstInitAttr'))) return false;
      if (parent.isConsteval) {
        if (child === children(parent)[parent.constevalIsNegated ? 1 : 0]) return false;
        runtime = true;
      }
    }
    return runtime;
  }

  function blockingLaunch(launcher, parents) {
    const outer = parents.find(parent => callKinds.test(parent.kind));
    const offset = outer?.kind === 'CXXOperatorCallExpr' ? 1 : 0;
    const receiver = unwrap(children(outer)[offset]);
    const block = type(receiver);
    if (block !== 'ZmBlock<>' && block !== 'ZmBlock<bool>') return;
    const args = children(outer).slice(offset + 1);
    if (args.length !== 1 || unwrap(args[0]) !== launcher) return;
    const target = declarations.get(callee(outer))?.node;
    if (target ? position(target)?.file !== 'zm/src/ZmBlock.hh' :
        outer.kind !== 'CallExpr' || receiver?.kind !== 'InitListExpr' ||
        position(blockTemplate)?.file !== 'zm/src/ZmBlock.hh') return;
    return block;
  }

  function blockPost(launcher, fn, block) {
    // The launcher must submit one shard turn and make no other use of the completion.
    const method = templateFunction(children(children(launcher)[0]).find(child => child.name === 'operator()'));
    const [param] = children(method).filter(child => child.kind === 'ParmVarDecl');
    const statements = children(children(launcher).at(-1));
    if (!param || statements.length !== 1) return;
    const dispatch = unwrap(statements[0]);
    if (!callKinds.test(dispatch?.kind)) return;
    const post = unwrap(children(dispatch)[1]);
    if (post?.kind !== 'LambdaExpr' || children(dispatch).length !== 2) return;

    const target = declarations.get(callee(dispatch));
    const member = unwrap(children(dispatch)[0]);
    const name = target?.node.name ?? spelling(member, 'end');
    if (!/^(?:rx|tx)Run$/.test(name)) return;
    if (target) {
      if (target.record?.name !== 'ZiMultiplex' || position(target.node)?.file !== 'zi/src/ZiMultiplex.hh') return;
    } else {
      if (member?.kind !== 'UnresolvedMemberExpr' || type(children(member)[0]) !== 'ZiMultiplex' ||
          position(multiplexer)?.file !== 'zi/src/ZiMultiplex.hh' ||
          !children(multiplexer).some(child => templateFunction(child)?.name === name)) return;
    }

    // Only accept one direct reference capture and a copy/move of the
    // completion parameter. The callback body must be a series of direct calls.
    const fields = children(children(post)[0]).filter(child => child.kind === 'FieldDecl');
    if (fields.length !== 2) return;
    const index = fields.findIndex(field => reference(type(field)));
    if (index < 0 || captureMode(fields[1 - index])) return;
    const capture = i => {
      const operand = unwrap(children(post)[i + 1]);
      return unwrap(operand?.kind === 'ParenListExpr' ? children(operand)[0] : operand);
    };
    const borrow = capture(index);
    if (borrow?.kind !== 'DeclRefExpr' || !ref(borrow)) return;
    let signal = capture(1 - index);
    if (signal?.kind === 'CallExpr' && isFrameworkCall(signal, method, 'ZuMv') && children(signal).length === 2)
      signal = unwrap(children(signal)[1]);
    if (ref(signal) !== param.id || spelling(fields[1 - index], 'site') !== param.name) return;

    function invocation(expr) {
      const call = unwrap(expr);
      if (!callKinds.test(call?.kind)) return {};
      const [callee, receiver, ...args] = children(call);
      if (call.kind === 'CXXOperatorCallExpr' && unwrap(callee)?.referencedDecl?.name === 'operator()')
        return { target: unwrap(receiver), args };
      return call.kind === 'CallExpr' ? { target: unwrap(callee), args: children(call).slice(1) } : {};
    }
    const usesBorrow = expr => {
      const { target, args } = invocation(expr);
      return ref(target) === ref(borrow) && !args.length;
    };
    const returnsValue = block === 'ZmBlock<bool>';
    let completion, lateUse;
    for (const stmt of children(children(post).at(-1))) {
      if (usesBorrow(stmt)) {
        if (completion) lateUse ??= stmt;
        continue;
      }
      const { target, args } = invocation(stmt);
      if (completion || target?.kind !== 'DeclRefExpr' || target.referencedDecl?.name !== param.name ||
          (returnsValue ? args.length !== 1 || !usesBorrow(args[0]) : args.length !== 0)) return;
      completion = stmt;
    }
    if (!completion) return;
    blockingPosts.set(post.id, { completion, lateUse, borrow,
      owner: backing(borrow, 'object', fn, post) });
  }

  function spelling(node, part) {
    const location = position(node, part);
    return location && context.read(location.file).text.slice(location.offset, location.end);
  }

  function inspectLambda(node, fn) {
    if (!fn) return;
    const parents = callbackParents(node, fn);
    const site = position(node);
    const source = context.read(site.file).text;
    const macro = locations.get(node).macro;
    const log = macro && /^ZiLOG(?:_|BT)?\s*\(/.test(source.slice(site.offset));
    const returned = parents.some(parent => parent.kind === 'ReturnStmt') &&
      !parents.some(parent => callKinds.test(parent.kind));
    const dispatch = shardDispatch(node, parents);
    const established = dispatch?.established;
    const stored = parents.some(parent => parent.kind === 'VarDecl' && parent.storageClass === 'static') &&
      !parents.some(parent => callKinds.test(parent.kind));
    const fields = children(children(node)[0]).filter(child => child.kind === 'FieldDecl');
    const block = blockingLaunch(node, parents);
    if (block) blockPost(node, fn, block);
    const blocked = blockingPosts.get(node.id);
    if (blocked) {
      const { completion, lateUse, borrow, owner } = blocked;
      if (lateUse) report('escaping_callback_borrow', lateUse, lifetime,
        `Deferred callback uses ${borrow.referencedDecl.name} after signaling ZmBlock completion`,
        [completion, owner], { status: owner ? 'proven' : 'needs_review' });
    } else if (log || returned || stored || established) {
      const member = established && !log && !stored && !returned && instanceReceiver(dispatch.parent, []);
      const receiver = member && storagePath(member.object, member.indirect, fn);
      for (const [index, field] of fields.entries()) {
        const mode = captureMode(field);
        if (!mode) continue;
        const capture = children(node)[index + 1];
        const owner = backing(capture, mode, fn, node);
        if (receiver && outlives(mode === 'view' ? owner && [owner] :
            storagePath(capture, mode === 'pointer', fn), receiver, fn)) continue;
        if (owner) report('escaping_callback_borrow', node, log ? memory + '#data-movement-and-initialization' : lifetime,
          mode === 'object' ? `Deferred callback captures automatic storage ${owner.name} by reference` :
            `Deferred callback borrows automatic storage ${owner.name} through a captured ${mode}`,
          [owner], { severity: log ? 'red' : undefined });
      }
    } else if (fields.length && !block) {
      inspectCallbackArgument(node, node, fn, parents, fields);
    }
    if (dispatch) checkShardAccess(node, dispatch);
  }

  function shardDispatch(value, parents) {
    const i = parents.findIndex(parent => callKinds.test(parent.kind));
    if (i < 0) return;
    const call = parents[i];
    const target = declarations.get(callee(call));
    if (!/^(?:rx|tx)(?:Invoke|Run)$/.test(target?.node.name) ||
        !/^(?:ZiMultiplex|ZiConnection)$/.test(target?.record?.name) ||
        !children(call).slice(1).includes(parents[i - 1] ?? value)) return;
    // Track the argument through a direct closure copy or type erasure.
    if (!parents.slice(0, i).every(parent => transparent.test(parent.kind) ||
        (['CXXConstructExpr', 'CXXTemporaryObjectExpr'].includes(parent.kind) &&
          children(parent).length === 1 && /^(?:ZmFn<|\(lambda at )/.test(type(parent))))) return;
    const shard = target.node.name.slice(0, 2);
    const established = [...walk(target.node)]
      .some(child => child.kind === 'MemberExpr' && child.name === `m_${shard}Thread`);
    return { parent: call, target, shard, established };
  }

  function checkShardAccess(node, dispatch) {
    const { shard, established } = dispatch;
    for (const member of executedNodes(children(node).at(-1), new Set())) {
      const field = access.get(member.referencedMemberDecl);
      if (member.kind !== 'MemberExpr' || !field) continue;
      const declaration = position(field.node);
      if (!declaration) continue;
      const line = context.read(declaration.file).text.slice(declaration.end).split('\n', 1)[0];
      const restricted = /\/\/\s*(Rx|Tx)[ -]only\b/i.exec(line)?.[1].toLowerCase();
      if (restricted && restricted !== shard)
        report('cross_shard_access', member, 'docs/io.md#cross-shard-handoffs',
          established ?
            `${dispatch.target.node.name} callback accesses ${restricted.toUpperCase()}-only ${member.name}` :
            `Callback accesses ${restricted.toUpperCase()}-only ${member.name}; dispatch context is unresolved`,
          [field.node, dispatch.parent, dispatch.target.node],
          { status: established ? 'proven' : 'needs_review' });
    }
  }

  // Capture initializers execute at construction. A nested closure body runs
  // on this shard only when its call operator is invoked here.
  function *executedNodes(node, seen) {
    if (!node || seen.has(node)) return;
    seen.add(node);
    if (records.test(node.kind) || functions.test(node.kind)) return;
    yield node;
    const operands = children(node);
    for (const child of node.kind === 'LambdaExpr' ? operands.slice(1, -1) : operands)
      yield* executedNodes(child, seen);
    if (callKinds.test(node.kind)) {
      const method = declarations.get(callee(node))?.node;
      let owner = method && declarations.get(method.id)?.parent;
      if (owner?.kind === 'FunctionTemplateDecl') owner = declarations.get(owner.id)?.parent;
      if (method?.name === 'operator()' && owner?.definitionData?.isLambda)
        yield* executedNodes(callbackBody(method), seen);
    }
  }

  function inspectCallbackArgument(closure, value, fn, parents, fields) {
    const callIndex = parents.findIndex((call, i) =>
      (callKinds.test(call.kind) && !(children(call)[1] === (parents[i - 1] ?? value) &&
        forwardsReference(callbackCall(call, fn).targets))));
    if (callIndex < 0) return;
    const call = parents[callIndex];
    const argument = parents[callIndex - 1] ?? value;
    const { args, targets } = callbackCall(call, fn);
    const index = args.indexOf(argument);
    if (index < 0 || (value !== closure && !instanceReceiver(call, targets))) return;
    const effect = callbackUse(value, parents.slice(0, callIndex + 1).reverse(), fn, true);
    if (effect === 'synchronous') return;
    const byReference = fields.some(field => reference(type(field)));
    const borrows = [];
    for (const [i, field] of fields.entries()) {
      const capture = children(closure)[i + 1];
      const mode = captureMode(field);
      if (!mode) continue;
      const owner = mode === 'view' && backing(capture, 'view', fn, closure);
      const path = mode === 'view' ? owner && [owner] : storagePath(capture, mode === 'pointer', fn);
      if (byReference || path) borrows.push({ path,
        name: unwrap(capture)?.referencedDecl?.name ?? unwrap(capture)?.name ?? path?.at(-1)?.name ?? type(field) });
    }
    if (!borrows.length) return;
    const resolved = declarations.get(callee(call))?.node;
    const candidates = targets.length ? targets : resolved && functions.test(resolved.kind) ?
      [{ fn: resolved, params: children(resolved).filter(param => param.kind === 'ParmVarDecl') }] : [];
    const parameters = candidates.map(({ fn, params }) =>
      fn.name + ' argument ' + (index + 1) + (params[index]?.name ? ' (' + params[index].name + ')' : ''));
    const called = unwrap(children(call)[0]);
    const destination = [...new Set(parameters)].join(' or ') ||
      (called?.name ?? called?.referencedDecl?.name ?? 'unresolved callee') + ' argument ' + (index + 1);
    if (effect?.object) {
      const receiver = storagePath(effect.object, effect.indirect, fn);
      const uncertain = borrows.find(({ path }) => !outlives(path, receiver, fn));
      if (!uncertain) return;
      const object = unwrap(effect.object);
      const receiverName = receiver?.at(-1)?.name ?? object?.referencedDecl?.name ?? object?.name ?? type(object);
      const reason = receiver ? 'capture lifetime relative to receiver ' + receiverName :
        'lifetime of ' + (effect.indirect ? 'pointee of ' : 'receiver ') + receiverName;
      report('escaping_callback_borrow', value, lifetime,
        `Callback borrowing ${uncertain.name} passed to ${destination}: ${reason} is unresolved`,
        [uncertain.path?.at(-1), receiver?.at(-1), ...candidates.map(target => target.fn)], { status: 'needs_review' });
      return;
    }
    if (effect === 'retained') {
      for (const [i, field] of fields.entries()) {
        const mode = captureMode(field);
        if (!mode) continue;
        const owner = backing(children(closure)[i + 1], mode, fn, closure);
        if (owner) {
          report('escaping_callback_borrow', value, lifetime,
            mode === 'object' ? `Callee retains a callback that captures automatic storage ${owner.name} by reference` :
              `Callee retains a callback that borrows automatic storage ${owner.name} through a captured ${mode}`,
            [owner, ...targets.map(target => target.fn)]);
          return;
        }
      }
    }
    if (byReference) report('escaping_callback_borrow', value, lifetime,
      'Callback borrowing ' + borrows.map(borrow => borrow.name).join(', ') + ' passed to ' + destination +
        (candidates.length ? ': callback retention is unresolved' : ': callee binding is unresolved'),
      candidates.map(target => target.fn), { status: 'needs_review' });
  }

  function parentMap() {
    parents ??= new Map(entries.map(entry => [entry.node, entry.parent]));
    return parents;
  }

  function nullTest(condition) {
    const node = unwrap(condition);
    if (node?.kind === 'UnaryOperator' && node.opcode === '!') return ref(children(node)[0]);
    if (node?.kind === 'CXXOperatorCallExpr') {
      const operation = declarations.get(callee(node));
      if (operation?.node.name === 'operator!' && /^(?:ZmRef|ZuRef)$/.test(operation.record?.name))
        return ref(children(node)[1]);
    }
    if (node?.kind === 'BinaryOperator' && node.opcode === '==') {
      const [left, right] = children(node);
      if (unwrap(right)?.kind === 'CXXNullPtrLiteralExpr') return ref(left);
      if (unwrap(left)?.kind === 'CXXNullPtrLiteralExpr') return ref(right);
    }
  }

  function inspectNullBranch(node) {
    if (node.hasInit || node.hasVar) return;
    const id = nullTest(children(node)[0]);
    const decl = declarations.get(id);
    if (!decl) return;
    const init = unwrap(children(decl.node)[0]);
    if (!callKinds.test(init?.kind)) return;
    const target = declarations.get(callee(init));
    if (!/^(?:ZmHeap|ZmVHeap|ZmScratch|ZtScratch)$/.test(target?.record?.name) ||
        !/^(?:alloc|allocate|malloc|valloc)$/.test(target.node.name)) return;
    const scope = parentMap().get(node);
    const statements = children(scope);
    const index = statements.indexOf(node);
    if (index > 0 && children(statements[index - 1]).includes(decl.node))
      report('nonnull_heap_check', node, storage, `Null-failure branch on ${target.record.name}::${target.node.name}`,
        [decl.node, target.node], { severity: 'red' });
  }

  function inspectIterator(node) {
    if (!node.hasVar) return;
    const [declaration, , body] = children(node);
    const variable = children(declaration)[0];
    const init = unwrap(children(variable)[0]);
    const target = declarations.get(callee(init));
    if (init?.kind !== 'CXXMemberCallExpr' || target?.node.name !== 'val' ||
        !/Iter/.test(target.record?.name ?? '')) return;
    const first = body?.kind === 'CompoundStmt' ? children(body)[0] : body;
    if (first?.kind === 'IfStmt' && nullTest(children(first)[0]) === variable.id)
      report('redundant_iterator_check', first, control,
        `Successful iterator condition already established ${variable.name}`, [variable, node], { severity: 'amber' });
  }

  function handle(node) {
    const value = unwrap(node);
    if (value?.kind === 'DeclRefExpr') return value.referencedDecl?.id;
    if (value?.kind !== 'MemberExpr') return;
    const owner = unwrap(children(value)[0]);
    const base = owner?.kind === 'CXXThisExpr' ? 'this' : handle(owner);
    if (base && value.referencedMemberDecl) return base + '/' + value.referencedMemberDecl;
  }

  function assignment(node) {
    if (node?.kind === 'BinaryOperator' && node.opcode === '=') return children(node);
    if (node?.kind === 'CXXOperatorCallExpr' && declarations.get(callee(node))?.node.name === 'operator=')
      return children(node).slice(1);
    return [];
  }

  function nullValue(expression) {
    const value = unwrap(expression);
    if (value?.kind === 'CXXNullPtrLiteralExpr' || value?.kind === 'ImplicitValueInitExpr') return true;
    if (['CXXConstructExpr', 'CXXTemporaryObjectExpr'].includes(value?.kind) && /\b(?:ZmRef|ZuRef)\s*</.test(type(value)))
      return !children(value).length || (children(value).length === 1 && nullValue(children(value)[0]));
    return false;
  }

  function clearsHandle(node) {
    const [object, value] = assignment(node);
    if (nullValue(value) && /\b(?:ZmRef|ZuRef)\s*</.test(type(object)))
      return { key: handle(object), operation: node };
    if (node?.kind !== 'CXXMemberCallExpr') return;
    const target = declarations.get(callee(node));
    if (!target) return;
    const member = unwrap(children(node)[0]);
    const receiver = handle(children(member)[0]);
    if (!receiver) return;
    if (/^(?:reset|clr|clear|release)$/.test(target.node.name) && /^(?:ZmRef|ZuRef)$/.test(target.record?.name))
      return { key: receiver, operation: node, evidence: target.node };
    if (target.record?.name !== 'ZiRxContext') return;
    const body = children(target.node).find(child => child.kind === 'CompoundStmt');
    // The callee establishes a definite clear only for direct, unconditional
    // assignments. A later call or write may restore the field.
    for (const expression of children(body).slice().reverse()) {
      const [field, input] = assignment(expression);
      const member = unwrap(field);
      const key = handle(member);
      if (key?.startsWith('this/') && nullValue(input) &&
          /\b(?:ZmRef|ZuRef)\s*</.test(type(member))) {
        return { key: receiver + key.slice(4), operation: node, evidence: expression };
      }
      if (!field) break;
    }
  }

  function dereferenced(node) {
    const operands = children(node);
    if (node.kind === 'CXXOperatorCallExpr' &&
        /^(?:operator->|operator\*)$/.test(declarations.get(callee(node))?.node.name))
      return { key: handle(operands[1]), expression: operands[1] };
    if (node.kind === 'MemberExpr' && node.isArrow)
      return { key: handle(operands[0]), expression: operands[0] };
  }

  function inspectBlock(block) {
    const cleared = new Map();
    const pure = new Map();
    for (const statement of children(block)) {
      const node = unwrap(statement);
      const clear = clearsHandle(node);
      if (clear?.key) {
        cleared.clear();
        cleared.set(clear.key, clear);
        pure.clear();
        continue;
      }

      const local = node.kind === 'DeclStmt' && children(node).every(child => child.kind === 'VarDecl');
      const expr = local && children(node).length === 1 ? unwrap(children(children(node)[0])[0]) : node;
      if (cleared.size && (local || node.kind === 'ReturnStmt' || node.kind === 'CXXMemberCallExpr' ||
          node.kind === 'MemberExpr')) {
        for (const use of walk(expr)) {
          const read = dereferenced(use);
          const clear = cleared.get(read?.key);
          if (clear) {
            const site = position(read.expression);
            const spelling = site ? context.read(site.file).text.slice(site.offset, site.end) : 'handle';
            report('invalidated_handle_use', use, lifetime,
              `Use of ${spelling} after its handle was cleared`, [clear.operation, clear.evidence]);
          }
        }
      }
      // Restrict equivalence to an adjacent straight-line run of declarations
      // initialized with direct, nonvolatile reads or built-in arithmetic.
      const key = local ? pureKey(expr) : undefined;
      if (key !== undefined) {
        if (pure.has(key) && expr.kind === 'BinaryOperator' &&
            [...walk(expr)].some(operand => operand.kind === 'DeclRefExpr'))
          report('repeated_pure_read', expr, control, 'Repeated pure expression with unchanged operands',
            [pure.get(key)], { severity: 'amber' });
        pure.set(key, expr);
      } else pure.clear();

      // Stop on branches, writes and opaque calls. Without interprocedural
      // alias information they can change which storage a handle denotes.
      if (!local || [...walk(node)].some(child =>
        callKinds.test(child.kind) || child.kind === 'CXXConstructExpr' ||
        child.kind === 'LambdaExpr' || child.kind === 'CXXNewExpr')) cleared.clear();
    }
  }

  function pureKey(expression) {
    const node = unwrap(expression);
    if (!node || /\bvolatile\b/.test(type(node))) return;
    if (node.kind === 'DeclRefExpr' && ['VarDecl', 'ParmVarDecl'].includes(node.referencedDecl?.kind))
      return node.referencedDecl.id;
    if (node.kind === 'IntegerLiteral') return `literal:${type(node)}:${node.value}`;
    if (node.kind === 'BinaryOperator' && /^(?:\+|-|\*|\/|%|<<|>>|&|\||\^)$/.test(node.opcode)) {
      const keys = children(node).map(pureKey);
      if (keys.every(key => key !== undefined)) return JSON.stringify([node.opcode, type(node), ...keys]);
    }
  }

  function inspectTimers() {
    const timers = new Map();
    const ownerSites = new Map();
    for (const { node, record, fn } of entries) {
      if (node.kind !== 'CXXMemberCallExpr') continue;
      const target = declarations.get(callee(node));
      const owner = declarations.get(fn?.parentDeclContextId)?.node ?? record;
      if (!owner || !target) continue;
      const ownerCalls = ownerSites.get(owner.id) ?? [];
      ownerCalls.push({ node, fn, target: target.node.name });
      ownerSites.set(owner.id, ownerCalls);
      if (target.record?.name !== 'ZmScheduler' || !/^(?:add|del)$/.test(target.node.name)) continue;
      const timer = children(node).slice(1).flatMap(argument => [...walk(argument)])
        .find(argument => argument.kind === 'MemberExpr' && /\bZmScheduler::Timer\b/.test(type(argument)));
      if (!timer) continue;
      const sites = timers.get(timer.referencedMemberDecl) ?? { owner, add: [], del: [] };
      sites[target.node.name].push(node);
      timers.set(timer.referencedMemberDecl, sites);
    }
    for (const { owner, add, del } of timers.values()) {
      if (!add.length) continue;
      const calls = ownerSites.get(owner.id);
      const drains = calls.filter(site => /^(?:invoke|rxInvoke|txInvoke|drain)$/.test(site.target) &&
        /(?:stop|close|final|drain)/i.test(site.fn?.name ?? ''));
      const releases = calls.filter(site => /^(?:reset|release|deref)$/.test(site.target) &&
        /(?:stop|close|final|drain)/i.test(site.fn?.name ?? ''));
      report('timer_teardown', add[0], 'docs/framework.md#timer-teardown',
        `Timer registration. Cancellation sites: ${del.length}, possible drain sites: ${drains.length}, ` +
        `possible release sites: ${releases.length}. Review ordering and shard ownership.`,
        [...add.slice(1), ...del, ...drains.map(site => site.node), ...releases.map(site => site.node)],
        { status: 'needs_review' });
    }
  }
}

export function verifyCppFile(context, { file, source, entry }, active, tags) {
  if (source) {
    inspectSource(context, file);
    if (!file.endsWith('.fbs')) syntax(context, file);
  }
  if (entry) {
    try {
      inspectAst(context, readAst(entry), file, active, tags);
    } catch (error) {
      context.error(file, 'Clang AST analysis', error.message);
      context.gap(file, 'Clang analysis failed; declaration, binding and control-flow checks are uncovered');
    }
  }
}

export function summarizeAst(context, ast) {
  const paths = new Map();
  const macros = [];
  for (const node of walk(ast)) {
    if (node.isImplicit || !node.name || !node.kind.endsWith('Decl') || Buffer.byteLength(node.name) <= 28 ||
        !/^[\p{ID_Start}_][\p{ID_Continue}_]*$/u.test(node.name)) continue;
    const file = (node.loc ?? node.range?.begin)?.expansionLoc?.file;
    if (!file) continue;
    const authored = sourcePath(context.root, file, paths);
    if (context.cppSet.has(authored)) macros.push([authored, node.name]);
  }
  return { macros };
}

export async function prepareCpp(context, selected, schedule, progress) {
  const tasks = new Map(selected.map(file => [file, { file, source: true }]));
  const evidence = new Map();
  const semantic = selected.filter(file => !file.endsWith('.fbs'));
  const active = new Set(semantic);
  const dependencies = new Set();
  const result = { tasks, evidence, active, dependencies };
  if (!semantic.length) return result;
  progress?.activity('GNU Global index');
  const tags = globalIndex(context);
  const planAst = clangCache(context, ast => summarizeAst(context, ast));
  progress?.activity();
  if (!planAst || !tags) {
    for (const file of semantic) context.gap(file, 'C++ semantic checks require GNU Global, Universal Ctags and Clang');
    return result;
  }

  const pending = new Set(semantic.filter(isHeader));
  const paths = new Map();
  async function prepareBatch(files, header = false) {
    const prepared = new Map();
    const builds = new Map();
    for (const file of files) {
      try {
        const { cached, generate } = planAst(file, header);
        if (cached) prepared.set(file, cached);
        else builds.set(file, generate);
      } catch (error) {
        context.error(file, 'Clang AST analysis', error.message);
      }
    }
    progress?.beginBatch(builds.size, 'AST ');
    try {
      await schedule(builds.keys(), async file => {
        progress?.startAst(file);
        try {
          prepared.set(file, await builds.get(file)());
        } catch (error) {
          context.error(file, 'Clang AST analysis', error.message);
        } finally {
          progress?.endAst(file);
        }
      });
    } finally {
      progress?.endBatch();
    }
    for (const file of files) {
      context.consulted.add(file);
      const parsed = prepared.get(file);
      if (!parsed) {
        if (!header)
          context.gap(file, 'Clang analysis failed; declaration, binding and control-flow checks are uncovered');
        continue;
      }
      tasks.get(file).entry = parsed.entry;
      const includes = [];
      for (const [dependency] of parsed.dependencies) {
        const path = sourcePath(context.root, dependency, paths);
        if (!context.cppSet.has(path)) continue;
        context.consulted.add(path);
        if (path !== file) includes.push(path);
        pending.delete(path);
        if (!tasks.has(path)) {
          dependencies.add(path);
          active.add(path);
          tasks.set(path, { file: path, source: true });
        }
      }
      context.compilations[file].includes = includes;
      for (const [source, name] of parsed.summary.macros)
        if (active.has(source) && !evidence.has(name)) evidence.set(name, tags.query(name));
    }
  }
  await prepareBatch(semantic.filter(file => !isHeader(file)));
  await prepareBatch([...pending], true);
  for (const file of pending)
    context.gap(file, 'Clang analysis failed; declaration, binding and control-flow checks are uncovered');
  return result;
}
