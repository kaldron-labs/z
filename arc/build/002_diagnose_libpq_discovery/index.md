# diagnose libpq discovery


## Sessions

- **2026-10-17 15:47:04** — Diagnose libpq discovery. `z.config` enables PostgreSQL by default and passes `--with-pq=yes`. In `configure.ac`, that makes the build require `pkg-config` to find `libpq >= 16`. Your local PostgreSQL install is suitable: it is version 18.6, and its `libpq.pc` is at `~/postgres/lib/pkgconfig/libpq.pc`. `PKG_CONFIG_PATH` fixed the lookup. `./z.config -d -L /usr` completed successfully, and configure found `libpq >= 16` in your local PostgreSQL installation (version 18.6). It also generated the Makefiles and `config.h`.
