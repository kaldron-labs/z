# Repository scripts

## Local dashboard

[`zdash-local`](zdash-local) starts `zumd` with SQLite, `ztchub`, `ztcagent`,
and `zdash` from a Linux CMake build. It creates fresh credentials, signs in
without opening a browser, and displays live telemetry from the local `zumd`.
All listeners use loopback addresses and dynamically selected ports. The
telemetry publisher's alert archive is disabled. The dashboard reads your
usual GTK theme settings while keeping its credentials and runtime data in
the temporary run directory.

Configure the build with the `dash;telemetry;identity;db_sl` components, then
build the required targets. The launcher accepts any CMake build type.

```sh
./zconfig.sh --non-interactive --build debug --components 'dash;telemetry;identity;db_sl'
cmake --build build/clang-debug --target zumd ztchub ztcagent zdash ZdbSL
scripts/zdash-local build/clang-debug
```

Rebuild these targets together after updating the checkout so the executables
and their shared libraries use the same ABI.

Without a path, the launcher uses `Z_BUILD_DIR`, the current directory if it is
a CMake build, or the build recorded by `zconfig`. It needs Python 3 with
`cryptography`, OpenSSL on `PATH`, and a graphical session. For headless smoke
checks, use `GDK_BACKEND=x11 xvfb-run -a scripts/zdash-local BUILD_DIR`. If you
installed `cryptography` into `deps/python`, invoke the launcher with
`deps/python/bin/python`.

Close the dashboard window or press Ctrl+C to stop the stack. The launcher
removes the database, vaults, certificates, logs, and telemetry data from
`/dev/shm` on shutdown or startup failure.
