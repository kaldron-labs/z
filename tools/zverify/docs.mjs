import { destination, inspectLink, markdown } from './links.mjs';
import { inspectOrganization } from './organization.mjs';

export function inspectDocs(context, selected, old, directories) {
  const affected = new Set([...selected, ...old]);
  const active = new Set(selected);
  for (const file of context.paths.filter(markdown)) {
    const { links } = context.read(file).markdown;
    for (const link of links) {
      const dest = destination(file, link.url);
      if (dest && (active.has(file) || affected.has(dest.target))) inspectLink(context, file, link, dest);
    }
  }
  inspectOrganization(context, selected, directories);
}
