# Raw IP through ZiMultiplex

The [plan](plan.md) defines the raw endpoint contract used by
[Zmq PGM stage 8](../../zmq/004_zmq_pgm/index.md). Implementation and check
results here apply to the working tree based on `eff2b0a0d`.

## Contract

Register `Rx` and `TxRaw` on the workload's multiplexer. The endpoint is
opened through `raw` or `raw_`, and sends to the per-operation destination
or the configured default remote. The receive range starts at the original
or synthesized IP header. Provenance follows the backing. `src` and `dst`
are both `ZiSockAddr`. UDP receives the actual destination IP and bound port,
including an ephemeral port. Raw ports are zero. See [Zi](../../../zi/README.md#raw-ip-endpoints)
and [Zutcp](../../../zutcp/README.md#raw-ip-with-zpkt).

On Linux x86-64, the final installed-header probe measured `ZiRxContext`
at 120 bytes compared with 80 bytes at the base revision, and
`ZiTxContext` at 80 bytes in both. The final layout follows the requested
socket address pair. The temporary compact destination-only version was
104 bytes. Provenance uses an existing buffer pointer word.

## Verification

| Surface | Result |
| --- | --- |
| Zi dispatch and allocators | Unit suite passed. Provider dispatch, unsupported operation, typed backing, metadata moves, reset, and retained synthesis ran without raw privileges. |
| Linux epoll | Isolated IPv4 and IPv6 unicast and multicast passed against a separate kernel socket. Membership failure and missing `CAP_NET_RAW` passed independently. The fixture checked truncation, original IPv4 options, synthesized IPv6 layout, and retained backing. [Captured packet addresses and lengths](linux_epoll_capture.txt). |
| Windows IOCP | Source-only per user direction. Includes overlapped send and receive with provider-specific Winsock message entry points and storage retained through completion. |
| Zutcp with AF_PACKET | Public IPv4 and IPv6 raw unicast and multicast passed across a private veth. The AFP packet fixture also passed mixed pool and interior-slot checks. |
| Zutcp with AF_XDP | Public IPv4 and IPv6 raw unicast and multicast passed across a private veth. The vector fixture reported copy mode and passed raw pool, refusal, and retirement checks. The instrumented checksum fixture verified that TCP bytes sent from a raw pool leave descriptor offload disabled. |
| Zutcp with DPDK | The ring packet suite passed TCP, UDP and raw pool submission, held leases, and retirement. The public endpoint fixture passed IPv4 and IPv6 exchange, exact IP bytes, and retaining an ingress mbuf through stop. Physical DPDK hardware is unavailable on this host. |
| Zutcp with Solarflare ef_vi and Mellanox mlx5 | Source-only per user direction. Both accept raw pools. Mlx bypasses transport checksum offload on raw slots. Existing port sniffing and Ethernet flow steering cover raw IP. |
| Dependent Zquic | Rebuilt. Its unit suite reported the zero-RTT qlog assertions in `testQLogTypedSecEvents`. The same assertions fail on the existing `build/clang-debug/bin/ZquicLogTest` binary. |
| Static audit | `scripts/zverify` ran on the changed C++ files and their reached headers. It reports existing layout, heap ID, base order, and parser diagnostics. `git diff --check` passed. |

See the [AF_PACKET and AF_XDP captures](linux_packet_captures.txt).
The DPDK ring fixture inspected the transmitted mbuf and the receiver's
native backing directly.

## Commands

```sh
cmake -S . -B build/mq '-DZ_INTEGRATION_MODULES=mq_pgm;i'
cmake --build build/mq --target zi-unit-tests zi-integration-tests zi-examples -j 8
ctest --test-dir build/mq -L '^zi-(unit|integration)$' --no-tests=error --output-on-failure
ZI_RAW_IP_TEST=permission build/mq/bin/zirawip
cmake --install build/mq --component development --prefix "$stage"
cmake --build build/clang-network-audit --target zutcp-unit-tests zquic-unit-tests \
  zutcpudptest-stage zpktafp_test zpktpackettest zpktdkpackettest zutcpdpdktest -j 8
ctest --test-dir build/clang-network-audit -L '^(zutcp|zquic)-unit$' --no-tests=error --output-on-failure
sudo env ZPKT_RUN_FIXTURE=1 ZUTCP_TEST_RAW_AFP=1 \
  "$PWD/build/clang-network-audit/ZTestPrograms/zutcp-integration-tests/zutcpudptest"
sudo env ZPKT_RUN_FIXTURE=1 "$PWD/build/clang-network-audit/bin/zpktafp_test"
sudo "$PWD/build/clang-network-audit/bin/zpktdkpackettest"
sudo "$PWD/build/clang-network-audit/bin/zutcpdpdktest"
scripts/zverify $(git diff --name-only -- zi/src zi/test zi/example zpkt zutcp/src zutcp/itest zutcp/test zquic/src | rg '\.(cc|hh)$') \
  zi/itest/zirawip.cc
git diff --check
```

For live epoll, run the namespace command in the [Zi test guide](../../../zi/itest/README.md#raw-ip).
The Valgrind repeat used the same setup with
`valgrind --quiet --leak-check=full --errors-for-leak-kinds=definite,indirect --error-exitcode=99`
before the test binary and passed. The XDP packet checks set
`ZPKT_TEST_IFINDEX` and `ZPKT_TEST_PEER_IFINDEX` to the indices of two up,
single-queue veth endpoints inside `unshare -n`, then ran
`ZPKT_PACKET_CASE=vector build/clang-network-audit/bin/zpktpackettest` and
the same command with `ZPKT_PACKET_CASE=offload`.

## Development findings

- Adding the raw connection kind changed the connection-kind enum count.
  The TCP/UDP allocator fixture now waits for the callbacks it actually
  schedules.
- The loopback-only IPv6 multicast fixture did not deliver group traffic.
  Moving multicast traffic to a veth pair preserved the original unicast
  checks and enabled the group exchanges.
- The XDP TCP-bytes-from-raw-pool check exposed an EtherType filter in its
  peer harness. The harness now matches the expected frame EtherType.
- Valgrind found that the DPDK fixture allocated its extended stream
  connection from the smaller base heap. The fixture now uses its own
  correctly sized heap. The raw receipt is retained through stop, checked,
  then released before verifying full ingress pool return.

## Handoff

Linux kernel and software packet-provider checks have passed. The physical
DPDK hardware check remains open. Windows IOCP, ef_vi, and mlx5 are
source-only for this phase by user direction. PGM protocol policy and
interoperability belong to the Zmq consumer stage.

## Review repairs

- IOCP routes disconnect during an ordinary pending raw send through the
  existing cancellation and completion drain.
- Zutcp preserves TCP and UDP delivery when a raw observer matches. Raw
  multicast uses the same bounded recipient snapshot as UDP. Additional
  recipients receive independent ingress backing.
- The transmit context and queue clear the destination when starting the
  next operation. Epoll applies the raw send validation to the next
  datagram installed by a completion callback.

The regressions cover destination reset on context initialization and queue
promotion, a queued raw send rejected for incompatible backing, and IPv4 and
IPv6 multicast delivery to two raw observers and one UDP endpoint. The Windows
test requests disconnect on the Tx owner immediately after posting a raw
send. The Windows source and fixture passed a MinGW-targeted Clang syntax
check. Native Windows execution remains pending.

The Clang Debug run passed the `zi-unit`, `zi-integration`, and
`zutcp-unit` CTest labels. The isolated `zirawip` exchange also passed
under Memcheck with zero errors. The `zutcpudptest` fixture passed all
eight IPv4 and IPv6 UDP, mixed, AF_XDP raw, and AF_PACKET raw cases.
The `zutcpdpdktest` software-port fixture passed.
