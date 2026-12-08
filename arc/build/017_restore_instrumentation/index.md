# Restore zconfig coverage and profiling

The CMake launchers again accept `-C` / `--build-coverage` and
`-p` / `--build-profiling`. Both interactive menus expose **Coverage**
and **Profiling**. Both default to off. Each mode can run independently
or together with the other on Linux and Windows, with either Clang or GCC.
[Configuration guide](../../../docs/zconfig.md) · [Compiler options](../../../cmake/ZInstrumentation.cmake)

## Audit of the final z.config

The reference is `git show d31e0d9b^:z.config`, the last revision of
`z.config` before its replacement. Commit `765df27f` introduced the two
instrumentation switches. Commit `d31e0d9b` carried both into the shell
`zconfig` with long options and interactive prompts. The CMake launchers
arrived in `986c0b7a`. Commit `962edcb8` removed the shell launcher.

| Earlier behaviour | Current behaviour |
| --- | --- |
| `-C` and `-p` | Restored the original compiler-specific coverage formats and gprof. The Windows x64 WinLibs path also handles its missing Clang profile archive and gprof entry points. |
| `-D` | Still selects a debug Clang build with AddressSanitizer. The CMake flags omit the former `-fno-optimize-sibling-calls` and the optional repository-root `.clang-sanitize-ignorelist`. |
| `-k PREFIX` | The prefix switch is gone. Select `--interop-modules fix` and expose the QuickFIX installation through CMake package discovery. |
| `-G`, `-P`, `-K`, `-S` | All four switches still parse. Each fails with the default `all` selection on Linux because the resolver requires the component being disabled. Select a smaller component set whose dependencies exclude that component. |
| `-s` for Solarflare | Today `-s` selects system installation scope. Use `--pkt-sf` to enable Solarflare. Mellanox retains `-M` and also has `--pkt-mlx`. |
| Clustered short flags and attached values | The old `getopts` accepted forms such as `-Cd` and `-ax86-64-v2`. The current parser requires `-C -d` and `-a x86-64-v2`. |
| Release flags | Release targets still receive optimization, debug information and `NDEBUG`. The old `OPTFLAGS` environment variable has no equivalent by that name. CMake accepts `CFLAGS` and `CXXFLAGS` on fresh configuration. |
| Compiler and architecture defaults | The compiler default changed from GCC to Clang. Use `--compiler gcc` explicitly. The x86-64 baseline changed from `x86-64-v2` to `x86-64`. Use `-a x86-64-v2` to restore the earlier setting. |
| Network filtering and QUIC diagnostics | `-F` and `-Q` still select their respective features. These now default on in debug builds. The earlier launcher defaulted them off. |
| `-c`, `-l` | Each current configure uses CMake's `--fresh`. Libtool locking and the MinGW Libtool patch belonged to the removed Autotools build. |
| Target, build type, prefix and help | `-m`, `-d`, a positional prefix, and `-h` remain available. Native configuration now defaults to the host OS and supplies a default prefix. Cross-OS builds require `--toolchain FILE`. |

The historical differences beyond compiler instrumentation are recorded for
separate decisions. [CLI parser](../../../cmake/ZConfigureCLI.cmake) ·
[Target flags](../../../cmake/ZTargets.cmake) · [QuickFIX discovery](../../../zfix/interop/CMakeLists.txt)

## Verification

The native x86-64 Linux and Windows configurations build and execute
`ZuLibTest` and `ZuTimeCTest`. The matrix covers Clang and GCC with coverage
alone, profiling alone, both enabled and both explicitly disabled. Coverage
runs check `llvm-profdata merge` and `llvm-cov report` for Clang and `gcov`
for GCC. Profiling runs check `gprof`. Disabled runs check that the programs
produce neither coverage counters nor `gmon.out`.
