# Dashboard overhaul verification

Verification used the existing `build/clang-debug` Linux configuration.

| Area | Passed checks |
| --- | --- |
| Mapped GTK | `ZdashTest` under Xvfb with fatal GTK warnings. The fixture changed sort on existing rows, exercised independent disclosure and nested tables, folded a pinned header within 2,048 heap rows, and checked selection through reconnect, sweep and retirement. |
| Live telemetry | `zdashlivetest` with authenticated WSS, real publisher workers, agent and hub. It exercised same-named TCP and TLS engines with distinct owners, a busy queue and link, late publisher discovery, agent reconnection and shutdown. |
| Capture, schema and forwarding | `ZmWatchTest`, `ZmPolyHashTest`, `ZiMxLoopTest`, `ZtcMgrTest`, `ZtcSchemaTest`, `ZtcAppTest`, `ZtcAgentTest`, `ZtcHubRxTest`, `ztcmsginterop`. |
| TCP, TLS and HTTP | `ZtcpLoopTest`, `ZtlsBufferTest`, `ztlstxpackettest`, `ztlsrxpackettest`, `ZhttpMessageH1TCPTest`. |
| Packet queues | All 12 `zpkt-unit` tests. The `Zpkt_afp`, `Zpkt_dpdk`, `Zpkt_mlx`, `Zpkt_sf` and `Zpkt_xdp` production targets built. |
| Store estimates | `ZdbTelTest`, `ZtcDBTest`, `zdbsltest` and `zdbpqtest`. The PostgreSQL fixture used a private PostgreSQL 18 instance and checked an ordinary role and a role without permission to query `pg_total_relation_size`. |

The mapped fixture used the normal production window and input ring. Its
observations distinguished repeated frames from new samples, cached disk
measurements from current row counts, and lifetime traffic from recent rates.
It checked the palette with both luminance orders and equality while the theme
name stayed fixed.

The mapped fixture passed under Valgrind Memcheck with full leak checking,
the checked-in `zdash/test/fontconfig.valgrind` suppression and
`--errors-for-leak-kinds=definite,indirect --error-exitcode=97`. It recorded
146 partial GTK drains and 103 GTK events while telemetry remained queued.
Memcheck reported zero errors and zero definitely or indirectly lost bytes.
It also reported 43,416 possibly lost bytes in 43 blocks. The allocation
stacks attributed 38,888 bytes to Rust/glycin, 2,608 to Mesa and 1,920 to
glibc TLS. A further 2,838,083 bytes were still reachable at exit.

The Glade layout passed `xvfb-run -a gtk-builder-tool validate
zdash/src/zdash.glade`. `git diff --check` passed. The scoped source verifier
misclassified two C++ locals and an external GTK call in `packRun` as private
declarations. The final review checked those sites against the repository
rules.

The packet checks used the configured software fixtures and production plugin
builds.
