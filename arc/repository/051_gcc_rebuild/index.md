# gcc rebuild


## Sessions

- **2026-11-28 13:23:57** — Recorded request: use `REBUILD.md` to rebuild with gcc. root cause diagnose and repair any build breakage
- **2026-11-28 13:25:06** — Rebuild with GCC and repair breaks. Sent the Phase 5–7 fixture commands and build dependencies to the coordinator. AF_PACKET, AF_XDP, and DPDK are enabled, and both DPDK software PMDs are installed. The sandbox blocks network namespace setup, so wire verification depends on the privileged host check. The capture shows Linux emitted a bare RST after both FINs were acknowledged. A retransmitted native DATA+FIN acknowledged the kernel FIN, and a subsequent pure ACK reached the already-closed kernel connection. Offline validation confirmed both exact byte streams, both FIN handshakes, and the TFO fallback.
- **2026-11-28 13:25:09** — Rebuild with GCC and repair breaks. `make -C zhttp all` builds the QIR endpoint and fixtures. `make -C zhttp/itest test` runs the QIR configuration, loopback transfer, HTTP/3 interoperability, and script tests. The required local HTTP tools are installed. The H3 response reached the WebSocket parser. The reported `Handshake` error comes later, when the HTTP client closes the established stream. Its drain path converts an unfinished HTTP parser into an error even after the upgraded stream reaches `RemoteClosed`.
- **2026-11-28 13:25:33** — Rebuild with GCC and repair breaks. Mapped the build dependencies for phases 14–18 and reported where Ztc and Zum need staged library builds. PostgreSQL 18.6, GCC PGXS, server headers, and the pinned `pguint128` submodule are present. The current extension recipe already addresses the earlier Python interpreter failure. The PostgreSQL unit suite needs no live database. No builds, tests, or file changes were made.
