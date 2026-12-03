import { inspectDiscovery } from './discovery.mjs';
import { inspectMetadata, spec } from './metadata.mjs';

export function inspectSkills(context, selected, directories) {
  const workflows = new Set([...directories, ...selected.map(path => path.split('/').slice(0, 2).join('/'))]);
  for (const workflow of workflows) {
    const entry = workflow + '/SKILL.md';
    if (!context.paths.includes(entry))
      context.find('skill_entry_file', workflow, 0, spec + '#directory-structure', `Missing ${entry}`);
    else if (selected.includes(entry) || directories.includes(workflow)) inspectMetadata(context, entry);
  }
  inspectDiscovery(context, workflows);
}
