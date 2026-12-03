# toolchain setup


## Sessions

- [2026-10-17 13-02-39](../../../transcripts/rollout-2026-10-17T13-02-39-01a149f5-0f69-7e90-a81b-ef9c149c1d23.jsonl) — Install toolchain and project deps. Installed and updated the toolchain: Git 2.53.0, Clang 21.1.8, GCC 15.2.0, and GDB 17.1. Installed the project’s core and optional dependencies, including PostgreSQL 18, SQLite 3.46, GTK 3.24, OpenSSL 3.5, PCRE 8.45, and `zpicotls` 1.6 with fusion support. The failure is caused by a stale hard-coded `PNPM_HOME`. Both `.bashrc` and `.profile` point to `/home/count0/.local/share/pnpm`, which doesn’t exist and isn’t writable by `ubuntu`. Consequently, `pnpm bin -g` fails with “Permission denied” before it can install anything.
