import { realpathSync, statSync } from 'node:fs';
import { join, posix, relative } from 'node:path';

export const markdown = file => /\.md$/i.test(file);
export const linkGuideline = 'arc/skills/000_new_environment/plan.md#deliver-the-documentation-integrity-checker';

export function destination(file, url) {
  if (/^(?:[A-Za-z][A-Za-z0-9+.-]*:|\/\/)/.test(url)) return;
  const index = url.indexOf('#');
  const raw = (index < 0 ? url : url.slice(0, index)).split('?', 1)[0];
  try {
    const path = decodeURIComponent(raw);
    const fragment = index < 0 ? '' : decodeURIComponent(url.slice(index + 1));
    const target = path.startsWith('/') ? posix.normalize(path.slice(1)) : path ?
      posix.normalize(posix.join(posix.dirname(file), path)) : file;
    return { target: target === '.' ? '' : target.replace(/\/$/, ''), fragment };
  } catch {
    return { malformed: true };
  }
}

export function inspectLink(context, file, link, dest, baselineAnchors) {
  const { target, fragment, malformed } = dest;
  const resolved = target === undefined ? undefined : join(context.root, target);
  const info = resolved && !target.split('/').includes('..') ? statSync(resolved, { throwIfNoEntry: false }) : undefined;
  const real = info ? relative(context.root, realpathSync(resolved)) : '..';
  if (malformed || !info || real === '..' || /^\.\.[\\/]/.test(real)) {
    context.find('local_link_target', file, link.offset, linkGuideline,
      `Local destination ${JSON.stringify(link.url)} ${malformed ? 'has invalid URL encoding' : 'does not resolve'}`);
  } else if (fragment && info.isFile() && markdown(target) &&
      (!baselineAnchors || baselineAnchors.has(fragment)) &&
      !context.read(target).markdown.anchors.has(fragment)) {
    context.find('local_link_anchor', file, link.offset, linkGuideline,
      `Fragment ${JSON.stringify(fragment)} is absent from ${target} for ${JSON.stringify(link.url)}`,
      { related: [context.location(target, 0)] });
  }
}
