# TCP refactor verification

The configured Linux Clang debug build was reused. The TCP native suite
passed after the physical queue and receive-stream move. The final loop
fixture was also compiled against the same configured libraries and run
directly while the shared build was testing FIX.

| Check | Evidence |
| --- | --- |
| Constructor binding | IPv4 and IPv6 loopback, registered allocation handles, receive credit park and wake, queue telemetry, and data and empty finish under load passed. The fixture also discarded a never-installed factory result and verified tentative link destruction on application Rx. |
| Pending ingress | Fragmented identification, handshake output before attach, coalesced application input delivered once, pending limit, deadline, and listener stop passed. |
| Rebinding and replacement | Same-link binding preserved readiness counts. A → B → A retained the socket and rejected an old writer once. A second peer was parked on receive and queued on transmit before displacement. Its native disconnect callback was held through the move, and its original link owner was released before the delayed native retirement. The moved socket continued sending and receiving, and the displaced socket completed each admitted buffer once. |
| Final send order | A bind ahead of an empty finish rejected that original finish. A finish ahead of the bind closed its own peer and left the occupied target usable. |
| Client dial | An unbound dial published a pending connection, and both stopping a pending connection and stopping a dial before installation drained successfully. |
| Native lifetime | Valgrind Memcheck on the six loop fixture cases reported zero errors and zero definitely, indirectly, or possibly lost bytes. |
| Shared physical transmit queue | The four `ZiTxTest` cases passed with the default admission and error hooks. |
| Direct callers | Syntax checks passed for the TCP example and Zutcp client, server, interoperability utility, AF_PACKET, DPDK, and application fixtures. |
| Kernel FIX | The configured TCP ingress, raw, recovery, reset, managed session and transport drivers passed. Managed session coverage includes fragmented deferred Logon, denied identity retaining the incumbent, and physical replacement. |
| Zutcp | The native suite passed 36 checks across unit, integration and staging. The separately configured native-to-kernel interop fixture passed. The two vendor fixtures skipped because the Solarflare and Mellanox wire fixtures are unconfigured. |
| Application providers | The migrated native application fixture passed IPv4 and IPv6 with each of the kernel and AF_XDP providers, for both TCP and TLS. Both native hubs are started and stopped in the fixture. |
| FIX AF_XDP | The TCP ingress, raw, recovery, reset, managed session and transport drivers passed in a private network namespace. The joint release gate records the TLS and downstream results. |

## Joint handoff audit

The final native audit reproduced two client setup races. A scheduled retry
could reconnect over a link that an unbound dial had already attached. A
native setup result posted before that attachment could also arrive after it.
The application Rx attempt identity now travels with resolver, native factory
and failure work. A successful attachment cancels the link's outstanding retry.
The focused native regression verifies that a superseded socket retires and the
application receives a single readiness notification for the current link.

Client stop also returned before a preselected dial's held native setup result.
That result could then install a connection on the stopped hub. The native
fixture now holds setup across stop and checks that it retires before the stop
callback without publishing logical readiness. The preselected dial holds its
stop barrier through DNS, native setup, and attachment or physical retirement.
The full nine-group loop fixture passed twice against the final TCP source.
Memcheck reported zero errors and zero definitely, indirectly, or possibly
lost bytes.

The first downstream build with the dial barrier exposed a TCP callback
ordering regression in the classic FIX managed-session tests. A DNS failure
from an explicitly disconnected logical link skipped the normal setup
failure callback. TCP now reports that failure for the originating attempt
while releasing the hub's dial barrier. All 62 kernel TCP managed-session
cases passed in a focused rebuild, including setup cleanup in the `FIX4`,
`FIX44A`, and `FIXT11` transport modes.

Hub telemetry now exports separate physical-connection and pending-connection
counts. The schema appends both fields after the existing fields, and a frame
from an earlier writer reads both new fields as zero. The native dial fixture
checks the counts for a pending client and accepted peer with zero logical
links, then checks that client stop drains both physical counts.

The [joint TCP/TLS verification](dependents.md) records the configured Linux
downstream rebuild and results for gRPC, REST, WebSocket, JSON-RPC, MCP, Zum and
telemetry. The Windows native paths were reviewed for factory failure and
retirement ordering, with runtime verification pending.
