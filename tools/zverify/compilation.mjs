// Read the two Clang compilation database entry formats without executing
// the compiler or passing the recorded command to a shell.
import { readFileSync, statSync } from 'node:fs';
import { basename, dirname, join, resolve } from 'node:path';

function commandWords(command) {
  const words = [];
  let word = '', quoted = '', started = false;
  for (let i = 0; i < command.length; ++i) {
    const c = command[i];
    if (c === '\\' && quoted !== "'") {
      const next = command[i + 1];
      if (next && (quoted ? /["\\]/.test(next) : /[\s"'\\]/.test(next))) {
        word += next;
        ++i;
      } else word += c;
    } else if (quoted) {
      if (c === quoted) quoted = '';
      else word += c;
    } else if (c === '"' || c === "'") quoted = c;
    else if (/\s/.test(c)) {
      if (started) words.push(word);
      word = '';
      started = false;
      continue;
    } else word += c;
    started = true;
  }
  if (quoted) throw new Error('Unterminated quote in compilation command');
  if (started) words.push(word);
  return words;
}

// Translate GNU-driver compile options supported by the analysis driver.
// Reject unhandled options so an incomplete context cannot pass silently.
const driverOption = /^-(?:[DU].+|std=.+|stdlib=.+|-target=.+|m[\w=.+-]+|O[\w]*|g[\w-]*|pthread|ansi|W[\w=+-]*)$/;
const languageOption = /^-f(?:no-)?(?:PIC|pic|PIE|pie|exceptions|rtti|short-wchar|short-enums|wrapv|strict-overflow|unsigned-char|signed-char|math-errno|trapping-math|rounding-math|fast-math|strict-aliasing|omit-frame-pointer|visibility[\w=-]*|constexpr-steps=\d+|template-backtrace-limit=\d+|sanitize=[\w,-]+)$/;
const separateOption = new Set(['-D', '-U', '-I', '-F', '-include', '-imacros',
  '-isystem', '-idirafter', '-iquote', '-isysroot', '--sysroot', '-target', '--target', '-x', '-stdlib']);

function analysisArgs(entry, unit) {
  const words = entry.arguments ?? commandWords(entry.command);
  let index = /^(?:sccache|ccache)(?:\.exe)?$/.test(basename(words[0])) ? 1 : 0;
  const driver = basename(words[index++]);
  const compiler = /^(?:(.+)-)?(?:clang(?:\+\+)?|gcc|g\+\+|cc|c\+\+)(?:-[\d.]+)?(?:\.exe)?$/.exec(driver);
  if (!compiler) throw new Error('Unsupported compilation database compiler ' + driver);
  const args = compiler[1] ? ['--target=' + compiler[1]] : [];
  for (; index < words.length; ++index) {
    const arg = words[index];
    if (['-o', '-MT', '-MQ', '-MF'].includes(arg)) {
      if (++index === words.length) throw new Error('Missing operand for ' + arg);
      continue;
    }
    if (['-c', '-MD', '-MMD', '-MP'].includes(arg) || /^-(?:MF|MT|MQ).+/.test(arg)) continue;
    if (resolve(entry.directory, arg) === unit) continue;
    if (separateOption.has(arg)) {
      if (++index === words.length) throw new Error('Missing operand for ' + arg);
      args.push(arg, words[index]);
      continue;
    }
    if (driverOption.test(arg) || languageOption.test(arg) ||
        /^(?:-I|-F|-isystem|-iquote|-idirafter|-isysroot|--sysroot=).+/.test(arg)) {
      args.push(arg);
      continue;
    }
    throw new Error('Unsupported compilation database argument ' + arg);
  }
  return args;
}

export function compilationDatabase(path) {
  if (statSync(path).isDirectory()) path = join(path, 'compile_commands.json');
  const entries = new Map();
  for (const entry of JSON.parse(readFileSync(path, 'utf8'))) {
    const directory = resolve(dirname(path), entry.directory);
    const unit = resolve(directory, entry.file);
    const commands = entries.get(unit) ?? [];
    commands.push({ ...entry, directory });
    entries.set(unit, commands);
  }
  return {
    path,
    command(unit) {
      let selected;
      for (const entry of entries.get(unit) ?? []) {
        const args = analysisArgs(entry, unit);
        const command = { directory: entry.directory, args };
        if (selected && JSON.stringify(command) !== JSON.stringify(selected))
          throw new Error('Conflicting compilation commands for ' + unit + ' in ' + path);
        selected = command;
      }
      return selected;
    }
  };
}
