# zconfig and zinstall verification

Acceptance covers the two source scripts, successful configure invocations, and
inspection of the generated Makefiles. Configure ran in temporary source copies
with separate HOME and prefix directories.

- `sh zu/itest/zconfig/run.sh cli` compares the two help spellings, option
  ordering, legacy compiler and instrumentation behavior, and paths with spaces.
- `sh zu/itest/zconfig/run.sh sdk` checks native selection and rejection,
  including an SDK with valid metadata and an unusable link, independent XDP
  gates, the common Linux ingress header requirement, and an ARM baseline fixture.
- `sh zu/itest/zconfig/run.sh cross` checks target spellings, target compiler
  commands, missing inputs, and zero SDK probes before configure.
- `sh zu/itest/zconfig/run.sh deps` checks provider selection for apt-get, dnf,
  pacman and zypper, explicit sudo confirmation, post-install tool detection,
  package failure, and checksum rejection in an isolated fixture.
- `sh zu/itest/zconfig/run.sh tui` compares menu and CLI results, exercises
  navigation and cancellation, and checks terminal restoration under dash,
  Bash in POSIX mode, and BusyBox ash.
- `sh zu/itest/zconfig/run.sh installer` uses a local Git remote. It checks
  clone depth, collisions, failed clone, piped source, and the zero-argument
  terminal and exit-status handoff.

## Isolated configure runs

Native Clang configure used:

```sh
./zconfig --non-interactive -c --compiler clang --build debug \
  --no-net-filter --no-qlog --no-pkt-dpdk --no-pkt-mlx --no-pkt-sf \
  --no-gtk --no-postgres "$isolated/prefix"
```

The resulting public header used debug mode with network filtering and qlog
disabled. The Makefiles used in-tree generator paths and the selected native SDK
flags. See `/tmp/zconfig-configure.g9UByQ5d/final-native.log`.

The MinGW invocation supplied explicit SDK flag variables and a temporary
`Z_BUILD_TOOLS_DIR`. It used `-m --compiler=gcc --architecture=x86-64`,
disabled the optional SDKs and enabled network filtering and qlog. The
generated Makefiles used the Linux build tuple, MinGW host tuple, target
windres and linker flags, and the four build-machine generator paths. Linux
created the source include symlinks. See
`/tmp/zconfig-configure.MitHGROO/final-cross.log`.

Direct configure enabled libpq with PGXS disabled, disabled Zutcp, AF_PACKET,
AF_XDP and SQLite, and enabled the D-Bus, Brotli, and canonical schema peers.
The pkg-config recorder stayed empty. Generated Makefiles retained the
explicit libpq flags, cleared the disabled SQLite flags, agreed on the Brotli
macro, and substituted the supplied flatc executable. See
`/tmp/zconfig-configure.g9UByQ5d/final-direct.log`.

The final acceptance checks ended at configure. Target generation, system
package installation, and full source installations need their own runtime
verification.
