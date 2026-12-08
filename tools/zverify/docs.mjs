import { destination, inspectLink, markdown } from './links.mjs';
import { parseMarkdown } from './markdown.mjs';
import { inspectOrganization } from './organization.mjs';

export function prepareDocs(context, selected, old, readBaseline) {
  const active = new Set(selected);
  const affected = new Set([...selected, ...old]);
  const referrers = context.paths.filter(markdown).filter(file => active.has(file) ||
    context.read(file).markdown.links.some(link => affected.has(destination(file, link.url)?.target)));
  const baselineAnchors = new Map();
  if (readBaseline) for (const file of selected.filter(markdown)) {
    const source = readBaseline(file);
    if (source !== undefined) baselineAnchors.set(file, parseMarkdown(source).anchors);
  }
  return { referrers, active, affected, baselineAnchors };
}

export function inspectDocLinks(context, file, { active, affected, baselineAnchors }) {
  for (const link of context.read(file).markdown.links) {
    const dest = destination(file, link.url);
    if (!dest) continue;
    if (active.has(file)) inspectLink(context, file, link, dest);
    else if (affected.has(dest.target))
      inspectLink(context, file, link, dest, baselineAnchors.get(dest.target));
  }
}

export { inspectOrganization };
