import { basename, dirname, extname } from 'node:path';

export const roles = new Set(['src', 'test', 'util', 'itest', 'example', 'bench', 'interop']);
const packetBackends = new Set(['afp', 'dpdk', 'mlx', 'sf', 'xdp']);
const suffix = /\.(?:cc|hh|c|h|cpp|hpp|cxx|hxx|fbs)$/;
export const isHeader = path => /\.(?:hh|h|hpp|hxx)$/.test(path);

export function isPacketBackend(module, role) {
  return module === 'zpkt' && packetBackends.has(role);
}

export function isCpp(path) {
  const [module, role] = path.split('/');
  return /^z[a-z0-9_]+$/.test(module) && (roles.has(role) || isPacketBackend(module, role)) &&
    suffix.test(path) &&
    !/(?:^|\/)(?:generated|fixtures|testdata|node_modules|deps|build)(?:\/|$)/.test(path) &&
    !/(?:_(?:fbs|generated)\.(?:h|hh|hpp)|\.pb\.(?:cc|h)|\.i\.cc)$/.test(path);
}

// Consume literals before comments. Mask tokens without changing source offsets.
export function cppText(text) {
  const comments = [];
  const masked = text.replace(/(?:u8|u|U|L)?R"([^\s()\\]{0,16})\([\s\S]*?\)\1"|(?:u8|u|U|L)?"(?:\\[\s\S]|[^"\\])*"|(?<![\w])(?:u8|u|U|L)?'(?:\\[\s\S]|[^'\\\n])*'|\/\*(?:[\s\S]*?\*\/|[\s\S]*$)|\/\/(?:\\\r?\n|[^\r\n])*/g,
    (token, delimiter, offset) => {
      if (token.startsWith('//') || token.startsWith('/*')) {
        comments.push({
          body: token.startsWith('//') ? token.slice(2) : token.slice(2, -2),
          offset: offset + 2, end: offset + token.length
        });
      }
      return token.replace(/[^\r\n]/g, ' ');
    });
  return { masked, comments };
}

const spelling = 'docs/style.md#casing-and-member-prefixes';

function regexPatterns(text, masked) {
  const spans = [];
  const literal = /(?:\s|\/\*[\s\S]*?\*\/|\/\/[^\r\n]*)*("(?:\\[\s\S]|[^"\\])*")/y;
  for (const call of masked.matchAll(/\bZtREGEX\s*\(/g)) {
    literal.lastIndex = call.index + call[0].length;
    const match = literal.exec(text);
    if (match) spans.push({ start: literal.lastIndex - match[1].length, end: literal.lastIndex });
  }
  return spans;
}

export function inspectSource(context, path) {
  const source = context.read(path);
  const { text } = source;
  const [module, role] = path.split('/');
  const name = basename(path, extname(path));
  const directory = dirname(path);
  const peers = context.cppNames.get(path.toLowerCase()) ?? [];
  if (peers.length > 1) {
    context.find('filename_collision', path, 0, spelling,
      `Case-insensitive filename collision with ${peers.filter(peer => peer !== path).join(', ')}`,
      { related: peers.filter(peer => peer !== path).map(peer => context.location(peer, 0)) });
  }

  const sourceRole = role === 'src' || role === 'test' || isPacketBackend(module, role);
  // The src role permits both component names and lowercase program names.
  const lowercaseSrc = role === 'src' && /^[a-z][a-z0-9_]*$/.test(name);
  const cInterface = lowercaseSrc && /^[a-z][a-z0-9]*_[a-z0-9_]+$/.test(name) &&
    (extname(path) === '.h' || context.exists(`${directory}/${name}.h`));
  if (path.endsWith('.fbs')) {
    if (!/^[a-z][a-z0-9]*(?:_[a-z0-9]+)*$/.test(name))
      context.find('filename_case', path, 0, spelling, `Schema basename ${name} must use snake case`);
    return;
  }
  if (!lowercaseSrc) {
    const casePattern = sourceRole ? /^[A-Z][A-Za-z0-9]*(?:_+|_[a-z]+)?$/ : /^[a-z0-9][a-z0-9_-]*$/;
    if (!casePattern.test(name))
      context.find('filename_case', path, 0, spelling, `Basename ${name} has incorrect casing for ${role}`);
    if (sourceRole && !name.startsWith('Ztc') &&
        !name.toLowerCase().startsWith(module.replaceAll('_', '')))
      context.find('filename_prefix', path, 0, spelling, `Basename ${name} requires the ${module} prefix`);
  }

  if (isHeader(path) && !cInterface) inspectGuard(context, path, source, `${name}_HH`);
  const patterns = regexPatterns(text, source.cpp.masked);
  let pattern = 0;
  let offset = 0;
  for (const line of text.split(/(?<=\n)/)) {
    let width = 0;
    let index = 0;
    for (const char of line.replace(/\r?\n$/, '')) {
      const position = offset + index;
      while (patterns[pattern]?.end <= position) ++pattern;
      if (patterns[pattern]?.start <= position) {
        index += char.length;
        continue;
      }
      if (char === '\t') width += 8 - width % 8;
      else if (!/\p{Mark}/u.test(char)) {
        width += /[\p{Script=Han}\p{Script=Hangul}\p{Script=Hiragana}\p{Script=Katakana}\p{Extended_Pictographic}\uFF01-\uFF60]/u.test(char) ? 2 : 1;
      }
      if (width > 98) break;
      index += char.length;
    }
    if (width > 98)
      context.find('line_width', path, offset + index, 'docs/style.md#multiline-layout',
        'Line exceeds 98 display columns with eight-column tab stops');
    offset += line.length;
  }
}

function inspectGuard(context, path, { text, cpp }, expected) {
  const directives = [...cpp.masked.matchAll(/^[ \t\ufeff]*#[ \t]*(ifn?def|if|define|endif|else|elif)\b([^\r\n]*)/gm)];
  const [opening, define] = directives;
  const guideline = 'docs/style.md#header-layout';
  if (opening?.[1] !== 'ifndef' || opening[2].trim() !== expected ||
      define?.[1] !== 'define' || define[2].trim() !== expected) {
    context.find('header_guard', path, opening?.index ?? 0, guideline,
      `Expected #ifndef and #define with ${expected}`);
    return;
  }
  let depth = 0;
  const closing = directives.find(directive => {
    if (directive[1].startsWith('if')) depth++;
    return directive[1] === 'endif' && --depth === 0;
  });
  if (!closing) {
    context.find('header_guard', path, opening.index, guideline, `Missing closing #endif for ${expected}`);
    return;
  }
  const line = text.slice(closing.index, closing.index + closing[0].length);
  const comment = /(?:\/\/\s*|\/\*\s*)([A-Za-z_]\w*)(?:\s*\*\/)?\s*$/.exec(line);
  if (!comment || comment[1] === expected) return;
  const start = closing.index + comment.index + comment[0].indexOf(comment[1]);
  context.find('header_guard', path, start, guideline, `Closing guard comment names ${comment[1]}; expected ${expected}`, {
    edit: { start, end: start + comment[1].length, expected: comment[1], replacement: expected }
  });
}
