# SDK inputs to configure

Section 2 of the [implementation plan](plan.md) uses this interface. On native builds, zconfig checks the selected SDKs and passes the resulting switches and flags to configure. On cross-builds, it passes the caller’s target SDK selections and flags. An enabled switch is the availability input. Configure derives the corresponding Automake conditional or compile definition from that switch alone. A flag string can legitimately be empty when a header is on the compiler’s default search path.

## Required target inputs

In the tables, a flag stem such as `CK` denotes two environment variables, `CK_CFLAGS` and `CK_LIBS`. Register flag and path inputs with `AC_ARG_VAR` and substitute them into the existing consumers. Preserve the order of flags, including transitive link dependencies. For a direct configure call, omitted include and search flags default to empty. For required libraries, the following are the direct-call link defaults. A supplied value, including an explicitly empty one, takes precedence.

| SDK and native check in zconfig | Configure inputs and direct link defaults | Build consumers |
| --- | --- | --- |
| Concurrency Kit, `ck >= 0.6` | `CK`, `-lck` | Common compile flags and `Z_MT_LIBS` |
| hwloc, `hwloc >= 2` | `HWLOC`, `-lhwloc` | Common compile flags and `Z_MT_LIBS` |
| Original PCRE, link `pcre_compile2` | `PCRE_CPPFLAGS`, `PCRE_LDFLAGS`, `PCRE_LIBS` (default `-lpcre`). Preserve `--with-pcre=PREFIX` as a deterministic include and library path override. | Common compile/link search flags and `Z_ZT_LIBS` |
| c-ares, `libcares` | `CARES`, `-lcares` | Common compile flags and `Z_IO_LIBS` |
| OpenSSL, `libcrypto >= 3.5` and native ML-KEM-768 key generation and encapsulation initialization | `CRYPTO`, `-lcrypto` | Ztls, Zquic and their crypto consumers |
| Platform libraries | Use toolchain `CPPFLAGS` and `LDFLAGS` for extra search paths. Retain the target’s system link list, including BFD and libiberty for Zm, ncurses for Linux Zrl and iconv for MinGW Zt. | Platform substitutions including `Z_MT_LIBS`, `Z_TERM_LIBS` and `Z_ZT_LIBS` |

## Optional target inputs

The switch column gives the configure option name. Each accepts `yes` or `no`, with the QuickFIX prefix form also supported. The defaults in this table apply to direct configure calls. In native zconfig, preserve the proposal’s feature defaults and the existing automatic availability checks for D-Bus, Brotli and the canonical interop SDKs. For disabled features, clear their effective flags and omit their consumers or optional code paths. Keep independent peer SDK flags local to the fixtures that use them.

| Configure switch | Direct default | Flags or paths and their consumer |
| --- | --- | --- |
| `--with-sqlite` | yes | `SQLITE` for the SQLite backend (`sqlite3 >= 3.37`). |
| `--with-pq` | no | `PQ` for the PostgreSQL client backend (`libpq >= 16`). |
| `--enable-pgext` | follows pq | Requires pq. Pass the selected `PG_CONFIG` as a make command-line assignment into both recursive PGXS builds and install rules. Direct default is `pg_config`. Native zconfig verifies server headers and PGXS. Cross callers supply a build-machine-runnable command describing the target installation. |
| `--with-gtk` | no | `GTK` for the GTK UI (`gtk+-3.0 >= 3.24`). |
| `--with-dpdk`, `--with-mlx`, `--with-sf` | no | `DPDK`, `MLX`, `SF` respectively, for their Linux packet modules. Native zconfig checks libdpdk >= 25.11, the required verbs/mlx5 link operations and the ef_vi shared-module link. Preserve the DPDK build definition. |
| `--enable-zutcp`, `--enable-pkt-xdp`, `--enable-pkt-packet` | yes for Linux, no for Windows | Use target `CPPFLAGS` for kernel headers. Gate the corresponding subdirectories and dependent targets. Check common Zpkt headers whenever common Zpkt builds and check AF_XDP/BPF APIs when XDP is enabled. |
| `--with-quickfix` | no | `QUICKFIX` and `QUICKFIX_DICT` for Zfix interop. Accept `yes` with supplied settings or `PREFIX` for the existing include, lib and `share/quickfix/FIX44.xml` layout. Honor explicit path/flag overrides. Native zconfig checks SSL support, linkability and the dictionary. |
| `--with-dbus` | no | `DBUS` for the Linux libdbus peer (`dbus-1`) and `HAVE_DBUS` for peer/interop targets. Z’s own D-Bus library builds independently of this peer SDK. |
| `--with-brotli` | no | `BROTLI` for libbrotlidec and libbrotlienc. Substitute one `ZtlsUseBrotli` value (1 or 0) into both Ztls library and test compilation. Link the enabled library with the supplied flags. Remove both make-time queries. |
| `--with-flatbuffers-interop` | no | `FB_INTEROP` for canonical FlatBuffers >= 24 and `FLATC` for the build-machine schema compiler (direct default `flatc`). Gate the Zfb, Zdb and Ztc interop rules on this switch and use the substituted command for generation. Remove all three make-time pkg-config checks. |
| `--with-protobuf-interop` | no | `PB_INTEROP` for canonical protobuf >= 25 and `HAVE_PB_INTEROP` for the Zpb interop target. |

For an enabled optional SDK, a direct caller supplies its package-specific flags, including transitive libraries as needed. If omitted, use empty compile flags and the conventional link names for simple installations (SQLite `-lsqlite3`, libpq `-lpq`, Brotli `-lbrotlidec -lbrotlienc`, D-Bus `-ldbus-1`, protobuf `-lprotobuf`, FlatBuffers `-lflatbuffers`, QuickFIX `-lquickfix`, MLX `-libverbs -lmlx5`, SF `-l:libciul.so`). GTK and DPDK require the caller’s full package flags. Direct configure may accept the selections and let the first consuming build step report a missing header, library or tool.

Cross-platform zconfig callers explicitly set each applicable optional SDK on or off. Use the proposal’s zconfig feature names for its existing options. For the additional SDKs accept `--[no-]dbus`, `--[no-]brotli`, `--[no-]flatbuffers-interop`, `--[no-]protobuf-interop` and `--[no-]quickfix`; keep `-k PREFIX` as an explicit QuickFIX selection. Document these options after the existing feature groups. Require the listed flag variables for required and enabled SDKs on the cross path, accepting explicitly empty search flags or explicitly supplied prefix-derived values. Require the dictionary and tool paths when their consumers are enabled. An excluded platform feature or disabled parent removes its dependent inputs from the required set.

For example, a direct caller can enable canonical protobuf for Zpb interop and leave D-Bus peer support disabled. Configure translates these selections to `HAVE_PB_INTEROP=true` and `HAVE_DBUS=false` in the Automake conditionals. Only the protobuf interop target receives the supplied flags.

```sh
PB_INTEROP_CFLAGS='-I/opt/protobuf/include' \
PB_INTEROP_LIBS='-L/opt/protobuf/lib -lprotobuf' \
./configure --with-protobuf-interop=yes --with-dbus=no
```

## Acceptance checks

1. Record the switches, flags and tool paths at the configure boundary for native zconfig and a fully specified cross invocation. Put a failing pkg-config recorder first on PATH after handoff. Run configure and the affected make targets and assert the recorder stays empty.
2. For direct configure, exercise omitted, enabled and disabled selections for each optional row. Check the generated conditionals, compile definitions and actual compile/link commands. Include an enabled SDK with empty include flags, a disabled SDK with stale environment flags, and an enabled SDK missing a required header or library.
3. For Ztls, compare the macro in library and test compile commands. For FlatBuffers, run all three interop generation targets with the supplied build-machine flatc. For D-Bus and protobuf, verify peer targets follow their respective switches. For PGXS, place a different pg_config first on PATH and verify both recursive builds and staged installs use the selected one.
