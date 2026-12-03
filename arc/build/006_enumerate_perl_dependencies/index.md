# enumerate perl dependencies


## Sessions

- **2026-11-30 11:42:13** — Enumerate Perl dependencies. `scripts/gtags_hook.pl` is the only standalone Perl script I found in `scripts/` or elsewhere in the checkout, including the `pguint128` submodule. It uses Perl’s core `File::Find` module to list source and schema files for GNU Global. The warning came from the temporary smoke-test directory. I copied `gtags.conf` there and missed `.ctags.d/z.ctags`, which defines the `FlatBuffers` language that `gtags.conf` maps to `.fbs`. Universal Ctags printed the entire `--langmap` argument in its “Unknown language” warning.
