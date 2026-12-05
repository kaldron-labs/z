export const cppChecks = [
  'filename_collision',
  'filename_case',
  'filename_prefix',
  'header_guard',
  'identifier_length',
  'returned_local_borrow',
  'line_width',
  'default_lambda_capture',
  'anonymous_namespace',
  'named_or_scoped_enum',
  'integer_constant_macro',
  'ack_nak_spelling',
  'struct_field_order',
  'private_member_prefix',
  'mixed_member_access',
  'friend_member_access',
  'constexpr_span',
  'singleton_lookup',
  'nonnull_heap_check',
  'escaping_callback_borrow',
  'invalidated_handle_use',
  'repeated_pure_read',
  'redundant_iterator_check',
  'allocation_in_loop',
  'extra_container_node',
  'cross_shard_access',
  'timer_teardown',
];

export const documentationChecks = [
  'local_link_target',
  'local_link_anchor',
  'archive_placement',
  'archive_phase_name',
  'archive_index_file',
  'archive_index_entry',
  'document_role',
];

export const skillChecks = [
  'skill_entry_file',
  'skill_frontmatter',
  'skill_name',
  'skill_directory_name',
  'skill_description',
  'skill_trigger',
  'workflow_reachability',
  'reference_reachability',
  'progressive_disclosure',
];

export const checks = new Set([...cppChecks, ...documentationChecks, ...skillChecks]);

export function directiveState(comments, text) {
  let disabled = new Set();
  let stack = [];
  const states = [];
  const suppressed = new Map();
  const notRetained = [];
  const lineStart = offset => offset > 0 ? text.lastIndexOf('\n', offset - 1) + 1 : 0;
  for (const { body, offset, end } of comments) {
    for (const tag of body.matchAll(/@z\{([^{}]*)\}/g)) {
      const start = offset + tag.index;
      const line = lineStart(start);
      const singleLine = line === lineStart(start + tag[0].length - 1);
      const nextStack = stack.slice();
      let nextDisabled = new Set(disabled);
      const local = [];
      let completions;
      let valid = true;
      for (const command of tag[1].split(';')) {
        const trimmed = command.trim();
        const nr = /^nr(?:\(\s*(\d+(?:\s*,\s*\d+)*)\s*\))?$/.exec(trimmed);
        if (nr) {
          completions ??= new Set();
          for (const value of nr[1]?.split(',') ?? []) {
            const index = Number(value);
            if (!Number.isSafeInteger(index)) valid = false;
            completions.add(index);
          }
        } else if (trimmed === 'push') nextStack.push(new Set(nextDisabled));
        else if (trimmed === 'pop' && nextStack.length) nextDisabled = nextStack.pop();
        else {
          const scope = /^(enable|disable):\s+(\w+(?:\s+\w+)*)$/.exec(trimmed);
          const suppress = singleLine &&
            /^suppress:[ \t]*(\w+(?:(?:[ \t]*,[ \t]*|[ \t]+)\w+)*)$/.exec(trimmed);
          const ids = scope ? scope[2].split(/\s+/) :
            suppress ? suppress[1].split(/[ \t]*,[ \t]*|[ \t]+/) : [];
          if (!ids.length || ids.some(id => !checks.has(id))) {
            valid = false;
            break;
          }
          for (const id of ids) {
            if (suppress) local.push(id);
            else if (scope[1] === 'enable') nextDisabled.delete(id);
            else nextDisabled.add(id);
          }
        }
      }
      if (!valid) continue;

      if (completions) notRetained.push({ start, completions });
      if (local.length) {
        const onLine = suppressed.get(line) ?? new Set();
        for (const id of local) onLine.add(id);
        suppressed.set(line, onLine);
      }
      disabled = nextDisabled;
      stack = nextStack;
      states.push({ end, disabled });
    }
  }
  function enabled(id, offset) {
    if (suppressed.size && suppressed.get(lineStart(offset))?.has(id)) return false;
    let low = 0;
    let high = states.length;
    while (low < high) {
      const middle = (low + high) >>> 1;
      if (states[middle].end <= offset) low = middle + 1;
      else high = middle;
    }
    return !states[low - 1]?.disabled.has(id);
  }
  return { enabled, notRetained };
}
