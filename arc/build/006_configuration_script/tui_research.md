# A portable terminal menu for zconfig

## Recommendation

Keep the inline numbered-choice menu in zconfig. The separate zinstall script needs only a directory prompt. The menu only needs to display a short list, move a highlight, and return a choice. Use the host's `stty` and byte-reading utilities, with `tput` as an optional source of terminal capabilities. The installer can prompt before cloning, and the configuration menu can run before installing build dependencies. The main cost is owning a small key decoder and testing it on the supported terminals.

## Starting the menu

Parse the CLI first and track which values the caller supplied, including legacy short flags. Probe defaults separately. Ask only applicable, unanswered questions. Resolve the target before Linux-only settings and the build type before its dependent defaults. For a two-choice flag, always show Yes as 1 and No as 2. If the default is off, start the highlight on 2.

When zinstall runs through `curl …/zinstall | sh`, the shell reads program text from stdin. The installer can open `/dev/tty` separately for its directory prompt and redirect the checkout-local child’s stdin from that terminal at handoff. The child runs as an ordinary executable. For its own menu, zconfig checks for terminal input and can duplicate that input onto descriptor 3 for the byte-reading examples below. [rustup shell source](https://github.com/rust-lang/rustup/blob/main/rustup-init.sh)

A controlling terminal establishes capability, not intent. A CI runner can allocate a pseudo-terminal, and a background job can inherit a controlling terminal that it cannot read in the foreground. Provide a way to force unattended behavior before probing the terminal. In unattended runs, apply CLI values and defaults and report missing required or explicitly selected dependencies. A terminal that disappears after prompting starts should cancel the interaction. [GNU C Library job control](https://www.gnu.org/software/libc/manual/html_node/Access-to-the-Terminal.html)

## Reading and displaying a choice

1. Save the exact configuration with `stty -g <&3`. Install cleanup before changing modes. Use `stty -icanon -echo isig min 1 time 0 <&3` so the first byte wakes the reader immediately and Ctrl-C retains its terminal signal behavior. Restore the saved configuration on success, cancellation and trappable exit signals, before running any child that may prompt, including sudo. Handle suspend/resume explicitly or restore and cancel on suspend. [POSIX stty](https://man7.org/linux/man-pages/man1/stty.1p.html)
2. A portable baseline byte reader is `dd bs=1 count=1 <&3 2>/dev/null | od -An -tu1`. Decode the decimal byte after trimming whitespace. This preserves Enter, which shell command substitution would strip if captured as a literal newline. An empty result on the blocking first read means stop. Portable line-oriented `read -r` is suitable for a plain-text fallback. Bash's timed and single-character read options would narrow shell support. The byte reader starts external processes per key. Measure response time on Linux during implementation. [POSIX read](https://man7.org/linux/man-pages/man1/read.1p.html) · [shellect's shell implementation notes](https://github.com/huijunchen9260/shellect#implementation-details)
3. Accept a displayed digit immediately. Accept Y/y and N/n immediately on boolean prompts. Enter (CR or LF) commits the highlighted value. Down or Tab moves forward, Up or Shift-Tab moves back. Keep instant numeric menus within 1–9 choices. If a future architecture list needs ten entries, group it first so pressing 1 remains unambiguous.
4. Decode complete key sequences. Cache the terminal's up, down and back-tab strings (`kcuu1`, `kcud1`, `kcbt`) where available. For common VT terminals also recognize `ESC [ A/B`, `ESC O A/B` and `ESC [ Z`. After an escape prefix, switch to a short continuation timeout, for example `min 0 time 2` (200 ms), then restore blocking mode. Bound the sequence length and consume unknown control sequences as a unit so their embedded digits cannot select an item. Test split sequences over SSH. [ncurses terminfo](https://invisible-island.net/ncurses/man/terminfo.5.html) · [xterm key sequences](https://invisible-island.net/xterm/ctlseqs/ctlseqs.html)
5. Draw one question inline, with a visible marker such as `>` on the current row. Cache cursor-up and clear-to-end-of-line capabilities, and redraw only the menu rows. Keep labels short enough to avoid wrapping and recompute the layout after a resize. If a known VT terminal lacks terminfo, a small set of VT sequences can supply the same controls. On a dumb terminal or one too small to redraw reliably, offer a numbered line prompt with the same default. This fallback requires Enter and should say so. If the terminal sends identical bytes for Tab and Shift-Tab, the script cannot distinguish them. [ncurses terminal capabilities](https://invisible-island.net/ncurses/man/terminfo.5.html)

## Selected references

- Use rustup’s shell installer as zinstall’s code reference for reaching the controlling terminal when the shell reads its script from a pipe. [rustup-init.sh](https://github.com/rust-lang/rustup/blob/main/rustup-init.sh)
- Use shellect as the code reference for reading individual keys, decoding escape sequences and redrawing a menu in POSIX shell. [shellect](https://github.com/huijunchen9260/shellect)
- Use Gum as the visual reference for the inline prompt, spacing and highlighted choice. Keep zconfig’s specified keyboard behavior. [Gum](https://github.com/charmbracelet/gum#choose)

## What was tested

A local Linux pseudo-terminal harness piped shell source into dash, Bash in POSIX mode, and BusyBox ash. Each opened its controlling terminal independently of stdin. All three received digits, y/n, Tab, Enter, an Up sequence and a Shift-Tab sequence, completed a timed read with no input, restored the original terminal attributes on normal exit, and selected the unattended branch when run in a detached session. The probe exercised byte transport and cleanup using the host utilities. It did not run a complete menu.

One portability detail changed the recommendation. With descriptor 3 supplied as a redirection on the menu function call, BusyBox ash reported a bad descriptor in the exit trap. Opening descriptor 3 inside the subshell that owned the trap passed on all three shells.

Before adopting the implementation, exercise the complete menu under a Linux terminal, SSH with and without a pseudo-terminal, and tmux. Include CLI-specified options, immediate digit selection, both arrow encodings, fragmented escape sequences, resize, Ctrl-C during a blocking read, suspend/resume, and a CI run with a pseudo-terminal. Check that cancellation restores the terminal and prevents installation or configuration.

Native MSYS2 implementation and testing are deferred. When that work resumes, check key handling and redraw latency in mintty and Windows Terminal. [MSYS2 terminal documentation](https://www.msys2.org/docs/terminals/)
