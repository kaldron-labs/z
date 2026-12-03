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

export function directiveState(comments) {
  let disabled = new Set();
  let stack = [];
  const states = [];
  for (const { body, end } of comments) {
    const directive = /^zverify\(([^()]*)\)$/.exec(body.trim());
    if (!directive) continue;
    const commands = directive[1].split(';').map(command => command.trim());
    const operands = commands.map(command => /^(enable|disable):\s+(\w+(?:\s+\w+)*)$/.exec(command));
    if (commands.some((command, index) => {
      const operand = operands[index];
      return command !== 'push' && command !== 'pop' &&
        (!operand || operand[2].split(/\s+/).some(id => !checks.has(id)));
    })) continue;

    const nextStack = stack.slice();
    let nextDisabled = new Set(disabled);
    let valid = true;
    for (const [index, command] of commands.entries()) {
      if (command === 'push') nextStack.push(new Set(nextDisabled));
      else if (command === 'pop') {
        if (!nextStack.length) {
          valid = false;
          break;
        }
        nextDisabled = nextStack.pop();
      } else {
        const [, operation, ids] = operands[index];
        for (const id of ids.split(/\s+/)) {
          if (operation === 'enable') nextDisabled.delete(id);
          else nextDisabled.add(id);
        }
      }
    }
    if (!valid) continue;
    disabled = nextDisabled;
    stack = nextStack;
    states.push({ end, disabled });
  }
  return (id, offset) => {
    let low = 0;
    let high = states.length;
    while (low < high) {
      const middle = (low + high) >>> 1;
      if (states[middle].end <= offset) low = middle + 1;
      else high = middle;
    }
    return !states[low - 1]?.disabled.has(id);
  };
}
