import GithubSlugger from 'github-slugger';
import { parseFragment } from 'parse5';
import remarkFrontmatter from 'remark-frontmatter';
import remarkGfm from 'remark-gfm';
import remarkParse from 'remark-parse';
import { unified } from 'unified';

const parser = unified().use(remarkParse).use(remarkGfm).use(remarkFrontmatter);

function *walk(node) {
  yield node;
  for (const child of node.children ?? []) yield* walk(child);
}

function text(node) {
  if (node.type === 'image' || node.type === 'imageReference') return node.alt;
  if (node.type === 'html') return '';
  return node.value ?? (node.children ?? []).map(text).join('');
}

export function parseMarkdown(source) {
  const tree = parser.parse(source);
  const nodes = [...walk(tree)];
  const definitions = new Map();
  for (const node of nodes)
    if (node.type === 'definition' && !definitions.has(node.identifier)) definitions.set(node.identifier, node);
  const anchors = new Set();
  const comments = [];
  const links = [];
  const slugger = new GithubSlugger();
  const used = new Set();
  let frontmatter;
  for (const node of nodes) {
    const offset = node.position?.start.offset;
    switch (node.type) {
      case 'yaml':
        frontmatter = { text: node.value, offset };
        break;
      case 'heading':
        anchors.add(slugger.slug(text(node)));
        break;
      case 'link':
      case 'image':
        links.push({ url: node.url, offset });
        break;
      case 'linkReference':
      case 'imageReference': {
        const definition = definitions.get(node.identifier);
        if (definition) {
          used.add(definition);
          links.push({ url: definition.url, offset });
        }
        break;
      }
      case 'html':
        inspectHtml(node.value, offset, links, anchors, comments);
        break;
    }
  }
  for (const definition of definitions.values())
    if (!used.has(definition)) links.push({ url: definition.url, offset: definition.position.start.offset });
  return { links, anchors, comments: comments.sort((a, b) => a.end - b.end), frontmatter,
    lines: source.split('\n').length };
}

function inspectHtml(source, offset, links, anchors, comments) {
  function inspect(node) {
    const location = node.sourceCodeLocation;
    if (location && node.nodeName === '#comment') {
      const raw = source.slice(location.startOffset, location.endOffset);
      if (raw.startsWith('<!--') && raw.endsWith('-->'))
        comments.push({ body: raw.slice(4, -3), offset: offset + location.startOffset + 4,
          end: offset + location.endOffset });
    }
    for (const { name, value } of node.attrs ?? []) {
      if (name === 'id' || (name === 'name' && node.tagName === 'a')) anchors.add(value);
      if (location && ((name === 'href' && ['a', 'area', 'link'].includes(node.tagName)) ||
          (name === 'src' && ['img', 'source', 'video', 'audio'].includes(node.tagName)))) {
        links.push({ url: value, offset: offset + location.startOffset });
      }
    }
    for (const child of node.childNodes ?? []) inspect(child);
    if (node.content) inspect(node.content);
  }
  inspect(parseFragment(source, { sourceCodeLocationInfo: true }));
}
