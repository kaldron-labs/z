import { existsSync, realpathSync } from 'node:fs';
import { basename, isAbsolute, relative, resolve } from 'node:path';
import { clangCache, globalIndex, readAst } from './ast.mjs';
import { inspectSource, isHeader } from './source.mjs';

const naming = 'docs/style.md#length-and-abbreviations';
const language = 'docs/cpp.md#core-language';
const shape = 'docs/style.md#class-and-struct-shape';
const lifetime = 'docs/io.md#lifetime';
const storage = 'docs/framework.md#storage-and-lifetime';
const control = 'skills/audit/references/control-flow.md';
const memory = 'skills/audit/references/memory.md';
const children = node => node?.inner ?? [];
const type = node => node?.type?.desugaredQualType ?? node?.type?.qualType ?? '';
const reference = value => /&\s*$|\(&&?\)/.test(value);
const span = value => /(?:^|::|\s)ZuSpan\s*</.test(value);
const functions = /^(?:Function|CXXMethod|CXXConstructor|CXXDestructor|CXXConversion)Decl$/;
const records = /^(?:CXXRecordDecl|RecordDecl|ClassTemplateSpecializationDecl)$/;
const callKinds = /^(?:CallExpr|CXXMemberCallExpr|CXXOperatorCallExpr)$/;
const loops = /^(?:ForStmt|CXXForRangeStmt|WhileStmt|DoStmt)$/;
const transparent = /^(?:ParenExpr|ImplicitCastExpr|CXXBindTemporaryExpr|MaterializeTemporaryExpr|ExprWithCleanups|ConstantExpr|CXXFunctionalCastExpr)$/;

function *walk(node) {
  if (!node) return;
  yield node;
  for (const child of children(node)) yield* walk(child);
}

function unwrap(node) {
  while (node && transparent.test(node.kind) && children(node).length === 1) [node] = node.inner;
  return node;
}

function ref(node) {
  return unwrap(node)?.referencedDecl?.id;
}

function callee(node) {
  const expression = unwrap(children(node)[0]);
  return expression?.referencedMemberDecl ?? expression?.referencedDecl?.id;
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
    const location = locate(node.loc);
    const start = locate(node.range?.begin);
    const end = locate(node.range?.end);
    const site = location ?? start;
    if (site && context.cppSet.has(site.file)) {
      locations.set(node, { site, start, end, macro: Boolean((node.loc ?? node.range?.begin)?.expansionLoc) });
      entries.push({ node, ...env });
    }
    if (node.id && node.kind?.endsWith('Decl')) declarations.set(node.id, { node, ...env });
    const isFunction = functions.test(node.kind) || node.kind === 'LambdaExpr';
    const next = {
      parent: node,
      fn: functions.test(node.kind) ? node : env.fn,
      record: records.test(node.kind) && !node.isImplicit ? node : env.record,
      loop: loops.test(node.kind) ? node : isFunction ? undefined : env.loop
    };
    for (const child of children(node)) visit(child, next);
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
    ['named_or_scoped_enum', /\benum\s+(?:class\b|struct\b|[A-Za-z_]\w*\s*(?=[{;:](?!:)))/g],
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
            `Declaration ${name} (${length} bytes)`);
      }
    }
    lineOffset += line.length;
  }
  // These tokens are authored even when a conditional branch was skipped.
  for (const match of masked.matchAll(/^\s*#\s*define\s+([\p{ID_Start}_][\p{ID_Continue}_]*)/gmu)) {
    const name = match[1];
    if (Buffer.byteLength(name) > 28)
      context.find('identifier_length', file, match.index + match[0].lastIndexOf(name), naming,
        `Macro ${name} is ${Buffer.byteLength(name)} bytes`);
  }
}

function inspectAst(context, ast, file, active, tags) {
  const { entries, declarations, locations, position } = indexAst(context, ast, file);
  const access = new Map();
  let parents;
  const names = new Map();
  for (const { node } of entries) {
    if (records.test(node.kind) && !node.isImplicit && node.completeDefinition) {
      let visibility = node.tagUsed === 'class' ? 'private' : 'public';
      let method;
      const data = new Map();
      for (const child of children(node)) {
        if (child.kind === 'AccessSpecDecl') visibility = child.access;
        if (!child.isImplicit && functions.test(child.kind)) method ??= child;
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
      if (node.name) names.set(node.name, node);
    }
  }
  for (const { node, fn, record, loop } of entries) {
    if (node.isImplicit || !active.has(position(node)?.file) &&
        !active.has(position(declarations.get(node.referencedMemberDecl)?.node)?.file)) continue;
    if (node.kind.endsWith('Decl') && node.name && /^[\p{ID_Start}_][\p{ID_Continue}_]*$/u.test(node.name)) {
      const pos = position(node);
      const macro = locations.get(node).macro;
      const source = context.read(pos.file).text;
      if (macro || source.slice(pos.offset, pos.end) === node.name) {
        const length = Buffer.byteLength(node.name);
        if (length > 28) {
          const tag = macro && tags.get(node.name)?.find(hit => hit.file === pos.file &&
            hit.line === context.location(pos.file, pos.offset).line);
          report('identifier_length', node, naming,
            `${macro ? 'Macro expansion declares' : 'Declaration'} ${node.name} (${length} bytes)` +
            (tag ? ' at the invocation indexed by GNU Global' : ''));
        }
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

    if (node.kind === 'ReturnStmt' && fn) {
      const value = children(node)[0];
      const returnType = type(fn).split(/\s*\(/)[0];
      const mode = /&\s*$/.test(returnType) ? 'object' : span(returnType) ? 'view' :
        /\*\s*$/.test(returnType) ? 'pointer' : '';
      const owner = mode && backing(value, mode, fn, node);
      if (owner) report('returned_local_borrow', node, lifetime,
        `Returned ${mode} refers to ${owner.name}, whose storage expires on return`, [owner]);
    }
    if (node.kind === 'MemberExpr' && node.name?.startsWith('m_')) {
      const field = access.get(node.referencedMemberDecl);
      const caller = declarations.get(fn?.parentDeclContextId)?.node ?? record;
      if (field?.visibility === 'private' && !ownsAccess(caller, field.owner) &&
          !relatedClass(caller, field.owner) && !relatedClass(field.owner, caller)) {
        report('friend_member_access', node, shape, `Direct access to private ${field.owner.name}::${node.name}`,
          [field.node], { relatedScope: true });
      }
    }

    if (callKinds.test(node.kind)) {
      const target = declarations.get(callee(node));
      const cls = target?.record;
      if (cls?.name === 'ZmSingleton' && cls.kind === 'ClassTemplateSpecializationDecl' &&
          ['instance', 'get', 'operator*'].includes(target.node.name)) {
        const owner = children(cls).find(child => child.kind === 'TemplateArgument')?.type?.qualType;
        const caller = declarations.get(fn?.parentDeclContextId)?.node ?? record;
        const location = position(node);
        if (owner && (caller?.name !== owner.split('::').at(-1) || isHeader(location.file)))
          report('singleton_lookup', node, storage, `Concrete ${owner} singleton lookup outside its owning .cc accessor`,
            [target.node], { severity: 'red' });
      }
      if (loop && allocating(node))
        report('allocation_in_loop', node, memory + '#heap-allocation',
          'Call executes an allocating new expression inside this loop', [loop, target?.node], { severity: 'amber' });
    }
    if (node.kind === 'CXXNewExpr' && loop && !node.isPlacement)
      report('allocation_in_loop', node, memory + '#heap-allocation',
        'Allocating new expression inside this loop', [loop], { severity: 'amber' });
    if (node.kind === 'VarDecl' || node.kind === 'FieldDecl') {
      if (/\bZmList\s*<\s*ZmRef\s*</.test(type(node))) {
        const list = names.get('ZmList');
        const listFile = context.cppPaths.find(path => path.endsWith('/ZmList.hh'));
        const related = listFile ? context.location(listFile,
          Math.max(0, context.read(listFile).text.search(/\busing\s+Node\s*=/))) : undefined;
        report('extra_container_node', node, memory + '#containers-and-intrusion',
          `${node.name} holds a retained reference in a separate ZmList node; review shared ownership`,
          [list], { status: 'needs_review', severity: 'amber', extra: related ? [related] : [] });
      }
    }
    if (node.kind === 'LambdaExpr') inspectLambda(node, fn);
    if (node.kind === 'IfStmt') inspectNullBranch(node);
    if (node.kind === 'WhileStmt') inspectIterator(node);
    if (node.kind === 'CompoundStmt') inspectBlock(node);
  }
  inspectTimers();

  function report(rule, node, guideline, evidence, related = [], options = {}) {
    const site = position(node);
    if (!site || (!active.has(site.file) &&
        !(options.relatedScope && related.some(item => active.has(position(item)?.file))))) return;
    const refs = related.map(item => position(item)).filter(Boolean)
      .map(item => context.location(item.file, item.offset));
    context.find(rule, site.file, site.offset, guideline, evidence, {
      related: [...refs, ...options.extra ?? []],
      severity: options.severity,
      status: options.status
    });
  }

  function ownsAccess(caller, owner) {
    for (let current = caller; current; current = declarations.get(current.id)?.record)
      if (sameClass(current, owner)) return true;
    return false;
  }

  function sameClass(left, right) {
    if (!left || !right) return false;
    if (left === right || left.id === right.id) return true;
    const a = position(left);
    const b = position(right);
    return a && b && left.name === right.name && a.file === b.file && a.offset === b.offset;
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

  function inspectLambda(node, fn) {
    if (!fn) return;
    const parents = [];
    const byNode = parentMap();
    for (let parent = byNode.get(node); parent && parent !== fn; parent = byNode.get(parent)) parents.push(parent);
    const site = position(node);
    const source = context.read(site.file).text;
    const macro = locations.get(node).macro;
    const log = macro && /^ZiLOG(?:_|BT)?\s*\(/.test(source.slice(site.offset));
    const returned = parents.some(parent => parent.kind === 'ReturnStmt') &&
      !parents.some(parent => callKinds.test(parent.kind));
    const dispatch = parents.filter(parent => callKinds.test(parent.kind))
      .map(parent => ({ parent, target: declarations.get(callee(parent)) }))
      .find(({ target }) => /^(?:rx|tx)(?:Invoke|Run)$/.test(target?.node.name) &&
        /^(?:ZiMultiplex|ZiConnection)$/.test(target?.record?.name));
    const shard = dispatch?.target.node.name.slice(0, 2);
    const established = dispatch && [...walk(dispatch.target.node)]
      .some(child => child.kind === 'MemberExpr' && child.name === `m_${shard}Thread`);
    const stored = parents.some(parent => parent.kind === 'VarDecl' && parent.storageClass === 'static') &&
      !parents.some(parent => callKinds.test(parent.kind));
    if (log || returned || stored || established) {
      const fields = children(children(node)[0]).filter(child => child.kind === 'FieldDecl');
      for (const [index, field] of fields.entries()) {
        const mode = reference(type(field)) ? 'object' : /\*\s*$/.test(type(field)) ? 'pointer' :
          span(type(field)) ? 'view' : undefined;
        if (!mode) continue;
        const capture = children(node)[index + 1];
        const owner = backing(capture, mode, fn, node);
        if (owner) report('escaping_callback_borrow', node, log ? memory + '#data-movement-and-initialization' : lifetime,
          mode === 'object' ? `Deferred callback captures automatic storage ${owner.name} by reference` :
            `Deferred callback borrows automatic storage ${owner.name} through a captured ${mode}`,
          [owner], { severity: log ? 'red' : undefined });
      }
    } else if (/^\[\s*&(?:\w|[,\]])/.test(source.slice(site.offset))) {
      const call = parents.find(parent => callKinds.test(parent.kind));
      const target = declarations.get(callee(call))?.node;
      if (call && !children(target).some(child => child.kind === 'CompoundStmt') && call.kind !== 'CXXOperatorCallExpr')
        report('escaping_callback_borrow', node, lifetime,
          'Callback borrows by reference and the callee lifetime is unresolved', [target], { status: 'needs_review' });
    }
    if (!dispatch) return;
    for (const member of walk(children(node).at(-1))) {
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
        if (pure.has(key) && expr.kind !== 'DeclRefExpr')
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
  const friends = [];
  for (const node of walk(ast)) {
    if (node.isImplicit || !node.name) continue;
    const location = node.loc ?? node.range?.begin;
    const macro = location?.expansionLoc && node.kind.endsWith('Decl') && Buffer.byteLength(node.name) > 28 &&
      /^[\p{ID_Start}_][\p{ID_Continue}_]*$/u.test(node.name);
    const record = records.test(node.kind) && node.completeDefinition;
    if (!macro && !record) continue;
    const site = location?.expansionLoc ?? location;
    if (!site?.file) continue;
    const file = sourcePath(context.root, site.file, paths);
    if (!context.cppSet.has(file)) continue;
    if (macro) macros.push([file, node.name]);

    if (!record || !isHeader(file)) continue;
    const fields = [];
    let visibility = node.tagUsed === 'class' ? 'private' : 'public';
    for (const child of children(node)) {
      if (child.kind === 'AccessSpecDecl') visibility = child.access;
      if (visibility === 'private' && child.kind === 'FieldDecl' && !child.isImplicit &&
          child.name?.startsWith('m_')) fields.push(child.name);
    }
    if (!fields.length) continue;
    for (const declaration of children(node)) {
      if (declaration.kind !== 'FriendDecl') continue;
      const friend = children(declaration).find(child => functions.test(child.kind) || records.test(child.kind));
      if (!/^[A-Za-z_]\w*$/.test(friend?.name ?? '') ||
          children(friend).some(child => child.kind === 'CompoundStmt')) continue;
      friends.push([file, friend.name, fields]);
    }
  }
  return { macros, friends };
}

export async function prepareCpp(context, selected, old, schedule, progress) {
  const tasks = new Map(selected.map(file => [file, { file, source: true }]));
  const evidence = new Map();
  const semantic = selected.filter(file => !file.endsWith('.fbs'));
  const active = new Set(semantic);
  const result = { tasks, evidence, active };
  const headers = [...semantic, ...old].filter(isHeader);
  if (!semantic.length && !headers.length) return result;
  progress?.activity('GNU Global index');
  const tags = globalIndex(context);
  const parse = clangCache(context, ast => summarizeAst(context, ast));
  progress?.activity();
  if (!parse || !tags) {
    for (const file of semantic) context.gap(file, 'C++ semantic checks require GNU Global, Universal Ctags and Clang');
    return result;
  }
  const units = new Set(semantic.filter(file => !isHeader(file)));
  const pending = new Set(headers);
  const friends = new Map();
  async function prepareBatch(files, header = false) {
    const prepared = new Map();
    await schedule(files, async file => {
      const phase = `AST ${file}`;
      try {
        prepared.set(file, await parse(file, header, () => progress?.startActivity(phase, 1)));
      } catch (error) {
        context.error(file, 'Clang AST analysis', error.message);
      } finally {
        progress?.endActivity(phase);
      }
    });
    for (const file of files) {
      context.consulted.add(file);
      const parsed = prepared.get(file);
      if (!parsed) {
        context.gap(file, 'Clang analysis failed; declaration, binding and control-flow checks are uncovered');
        continue;
      }
      for (const [source, name] of parsed.summary.macros)
        if (active.has(source) && !evidence.has(name)) evidence.set(name, tags.query(name));
      for (const [source, name, fields] of parsed.summary.friends) {
        if (!active.has(source)) continue;
        const effect = friends.get(name) ?? { headers: new Set(), fields: new Set() };
        effect.headers.add(source);
        for (const field of fields) effect.fields.add(field);
        friends.set(name, effect);
      }
      tasks.set(file, { file, source: tasks.has(file), entry: parsed.entry });
      for (const [dependency] of parsed.dependencies) {
        const path = relative(context.root, dependency).replaceAll('\\', '/');
        if (context.cppSet.has(path)) {
          context.consulted.add(path);
          pending.delete(path);
        }
        const mapped = path.startsWith('.zverify/include/') ?
          context.headerPaths.get(basename(dependency)) : undefined;
        if (mapped) {
          context.consulted.add(mapped);
          if (!header) pending.delete(mapped);
        }
      }
    }
  }
  await prepareBatch(units);
  let reverseIncludes;
  function buildIncludes() {
    if (reverseIncludes) return reverseIncludes;
    reverseIncludes = new Map();
    for (const file of context.cppPaths) {
      if (file.endsWith('.fbs')) continue;
      const source = context.read(file).text;
      for (const match of source.matchAll(/^[ \t]*#[ \t]*include[ \t]*[<"]([^>"]+)[>"]/gm)) {
        const name = basename(match[1]);
        const includers = reverseIncludes.get(name) ?? new Set();
        includers.add(file);
        reverseIncludes.set(name, includers);
      }
    }
    return reverseIncludes;
  }

  if (pending.size) {
    const includers = buildIncludes();
    const candidates = new Map([...pending].map(header => {
      const module = header.split('/')[0];
      const matches = [...includers.get(basename(header)) ?? []].filter(file => !isHeader(file))
        .sort((left, right) => Number(!left.startsWith(module + '/')) - Number(!right.startsWith(module + '/')) ||
          Number(!tags.paths.has(left)) - Number(!tags.paths.has(right)));
      return [header, matches];
    }));
    while (pending.size) {
      const batch = new Set();
      for (const header of pending) {
        const candidate = candidates.get(header).find(file => !units.has(file));
        if (candidate) batch.add(candidate);
      }
      if (!batch.size) break;
      for (const file of batch) units.add(file);
      await prepareBatch(batch);
    }
    await prepareBatch([...pending].filter(file => context.exists(file)), true);
  }

  const visibleFrom = new Map();
  function canInclude(header) {
    if (!visibleFrom.has(header)) {
      const includers = buildIncludes();
      const reachable = new Set([header]);
      const queue = [header];
      while (queue.length) {
        for (const path of includers.get(basename(queue.pop())) ?? []) {
          if (reachable.has(path)) continue;
          reachable.add(path);
          if (isHeader(path)) queue.push(path);
        }
      }
      visibleFrom.set(header, reachable);
    }
    return visibleFrom.get(header);
  }

  const friendUnits = new Set();
  for (const [symbol, { headers: owners, fields }] of friends) {
    const visible = new Set([...owners].flatMap(header => [...canInclude(header)]));
    const definitions = tags.query(symbol).map(hit => hit.file).filter(file => visible.has(file));
    const references = tags.query(symbol, true).map(hit => hit.file).filter(file => visible.has(file));
    const candidates = definitions.some(file => !isHeader(file)) ? definitions : [...references, ...visible];
    for (const file of new Set(candidates)) {
      if (units.has(file) || !context.cppSet.has(file) || isHeader(file)) continue;
      const source = context.read(file).cpp.masked;
      if (!hasIdentifier(source, symbol) ||
          ![...fields].some(field => new RegExp(`(?:->|\\.)\\s*${field}\\b`).test(source))) continue;
      units.add(file);
      friendUnits.add(file);
    }
  }
  await prepareBatch(friendUnits);
  return result;
}

function hasIdentifier(source, name) {
  let offset = source.indexOf(name);
  while (offset >= 0) {
    if (!/[\p{ID_Continue}_]/u.test(source[offset - 1] ?? '') &&
        !/[\p{ID_Continue}_]/u.test(source[offset + name.length] ?? '')) return true;
    offset = source.indexOf(name, offset + name.length);
  }
  return false;
}
