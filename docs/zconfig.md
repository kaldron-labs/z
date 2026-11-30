`zconfig` options (both `.sh` and `.ps1`):
- `--scope SCOPE`
- `SCOPE` values:
  - `system`: installs missing canonical dependencies for all users on local system
  - `user`: installs missing canonical dependencies in user's environment (like `npm -g`)
  - `local`: installs all missing dependencies in a local directory (default)
- `-s` is short for `--scope system`
- `-u` is short for `--scope user`

default `z` clone location is `z` in current working directory (no change)

Linux:
- "canonical" means "available via package manager"
- scopes:
  - `system`: attempt `sudo` with appropriate package manager (`pacman`, `apt`, `dnf`, etc.), fail on error
  - `user`: install in `~/.local/{bin,lib,share,...}`
  - `local`: install in Z-specific `.local` (`.../z/deps/{bin,lib,share,...}`)
- Z tests etc. run with path set to include all scopes

Windows:
- "canonical" means "available via winget"
- non-canonical dependencies are always installed with local scope
- scopes:
  - `system`: attempt `winget --scope machine`, fail on error
  - `user`: `winget --scope user`
  - `local`: install in Z-specific `.local` (`.../z/deps/{bin,lib,share,...}`)
- Z tests etc. run with path set to include all scopes

The Linux and Windows installers accept the same scope options and pass the
selected scope to their configuration scripts. Without an explicit scope,
interactive setup offers a menu with `local` highlighted. Unattended setup
uses the supplied scope or defaults to `local`. On both platforms,
`--non-interactive` suppresses setup menus and still installs missing
dependencies. A failed installation exits nonzero.

Node package dependencies:
- if requested scope is either `system` or `user`, node packages are installed with `user` scope (`npm -g` or `pnpm -g`)
- probe the node package manager, preferring `pnpm` to `npm`
- install `local` scope node package dependencies in `.../z/deps/npm` or `.../z/deps/pnpm` (depending on the node package manager)

Python package dependencies:
- if requested scope is either `system` or `user`, probe for a user-local venv in the path that should be used as `user` scope, falling back to `local` scope
- install `local` scope python packages in a venv named `.../z/deps/python`
