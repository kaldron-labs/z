# tui mouse capture


## Sessions

- **2026-11-06 21:07:31** — Prevent Codex TUI mouse capture. Changed init_.vim to `set clipboard=unnamedplus`. Verified Neovim loads it with your `tmux-buffer` provider. Ordinary yank and paste now use tmux buffers. In an already-running Neovim, apply it with: ```vim :set clipboard=unnamedplus ``` Reverted to `set clipboard=`. In an already-running Neovim, apply it with `:set clipboard=`.
