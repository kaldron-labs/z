import { destination } from './links.mjs';

const index = 'skills/z-skills/SKILL.md';

export function inspectDiscovery(context, workflows) {
  const files = new Set(context.paths.filter(path => /^skills\/[^/]+\/.+\.md$/i.test(path)));
  const graph = new Map();
  function reachable(start) {
    const visited = new Set();
    const pending = files.has(start) ? [start] : [];
    while (pending.length) {
      const file = pending.pop();
      if (visited.has(file)) continue;
      visited.add(file);
      if (!graph.has(file))
        graph.set(file, context.read(file).markdown.links.flatMap(link => {
          const target = destination(file, link.url)?.target;
          return files.has(target) ? [target] : [];
        }));
      pending.push(...graph.get(file));
    }
    return visited;
  }
  const routes = reachable(index);
  for (const workflow of workflows) {
    const entry = workflow + '/SKILL.md';
    if (!files.has(entry)) continue;
    if (!routes.has(entry))
      context.find('workflow_reachability', entry, 0, index,
        `Workflow has no route from ${index}`,
        { related: [context.location(index, 0)] });
    const references = reachable(entry);
    for (const file of files) {
      if (file.startsWith(workflow + '/references/') && !references.has(file))
        context.find('reference_reachability', file, 0, 'https://agentskills.io/specification#progressive-disclosure',
          `Supporting reference is unreachable from ${entry}`, { related: [context.location(entry, 0)] });
    }
  }
}
