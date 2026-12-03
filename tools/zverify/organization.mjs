import { posix } from 'node:path';
import { destination } from './links.mjs';

const archive = 'AGENTS.md#work-archive';
const role = 'EGM.md#contract-scope';

function linksTo(context, from, target) {
  if (!context.exists(from)) return false;
  return context.read(from).markdown.links.some(link => {
    const path = destination(from, link.url)?.target;
    return path === target || path === target.replace(/\/index\.md$/, '');
  });
}

export function inspectOrganization(context, documents, directories) {
  const examined = new Set();
  const artifacts = new Set(documents);
  const children = new Set(directories);
  for (const file of documents) {
    if (!/^arc(?:\/[^/]+){0,2}\/index\.md$/.test(file)) continue;
    const parent = posix.dirname(file);
    const depth = parent.split('/').length;
    if (depth < 3) {
      for (const directory of context.directories)
        if (posix.dirname(directory) === parent) children.add(directory);
    } else {
      for (const artifact of context.paths)
        if (artifact.startsWith(parent + '/') && /\.md$/i.test(artifact)) artifacts.add(artifact);
    }
  }
  function inspectDirectory(directory) {
    if (examined.has(directory)) return;
    examined.add(directory);
    const pieces = directory.split('/');
    const index = `${directory}/index.md`;
    if (pieces.length === 3) {
      const phase = /^(\d{3})_[a-z][a-z0-9]*(?:_[a-z0-9]+)*$/.exec(pieces[2]);
      if (!phase) context.find('archive_phase_name', directory, 0, archive,
        `Phase ${pieces[2]} requires a three-digit number followed by a snake_case name`);
      else {
        const siblings = context.directories.filter(path => posix.dirname(path) === posix.dirname(directory));
        if (siblings.some(path => path !== directory && posix.basename(path).startsWith(phase[1] + '_')))
          context.find('archive_phase_name', directory, 0, archive, `Phase number ${phase[1]} is repeated`);
      }
    }
    if (!context.paths.includes(index))
      context.find('archive_index_file', directory, 0, archive, `Missing ${index}`);
    const parent = posix.dirname(directory) + '/index.md';
    if (context.exists(parent) && !linksTo(context, parent, index))
      context.find('archive_index_entry', directory, 0, archive, `${parent} has no entry for ${directory}`,
        { related: [context.location(parent, 0)] });
    if (pieces.length === 3) inspectDirectory(posix.dirname(directory));
  }

  for (const directory of children) if (directory.startsWith('arc/')) inspectDirectory(directory);
  for (const file of artifacts) {
    const parts = file.split('/');
    const name = parts.at(-1);
    if (parts[0] === 'arc' && parts.length > 1 && file !== 'arc/index.md') {
      const project = parts.slice(0, 2).join('/');
      const phase = parts.slice(0, 3).join('/');
      if (parts.length < 4 && name !== 'index.md')
        context.find('archive_placement', file, 0, archive, 'Archive work artifacts belong under a numbered project phase');
      if (parts.length >= 3) inspectDirectory(project);
      if (parts.length >= 4) {
        inspectDirectory(phase);
        const index = phase + '/index.md';
        if (file !== index && context.exists(index) && !linksTo(context, index, file))
          context.find('archive_index_entry', file, 0, archive, `${index} does not link to this artifact`,
            { related: [context.location(index, 0)] });
      }
    }
    // Check names that explicitly identify themselves as one of the two
    // established document roles. Other documents can have their own titles.
    const text = context.read(file).text;
    if ((/^readme\.md$/i.test(name) && name !== 'README.md') ||
        (/^egm\.md$/i.test(name) && name !== 'EGM.md') ||
        (name === 'README.md' && /^## System Overview\s*$/m.test(text) &&
          /^## (?:Global Invariants|Contract Scope)\s*$/m.test(text)))
      context.find('document_role', file, 0, role,
        'Use README.md for the human entry point and EGM.md for the directory contract');
  }
}
