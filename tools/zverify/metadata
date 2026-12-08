import { parseDocument } from 'yaml';

export const spec = 'https://agentskills.io/specification';

export function inspectMetadata(context, file) {
  const workflow = file.split('/')[1];
  const markdown = context.read(file).markdown;
  const { frontmatter } = markdown;
  const guideline = spec + '#frontmatter';
  const invalid = reason => context.find('skill_frontmatter', file, frontmatter?.offset ?? 0, guideline, reason);
  if (!frontmatter) {
    invalid('Missing YAML frontmatter');
    return;
  }
  const document = parseDocument(frontmatter.text, { strict: true, uniqueKeys: true });
  if (document.errors.length) {
    invalid(document.errors[0].message.split('\n', 1)[0]);
    return;
  }
  let data;
  try {
    data = document.toJS({ maxAliasCount: 20 });
  } catch (error) {
    invalid(error.message);
    return;
  }
  if (!data || typeof data !== 'object' || Array.isArray(data) || Object.getPrototypeOf(data) !== Object.prototype) {
    invalid('Frontmatter must be a YAML mapping');
    return;
  }
  const field = name => {
    const pair = document.contents.items?.find(item => item.key?.value === name);
    return pair?.key?.range ? frontmatter.offset + 4 + pair.key.range[0] : frontmatter.offset;
  };
  if (typeof data.name !== 'string' || data.name.length > 64 || !/^[a-z0-9]+(?:-[a-z0-9]+)*$/.test(data.name))
    context.find('skill_name', file, field('name'), spec + '#name-field',
      'Name must have 1–64 lowercase ASCII letters, digits or single separating hyphens');
  else if (data.name !== workflow)
    context.find('skill_directory_name', file, field('name'), spec + '#name-field',
      `Name ${data.name} differs from workflow directory ${workflow}`);

  if (typeof data.description !== 'string' || !data.description.trim() || [...data.description].length > 1024)
    context.find('skill_description', file, field('description'), spec + '#description-field',
      'Description must be a nonempty string of at most 1024 characters');
  else if (!/\b(?:when|for|if|on)\b/i.test(data.description))
    context.find('skill_trigger', file, field('description'), spec + '#description-field',
      'Review whether the description identifies when to activate the workflow', { status: 'needs_review' });

  if (markdown.lines > 500)
    context.find('progressive_disclosure', file, context.read(file).lineStarts[500], spec + '#progressive-disclosure',
      `Entry point spans ${markdown.lines} lines. Review detailed material for extraction to references.`,
      { status: 'needs_review' });
}
