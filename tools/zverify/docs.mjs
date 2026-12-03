import { destination, inspectLink, markdown } from './links.mjs';
import { inspectOrganization } from './organization.mjs';

export function prepareDocs(context, selected, old) {
  const active = new Set(selected);
  const affected = new Set([...selected, ...old]);
  const referrers = context.paths.filter(markdown).filter(file => active.has(file) ||
    context.read(file).markdown.links.some(link => affected.has(destination(file, link.url)?.target)));
  return { referrers, active, affected };
}

export function inspectDocLinks(context, file, { active, affected }) {
  for (const link of context.read(file).markdown.links) {
    const dest = destination(file, link.url);
    if (dest && (active.has(file) || affected.has(dest.target))) inspectLink(context, file, link, dest);
  }
}

export { inspectOrganization };
