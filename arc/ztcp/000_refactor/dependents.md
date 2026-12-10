# TCP and TLS dependent migration

The [joint release gate](plan.md#dependent-migration-and-joint-release-gate)
covers the native transports, their direct consumers, and the protocols that
use TCP or TLS through HTTP. The [QUIC phase](../../zquic/039_refactor/index.md)
records the HTTP/3 connection API migration.

| Consumer | Source paths and evidence needed |
| --- | --- |
| Classic FIX | [TCP/TLS adapter](../../../zfix/src/ZfixNet.hh), [client](../../../zfix/src/ZfixClient.hh), [server](../../../zfix/src/ZfixServer.hh), [managed and raw integration fixtures](../../../zfix/itest/README.md), [load tools](../../../zfix/util/load_native.hh), [benchmark](../../../zfix/bench/zfixbench.cc), and [typed server example](../../../zfix/example/zfixd.cc). Verify the existing TCP/TLS recovery, replacement, partial-write, and retained-context cases. The session fixture adds deferred attachment and identity refusal with an incumbent. The receive-framer fixture checks each Logon split point and preservation of the coalesced suffix. |
| HTTP over TCP and TLS | [Native adapter](../../../zhttp/src/ZhttpNative.hh), [client](../../../zhttp/src/ZhttpClientImpl.hh), [server](../../../zhttp/src/ZhttpServerImpl.hh), [transport contract fixture](../../../zhttp/test/ZhttpTransportContractTest.cc), and [socket lifecycle fixture](../../../zhttp/itest/zhttplifecycletest.cc). Verify H1, ALPN fallback, H2 multiplexing, and per-connection request and output retirement. |
| gRPC, REST, and WebSocket | [gRPC native suites](../../../zgrpc/itest/CMakeLists.txt), [REST endpoint](../../../zrest/itest/CMakeLists.txt), and [WebSocket H1 hub](../../../zws/test/ZwsH1HubTest.cc). Verify in-flight shutdown and reconnect through the HTTP transport used by each test. |
| JSON-RPC and MCP | [JSON-RPC integrations](../../../zjrpc/itest/CMakeLists.txt) and [MCP integrations](../../../zmcp/itest/CMakeLists.txt). Exercise outstanding calls across disconnect and subsequent HTTP or WebSocket connections. |
| D-Bus and TLS vault | [Native D-Bus connection](../../../zdbus/src/ZdbusConnection.hh), [D-Bus tests](../../../zdbus/test/CMakeLists.txt), and [Secret Service fixture](../../../ztls/test/ZtlsVaultSSTest.cc). D-Bus uses Zi directly. |
| QUIC and H3 | [QUIC native engine](../../../zquic/src/ZquicCxn.hh) and [HTTP/3 peer fixture](../../../zhttp/itest/zhttp3interoptest.cc). Verify shared TLS engine use and H3 handshake, stream, migration, and shutdown. |
| Zutcp and installed headers | [Zutcp examples](../../../zutcp/example), [provider fixtures](../../../zutcp/itest), and [TCP](../../../packaging/tests/network/tcp.cc) and [TLS](../../../packaging/tests/network/tls.cc) SDK probes. Record which provider suites run and rebuild the installed-header consumer. |

## Verification to date

- The focused `ZfixRxFramerTest` run against the current debug libraries passed
  11 subtests, including inspection at every Logon split point and normal
  extraction of the same stream afterward.
- The typed FIX example client and server exchanged an order, two execution
  reports, and a tick over loopback. Both processes exited successfully for
  each of four cases: preselected TCP, late-bound TCP, preselected TLS, and
  late-bound TLS. The TLS runs used a temporary loopback certificate.
- A wire client sent Logon at sequence 1 and NewOrderSingle at sequence 2
  before the managed server attached. It tested both messages in one write
  and a fragmented Logon followed by the order in the same final write,
  over both TCP and TLS. The fragmented cases produced no reply until the
  remaining Logon bytes arrived. Each exchange returned one Logon, two
  execution reports, a tick and Logout at consecutive sequence numbers.
  The server recorded one accepted order and exited successfully in all
  four cases. The example queues its three replies if the order arrives
  while the Tx owner finishes opening. All four passed again under Memcheck
  with no reported memory access or definite, indirect, or possible leak
  errors. Uninitialized-value checks were disabled in that run.
- The configured classic FIX runs passed ingress, raw, recovery, reset, and
  managed session suites on both TCP and TLS, plus the TCP transport suite.
  The managed sessions cover deferred Logon, a denied candidate leaving the
  incumbent usable, and shutdown while physical retirement is held. The TLS
  transport run identified two stale-binding regressions. All ten TLS
  transport cases passed in a focused rerun after the fixes.
- All 73 classic FIX unit tests and the configured QuickFIX interoperability
  suite passed. The latter covered codec, dependency, process, fault,
  security, duplicate, lifecycle, and probe cases.
- The staged SDK passed all four network consumer probes using CMake package
  discovery and again using pkg-config. The TCP and TLS probes compile the
  public declarations for pending and preselected connections.
- HTTP H1, H2, transport-contract, and socket-lifecycle checks passed in the
  configured build. The server-stream driver passed all 38 cases in a focused
  rerun with the fixture's response metadata allocator registered, including
  a chunk whose data shares a receive buffer with its delimiter.
- Zutcp passed its unit and native provider suites and its independent kernel
  TCP interoperability fixture. The app fixture passed the four IPv4 and
  IPv6 AF_XDP/kernel cases for each of TCP and TLS. The FIX AF_XDP suite
  passed across the configured run and the targeted TLS transport rerun.
  The Solarflare and Mellanox wire fixtures are unconfigured.
- The configured TLS and D-Bus verification passed native TLS, D-Bus, and
  GNOME Keyring integration. The final TLS diagnostic correction was also
  checked in the focused FIX AF_XDP transport rerun.
- The standalone TCP client completed three ping/pong exchanges and stopped
  its hub. The native TLS examples completed a two-connection loopback and
  reported TLS 1.3 resumption on the second connection.
- The downstream build found and migrated a remaining HTTP/3 native-type
  reference in the gRPC client fixture. A focused configured run passed
  that fixture, the HTTP/3 hub, HTTP server streaming, and the telemetry
  schema suite. The Zum restart fixture also built and passed after adding
  its missing table definition include.
- After the final header changes, the staged SDK again passed the four
  TCP, TLS, QUIC, and D-Bus probes using both CMake and pkg-config.
  The final install also contained the public SBE and FIXP headers.
- All 12 classic FIX AF_XDP drivers passed against the final native
  headers in private network namespaces. This includes TCP and TLS
  session and transport replacement.
- The final TCP client now starts its hub before submitting a native
  dial. The Zutcp example client, peer utility and AF_PACKET client
  fixture were updated for that lifecycle. The final TCP and TLS
  application provider fixtures and the AF_PACKET exchange passed in
  private namespaces. The privileged rerun also passed the native peer
  pair, the independent kernel peer, the software DPDK fixture, and
  the native pool, stack, IP, multiplexer and UDP fixtures.
- The full configured run passed the HTTP interoperability matrix, Go
  gRPC peers over H2 and H3, JSON-RPC HTTP and WebSocket exchanges,
  REST endpoint and peer tests, and MCP HTTP, WebSocket, stdio and Go
  peer tests. It also passed the QuickFIX suites and telemetry
  agent, routing, and cluster fixtures. Zutcp stage failures caused by
  inherited ownership were covered by the isolated provider reruns.
- JSON-RPC HTTP and WebSocket and MCP WebSocket passed a successor
  check with an outstanding call from a disconnected session. Each
  fixture attempts the old response while the successor has its own
  deferred call, then verifies delivery of the successor's reply. MCP
  also attempts the cancelled batch member's completion after restart.
- Follow-up verification targeted failures from that run. The kernel
  TCP FIX session fixture passed all 62 cases after restoring failed
  DNS notification during explicit disconnect. The gRPC fixture
  passed 16 consecutive 31-case runs after starting ZiLog before its
  worker threads. The Zum restart fixture passed twice in one working
  directory when it allocated a fresh SQLite database per run.
- JSON-RPC stdio passed after registering its allocators before starting
  the mux. Zum OIDC registered the HTTP body allocators before startup
  so dynamic pools could open. That exposed an HTTP retry defect after
  TLS connection refusal. The retry path now uses the configured
  budget and retains the original transport. The isolated OIDC run
  passed all three cases and recorded one retry for each of five
  refused requests. The focused HTTP suite also passed the replayable
  and nonreplayable TLS refusal cases.

The Linux stream-transport gate passed. The complete configured downstream
closure built after the final fixes, and all 22 focused checks passed. The
earlier full suite and the targeted reruns cover the remaining configured
protocols and provider paths. The optional public Binance and gRPC .NET
peers were disabled, and the two vendor packet fixtures were unconfigured.
The [QUIC phase](../../zquic/039_refactor/verification.md) records its
independent runner and peer-specific outcomes.

The final TLS readiness build also passed 125 TLS and FIX unit and
integration checks, the 19-entry FIX interoperability rerun, and 86
QUIC, HTTP, gRPC, JSON-RPC, and MCP downstream checks. [FIX handoff](../../zfix/010_sbe/verification.md)
