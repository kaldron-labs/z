# Goal

improve `z.config`:

1. rename `z.config` to `zconfig`

2. reorgnize command line options (see `Options` below)

3. add long option names (see `Options` below)

4. prevent `zconfig` from being run as `root` (self check, exits with an error if run as `root`)

5. add an interactive mode when `zconfig` is run on an interactive terminal:
  - the checkout-local executable checks for interactive terminal input on startup, whether launched directly or by zinstall. In unattended mode it uses command-line settings and defaults and skips prompts.
  - when interactive, runs a TUI, prompting for the various options (see below)
    - unless an option is specified on the command line, in which case it is not prompted
    - uses `codex`-style prompting and numbered option navigation/selection
      - user can hit a number (1-N), no need to press return
      - or, user can use up/down arrows (or TAB/shift-TAB) and Enter to select highlighted option
      - or, if a flag (two options, one of which is a "yes"/"enable", the other a "no"/"disable", user can hit y (same as 1) or n (same as 2)
      - default option is always highlighted so the user hitting return immediately selects it and moves on
  - on completion:
    1. downloads and installs any missing dependencies (that failed probing but were selected by the user), prompting for:
      - system-wide or local installation
      - confirmation of `sudo` for system-wide installs
      - if not using a package manager (probed, handles red hat, debian/ubuntu, arch, other mainstream distro families), uses a mktemp for archive download/unpack/build
    2. calls `./configure` in the usual way

## zinstall

Place `zinstall` and `zconfig` together at the repository root. Run `zinstall [DIRECTORY [DEPTH]]` from outside the Z source tree to create a fresh checkout. If the starting working directory is the Z root or any directory beneath it, report the error on stderr and exit nonzero before prompting, cloning or launching zconfig. The directory defaults to `./z` and the clone depth defaults to 1. Both `-h` and `--help` print usage.

Support piping the installer into a shell from an interactive terminal (`curl …/zinstall | sh`). Read the directory prompt from the controlling terminal and pass terminal stdin to the checkout-local zconfig when launching it.

When a controlling terminal is available, offer to edit the proposed directory. Enter, EOF or an absent terminal keeps the supplied directory or its default, `./z`. Use the confirmed directory for the rest of the run. If the confirmed destination already exists, name it on stderr and exit nonzero before invoking Git or zconfig. Otherwise clone `https://github.com/kaldron-labs/z` there with the selected depth. If cloning fails, report the error and exit nonzero immediately. After a successful clone, change into that directory and run `./zconfig` with no arguments.

## Options

Probe-based defaults below apply to native builds. When the target OS differs from the current host OS, zconfig skips all probing and requires an explicit install prefix, compiler, target architecture and applicable SDK settings. The [SDK handoff](sdk_handoff.md) lists the selections and flags.

- target (`-m`) (add `--target` scalar) (`linux` or `windows`) (default probed)
- architecture (`-a`) (add `--architecture` scalar) (default probed)
- compiler (`-L`) (add `--compiler` scalar) (`clang` or `gcc`) (default probed, prefer clang if both available)
- build (`-d`) (`debug` or `release`) (add `--build` scalar) (default `release`)
  - address sanitizer (`-D`) (add `--build-asan` flag) (default off)
  - coverage (`-C`) (add `--build-coverage` flag) (default off)
  - profiling (`-p`) (add `--build-profiling` flag) (default off)
- user-mode TCP stack (add `--zutcp` flag, default on for Linux, unavailable/skipped for Windows)
- packet I/O backends (all unavailable/skipped for Windows)
  - xdp (`--pkt-xdp` flag) (default on for Linux, unavailable for Windows)
  - packet (`--pkt-packet` flag) (default on for Linux, unavailable for Windows)
  - dpdk (`--pkt-dpdk` flag) (default probed)
  - mlx (`--pkt-mlx` flag) (default probed)
  - sf (`--pkt-sf` flag) (default probed)
- network testing options
  - net-filter (`--net-filter` flag) (net filtering, default off for release, on for debug)
  - qlog (`--qlog` flag) (QUIC qlog, default off for release, on for debug)
- database backends:
  - sqlite (`--sqlite` flag) (default probed)
  - postgres (`--postgres` flag) (default probed)
    - build/install extensions (`--pgext` flag) (default per postgres)
- desktop UI
  - gtk (`--gtk` flag) (default probed)
