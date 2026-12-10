# QUIC connection verification

The current Clang debug configuration was reused. The CID record rename and
connection-runtime rename each passed `make -C zquic test` before the client
ownership split. The post-split suite passed 25 executables and 296 tests.
`make -C zquic itest` also passed both integration executables and all 8
tests, including the native Zutcp UDP provider and kernel UDP queue cases.

A fresh build of the runtime fixture passed all 19 cases after adding the
pending-connect and peer-change checks. It exercised the following behaviors.

- A retained stream and writer rejected output after their original
  connection retired. The successor was a different connection and allocated
  the same numeric stream ID.
- Same-peer reconnect reused NEW_TOKEN and a TLS ticket. The resumed STREAM
  was retired after the repeated 0-RTT acknowledgment. Changing the host
  or the UDP destination port in separate attempts caused Retry and left
  early-data bytes at zero.
- Hub stop canceled a queued replacement after an unsuccessful setup. The
  predecessor retired and the stopped link's connection slot was empty.
  A declined connection factory and an attempt after hub stop both notified
  the owning link's failure hook on protocol Rx before installation.
- Multiple server connections shared the listener. Closing one removed its
  routes while a sibling continued exchanging data. Retiring a CID kept the
  connection's sibling CID active.
- Preferred-address migration transferred stream traffic on the existing
  connection. The API fixture kept the original path usable after a
  preferred-address timeout. The native stop fixture drained the listener
  set and replayed the old candidate commit after restart.

Memcheck on the post-split runtime suite returned no memory errors and no
definitely, indirectly, or possibly lost bytes. It covered retained streams,
reconnect, candidate shutdown, and server stop. The QUIC module was staged into a temporary install prefix. The packaging
probe compiled against the installed headers, linked with the installed
debug library, and exited successfully. Both native examples passed
compiler syntax checks.

## HTTP/3

The native H3 fixture passed all nine cases. Its GOAWAY case kept the
first request active while the same destination selected a second native
connection with fresh control streams and an empty QPACK table at creation.
The original request exchanged bytes on its original connection and stream
ID after a local UDP port migration. Hub stop drained both generations.

The HTTP peer fixture passed all seven cases. Caddy served the native
HTTP/3 client, and curl with ngtcp2/nghttp3 transferred a request to the
native HTTP/3 server.

## Configured downstream closure

The configured closure passed all 25 QUIC unit targets, two QUIC integration
targets, 27 HTTP unit targets, seven HTTP integration targets, and eight HTTP
interop targets. A later focused downstream rebuild passed all 22 selected
targets, including native H3, HTTP/3 interop, HTTP server stream and lifecycle
checks, gRPC GOAWAY, and the Go gRPC H2 and H3 peers. The installed QUIC probe
passed through both CMake package discovery and pkg-config after staging the
final client link API.

## QIR

The runner required Python 3.12 because its PyShark version uses the legacy
asyncio child watcher API. The ngtcp2 matrix passed handshake, transfer,
multiplexing, resumption, 0-RTT, and HTTP/3 in both roles. Both
`connectionmigration` cells failed the runner's first-server-packet
PATH_CHALLENGE predicate. The pre-refactor image at revision `3639029f`
failed the identical predicate in both roles with the same runner and peer.
Both directions passed the runner's downloaded-file verification before the
migration predicate failed. With Zquic as server, qlog reported a validated
promotion to port 8443. The ngtcp2 peer logged a contiguous 2,097,152-byte
STREAM range with the matching FIN final size. Packet numbers matched 2,501
STREAM packets sent after promotion to received packets in the peer trace.
The native QUIC preferred-address and live H3 migration fixtures also passed.

The focused matrix covered handshake, transfer, multiplexing, resumption,
0-RTT, HTTP/3, and connection migration. It recorded 45 passes, 6 failures,
and 5 unsupported cases.

| Server | Client | Passed | Failed | Unsupported |
| --- | --- | ---: | --- | --- |
| Zquic | ngtcp2 | 6 | Connection migration | |
| ngtcp2 | Zquic | 6 | Connection migration | |
| Zquic | quiche | 5 | Multiplexing, connection migration | |
| quiche | Zquic | 6 | | Connection migration |
| Zquic | quic-go | 6 | Connection migration | |
| quic-go | Zquic | 6 | | Connection migration |
| Zquic | MsQuic | 5 | Connection migration | HTTP/3 |
| MsQuic | Zquic | 5 | | HTTP/3, connection migration |

The older [QIR reference run](../../../zhttp/interop/README.md#upstream-runner)
also reported the quiche client multiplexing failure and the Zquic server
migration failures with quiche, quic-go, and MsQuic clients.

A focused `connectionmigration` baseline run with the same runner, Python
version, and peer images reproduced all six remaining migration verdicts.

| Peer | Zquic as server, baseline and refactor | Zquic as client, baseline and refactor |
| --- | --- | --- |
| quiche | Failed the single-path check | Unsupported |
| quic-go | Failed the single-path check | Unsupported |
| MsQuic | Failed the single-path check | Unsupported |

In all three Zquic-server pairs, baseline and refactored packet captures
showed the TLS preferred-address parameter advertising port 8443 for both
IPv4 and IPv6. Both simulator interfaces recorded zero client datagrams to
port 8443 for each run. File verification passed in all six server-side
transfers, and the runner reported only the original port 443 path in each.
These baseline-matched results locate the migration verdict at the absence
of a peer probe to the advertised endpoint.

A targeted quiche-client multiplexing rerun against the pre-refactor image at
revision `3639029f` passed. Three consecutive reruns against the refactored
image also passed. All four reruns used the same QUIC Interop Runner revision
`1d6f6554`, Python 3.12 driver, and quiche peer image. On the baseline pass,
the quiche client exited successfully, the runner verified the downloads,
and the server advertised a bidirectional stream limit of 128.

The matrix failure was intermittent. The quiche client timed out after
completing 1,997 of 1,999 requests. Its qlog showed request streams 3824 and
3868 carrying only 10 and 8 bytes respectively, with neither stream sending a
FIN. Both prefixes reached the Zquic server, and all 1,997 response streams
the Zquic server emitted appeared in the quiche receive trace. This case uses
quiche as client and the Zquic server.

## Requirement audit

| Requirement | Evidence |
| --- | --- |
| CID routing and collision | The CID fixture covers active sibling routes, preferred CIDs, reset-token lookup, and bounded tombstone eviction. The runtime fixture sends a UDP Initial that installs its original DCID, then collides on its local CID. It observes the failed connection's disconnect, removal of the new route, and preservation of the live sibling. |
| Server ownership and restart | The server inserts the concrete connection in the active table before publishing routes. On partial admission failure it rolls back only the routes that connection installed. Runtime fixtures close one of two clients and transfer traffic on the other. The preferred-path stop fixture holds a commit across shutdown, replays it after listener restart, and exchanges data on fresh IPv4 and IPv6 connections. Both old server connections report one close. |
| Client reconnect and supersession | Runtime fixtures retain the original connection across reconnect, observe a different allocation and stream ID 0 on both attempts, and reject output from the old stream and writer. The pending-start fixture receives one connection failure for an installed attempt and one link-level failure in each of the empty-factory and post-stop cases. It cancels a queued factory on hub stop during predecessor drain. The Retry fixture also establishes a fresh connection after an invalid setup and queues two replacement requests in one Rx turn while a predecessor remains bound. Only the last factory runs, and the server accepts one replacement. |
| Retry and peer cache | The Retry test retains the original client handle across Retry, checks it against the active link binding, and requires one establishment callback per endpoint and zero client failures. It checks Retry and original CIDs and reuse of the Retry SCID route for the repeated Initial. Same-peer reconnect uses NEW_TOKEN and a TLS ticket and delivers the original 0-RTT stream. Host-only and port-only changes each elicit Retry and deliver zero early bytes. The port check also observes the token present and then cleared on protocol Rx while the host and resolved IP stay fixed. |
| Migration identity and recovery | The native preferred-address variants keep the concrete connection and emit one establishment while exercising exact and changed source tuples, IPv4 and IPv6, old-target send-wait cancellation, and listener reuse. The API fixture forces an incorrect PATH_RESPONSE and timeout, observes exactly one failure and retention of the old path, and retries successfully on the same connection. Packet recovery tests inject old-epoch ACK and loss, verify STREAM/FIN retirement or retransmission, and exclude those bytes from the new controller. The preferred recovery test additionally fences stale PMTU, ECN and congestion updates. |
| Retained operations and owner layout | Stream unit tests cover pending admission released after reset, suppressed delayed producer credit, and queued credit retaining storage through reap. A second check replays an admitted operation after the original connection is released while a successor owns the same stream ID. The old admission count returns to zero and neither stream gains a range or FIN. The runtime test checks post-close output on a retained stream and writer. The common layout fixture samples distinct aligned connection and stream allocations. The runtime checks concrete client and server owner storage on the native path. |
| H3 coexistence and independent peers | The H3 fixture keeps one request and its control streams attached to the original connection across a UDP source-port change while another connection has fresh control streams and QPACK state. It then drains both through hub stop. The configured peer and QIR sections above record resumption, 0-RTT, HTTP/3, and the role-specific migration outcomes. |
| Downstream and installed names | The installed-header probe uses `CIDRoute`, `Cxn` and the client `CliLink`. The gRPC GOAWAY integration fixture uses `H3_::SrvCxn`. A source scan outside the work archive found no remaining references to the retired QUIC runtime or H3 role type names. |

Direct fixtures for these rows are the [CID router](../../../zquic/test/ZquicCIDTest.cc),
[native runtime](../../../zquic/test/ZquicRuntimeTest.cc),
[API](../../../zquic/test/ZquicAPITest.cc),
[recovery](../../../zquic/test/ZquicRecoveryTest.cc),
[stream](../../../zquic/test/ZquicStreamTest.cc),
[layout](../../../zquic/test/ZquicLayoutTest.cc),
[H3 hub](../../../zhttp/test/ZhttpH3HubTest.cc), and
[gRPC client](../../../zgrpc/itest/zgrpcclienttest.cc).

The final focused rebuild passed 19 native runtime, 66 stream, three layout,
and nine H3 hub cases. At Tx retirement the stream clears its borrowed
connection pointer. The retained-stream case then exercises delayed writable
notification, pre-admitted output, packet-backed ingress, receive credit,
and delivery while a successor owns the same stream ID. Memcheck passed all
66 stream cases with zero errors and zero definitely, indirectly, or
possibly lost bytes.

The focused native run passed the held preferred-commit stop case, the
pending-start case, and the Retry case with successful reconnect after an
invalid setup and two queued replacement requests. The focused run selected
those three cases from the runtime fixture. Under Memcheck the same run
reported zero memory errors and zero definitely, indirectly, or possibly
lost bytes. The pending-start case passed. The preferred-stop case and Retry
case reached their UDP handshake deadlines under instrumentation before
exercising the later transitions. The earlier full runtime Memcheck and
the final stream Memcheck cover the completed lifetime paths described above.
A concurrent full runtime Memcheck rerun also reported zero memory errors
and zero definitely, indirectly, or possibly lost bytes. Its functional
failures were in the handshake-loss case, one preferred binding, both
preferred stop cases, the multiple-server-connection case, the successful
Retry case, and the rejected-token case.

The resolved-IP-only branch of the peer-cache comparison was reviewed in
code. The native peer-cache fixture exercises host-only and port-only
changes. Preferred-address timeout and delayed old-epoch ACK and loss are
injected by the API and recovery fixtures. Native and H3 fixtures verify
successful migration and continued traffic.
