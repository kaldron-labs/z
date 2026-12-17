In interactive setup, `zconfig.sh` and `zconfig.ps1` offer **Coverage** and
**Profiling** after the **Profile** choice. Both default to off and support
Clang and GCC.
Use `--build-coverage` (`-C`) for Clang source-based coverage or GCC gcov
coverage. Use `--build-profiling` (`-p`) for gprof. The options can be
combined, and the default build directory identifies the enabled modes.
`--no-build-coverage` and `--no-build-profiling` disable them explicitly.
`make test` runs the configured programs and reports their TAP results.
The reporting tools read these outputs after the run.

| Mode | Output and reporting tools |
| --- | --- |
| Clang coverage | Set `LLVM_PROFILE_FILE` to a writable path containing `%m` to give each instrumented binary or library its own `.profraw` file. Merge profiles with `llvm-profdata merge` and pass the result to `llvm-cov report` with the matching executable or library. |
| GCC coverage | The program writes `.gcda` counters beside the compiled objects. Run `gcov` on a matching `.gcda` file to report source coverage. |
| Profiling | Run the executable in a writable directory and pass its `gmon.out` and the executable to `gprof`. Give each execution its own directory to retain separate profiles. |

Windows Clang uses LLD for instrumented builds. If the pinned x64 WinLibs
Clang distribution omits its coverage runtime, `zconfig.ps1` provisions
the matching compiler-rt profile library under `deps`.

Both `zconfig` frontends accept `comp` for the common Zcomp library and
`comp_snappy`, `comp_lz4`, and `comp_zstd` for its plugins. Each plugin
selects the common library and builds its codec from the checkout.
[Zcomp build and installation](../zcomp/README.md#build-and-install)

The `df_pq` component requires the external `libzstd` development package.
Windows setup also provisions Zstandard for the MinGW BFD tools. Linux uses
the selected package scope for application dependencies. Windows reuses an
installed UCRT SDK or provisions the pinned package.

The Parquet adapter builds the bundled csnappy C sources on Linux and
Windows. Zstandard is the only external compression library required.
To build the adapter and run its unit tests on Linux, use these commands.

```sh
./zconfig.sh --non-interactive --components df_pq --test-modules zdf_pq --build-dir build/snappy
cmake --build build/snappy --target zdf_pq-unit-tests
ctest --test-dir build/snappy -L '^zdf_pq-unit$' --output-on-failure
```

On native Windows, run these commands from the repository root.

```powershell
.\zconfig.ps1 --non-interactive --components df_pq --test-modules zdf_pq --build-dir build/snappy-win
cmake --build build/snappy-win --target zdf_pq-unit-tests
ctest --test-dir build/snappy-win -L '^zdf_pq-unit$' --output-on-failure
```

Select `--interop-modules zdf_pq` to provision the Apache Parquet C++ test
peer. Windows setup reuses an installed UCRT64 Arrow SDK or installs it
through MSYS2's `pacman`. For an SDK in a custom location, add the UCRT64
prefix to `CMAKE_PREFIX_PATH` before configuration.

The contributor profile installs Tree-sitter and the C++ grammar with
`zverify` on Linux and Windows. The consumer profile omits the verifier.
[Repository verification](dependencies.md#repository-verification)

Use `--no-db-pq-use-pgxs` to build ZdbPQ for a fresh PostgreSQL database
that uses built-in storage types. The default `--db-pq-use-pgxs` selects
the `uint` and `zof` extension types. The independent `--pgext` option
builds local PostgreSQL server extensions on native Linux.
[PostgreSQL storage and deployment](../zdb_pq/README.md)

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
