# Raw IP through ZiMultiplex

- **Author** — hrogers-kaldron
- **Status** — Draft
- **Date** — 2026-12-21
- **Consumer** — [Zmq PGM integration, stage 8](../../zmq/004_zmq_pgm/index.md)

## Overview

A workload must be able to open a raw IP endpoint on its own
`ZiMultiplex`, select an IP protocol, join multicast groups and exchange
datagrams with individual hosts and groups. Zi owns dispatch, buffer
registration and shutdown. The application owns interpretation of the
protocol bytes. Verify this facility independently of OpenPGM.

## The problem

[`ZiMxPlugin`](../../../zi/src/ZiMultiplex.hh) has TCP and UDP entry
points. Native PGM has an IP protocol number and no UDP port. Opening
a socket beside the multiplexer bypasses the workload's selected provider
and its allocator and completion rules. The PGM migration cannot remove
that path until Zi has a working replacement.

## Goals and boundaries

- Support raw IP through the selected provider. Support Linux epoll, Windows
  IOCP and Zutcp on all five Zpkt packet backends. Make unimplemented providers report
  unsupported through the ordinary Zi failure callback. Never switch
  providers or encapsulate traffic implicitly.
- Deliver an IP header at the start of every receive buffer. Preserve
  any header the provider supplies and synthesize one from receive
  metadata when the API supplies only the upper-layer bytes. Keep the
  original allocator and ownership through any asynchronous handoff.
- Keep PGM parsing, checksum generation, sequence numbers, recovery,
  fragmentation and protocol policy outside Zi. Legacy compatibility
  shims are outside scope.

## Decisions inherited from the PGM design

**Q2 (resolved by author).** Extend Zi for raw IP and retain native PGM.
Complete this work under Zi before stage 8 of the PGM migration.

**Q3 (resolved by author).** Every raw Rx buffer begins with an IP
header. Zi preserves the available header on packet providers and on
kernel IPv4. Zi writes a header in reserved receive headroom when the
OS delivers only the upper-layer bytes. Indicate whether the header was
synthesized. The same consumer parser works with either representation.

## Technical plan

```text
workload setup       register Rx and raw Tx storage on the chosen mx
        |
control thread       open raw endpoint with protocol and multicast options
        |
Zi Rx worker         selected plugin opens, binds, joins or reports failure
        |
        +--- receive one datagram -> ZiRxContext -> application Rx
        |
application Tx ----> ZiTxContext -> Zi Tx worker -> selected plugin
                                         |
                                send result and buffer retirement
```

Use the existing connection callbacks and dispatch model. Expose
`raw` and its Rx-owner entry point `raw_` alongside `udp` and `udp_`.
Pass connect and failure callbacks, local and optional remote IP addresses,
an IP protocol number, a registered Rx allocator and connection options.
Keep the address family and protocol number on the endpoint. Expose
header provenance per datagram so it follows a retained buffer range. Raw IP uses no transport port. A PGM destination port
belongs inside PGM.

The endpoint may send to a different destination on each operation.
Use the existing Tx destination, retained backing and offset. For the
native PGM workload, submit the PGM packet to the kernel raw socket and
let IP supply the outbound network header. The receive contract applies independently of the outbound header policy.
Select outbound IP options through the provider according to its API.
For native PGM, verify Router Alert on the applicable multicast control
and repair packets and include its length in the path budget. See
[RFC 3208](https://www.rfc-editor.org/rfc/rfc3208.html#section-8).
Support multicast interface selection, hop limit, loopback and membership
using the existing address-family checks and group request types.

Preserve the received source address, local destination, ingress
interface and truncation flags for the current datagram. Clear stale
metadata before receiving again. Never infer a destination from the
bound wildcard address. Reuse the same destination metadata path for UDP
where PGM needs it. Keep raw-only metadata out of per-packet heap objects.

### Construct receive headers once

- For epoll and IOCP IPv4, keep the received IP header, including options.
  For IPv6, reserve space before the receive payload and write the
  synthesized header there after a successful receive, before delivery.
  Use the source address, actual destination from packet info, hop limit,
  traffic class and delivered payload length. Set the IP version and
  Next Header for the datagram delivered by the socket. Expose the
  ingress interface separately. Missing required address metadata or a
  truncated packet must not look like a successful receive.
- A synthesized IPv6 header describes the delivered datagram. Fields
  the OS does not expose, such as the flow label through the standard
  IPv6 ancillary API, use a documented neutral value. If the provider
  supplies extension headers that are represented in the delivered view,
  keep the Next Header chain and payload length consistent. Do not
  fabricate options or original fragment boundaries. Tests check the
  provenance and parse the resulting byte range. See
  [RFC 3542](https://www.rfc-editor.org/rfc/rfc3542.html#section-3) and
  [Winsock raw sockets](https://learn.microsoft.com/en-us/windows/win32/winsock/tcp-ip-raw-sockets-2).
- For Zutcp, take the IP range from the original Ethernet backing,
  excluding the link header and trailing padding. Retain the provider's
  buffer lease. Each endpoint's receive semantics follow its packet
  provider's fragmentation behavior. A packet-level fragment must not
  be mistaken for a complete PGM datagram.

### Provider matrix

| Provider | Receive contract and changes | Handoff evidence |
| --- | --- | --- |
| Linux epoll | Existing IPv4 header. Synthesize IPv6 using packet info and ancillary metadata from `recvmsg`. | Isolated IPv4 and IPv6 raw unicast and multicast exchanges. |
| Windows IOCP | Existing IPv4 header. Synthesize IPv6 after overlapped `WSARecvMsg` completes. Keep message and control storage live through completion. | Native Windows exchange, provider capability and permission failures, cancellation with I/O outstanding. |
| Zutcp with Zpkt AF_PACKET | Original IP bytes in an Ethernet frame. Add the raw Tx pool to slot validation and batched datagram service. | veth peer exchange, truncation and retained slot return. |
| Zutcp with Zpkt AF_XDP | Original IP bytes in UMEM. Register the raw Tx pool and keep transport checksum metadata clear for raw frames. | veth exchange and delayed completion. Record native copy or zero-copy mode. |
| Zutcp with Zpkt DPDK | Original IP bytes in the Rx mbuf. Admit raw Tx pools and avoid TCP/UDP checksum flags for raw mbufs. | Ring fixture with alternating UDP and raw Tx on reused buffers, plus supported hardware evidence. |
| Zutcp with Zpkt Solarflare ef_vi | Original IP bytes in the Rx frame. Admit raw pools and verify raw multicast and unicast are admitted by the active receive filters. | Native ef_vi fixture with send refusal and delayed completion. |
| Zutcp with Zpkt Mellanox mlx5 | Original IP bytes in the Rx frame. Admit raw pools and verify flow steering and checksum flags on the raw packet queue pair. | Native mlx5 fixture with interleaved UDP and raw traffic and retained receive buffers. |

## Detailed implementation and verification

Complete each slice with a focused incremental build, the affected Zi
tests and a diff audit against [I/O ownership](../../../docs/io.md),
[framework rules](../../../docs/framework.md) and [style](../../../docs/style.md).
Run `scripts/zverify` on each set of changed files. Record exact commands,
coverage, failures and repairs in [the phase index](index.md). Fix failures
before proceeding. Reuse each provider’s existing build configuration. Kernel and packet
provider checks require the platforms, privileges and fixtures listed
in the matrix. Record unavailable providers as unverified.

### 1. Exercise dispatch and rejection without privileges

- Modify `zi/src/ZiMultiplex.hh` and `zi/src/ZiMultiplex.cc` for the raw
  connection kind, protocol and receive layout, the public and Rx-owner
  entry points and the provider operation. Validate address-family and
  allocator compatibility at setup. Follow the existing callback path for
  unsupported operations. A provider without the operation fails once,
  without opening a kernel endpoint. Keep TCP-only paths restricted to TCP.
- Modify `zi/src/ZiIOBuf.hh` and the allocator dispatch in
  `zi/src/ZiMultiplex.hh` to distinguish raw transmit storage from UDP.
  Use a registered Rx allocator and a raw Tx allocator on the workload mx.
  Verify the selected provider supports the requested pool before use.
  A failed registration cannot silently return application storage.
- Modify `zi/src/ZiIOContext.hh` for destination and interface metadata.
  Preserve the existing source, flags, TOS and backing on context moves.
  Reset the added fields with the rest of the receive operation.
- Extend `zi/test/ZiIOBufTest.cc`, `zi/test/ZiIOContextTest.cc` and
  `zi/test/ZiMxLoopTest.cc` to exercise allocator selection, context reuse,
  endpoint dispatch and callback ownership with the existing test plugins.
  Make both retained Rx bytes and the header provenance available after
  the receive callback returns.

**Handoff.** An unsupported plugin reports one failure and no connection.
A supporting test plugin sees the requested protocol, address family and
allocator. Two successive packets with different destinations reach the consumer
with IP headers and no stale metadata. Check header synthesis and
original backing identity with a test provider. Existing
TCP/UDP loopback and allocator cases still pass.

### 2. Exchange raw datagrams on the Linux kernel provider

- Modify `zi/src/ZiMxEpoll.hh` and `zi/src/ZiMxEpoll.cc` to open
  nonblocking raw sockets with the supplied protocol. Share applicable
  multicast setup with UDP. Retain separate socket type, protocol, header
  handling and port semantics. Enable packet information for the selected
  address family. Size ancillary storage for packet information and TOS
  together. Process each control message and propagate truncation.
- Audit every UDP-versus-stream branch in the provider and
  `zi/src/ZiMultiplex.cc`. Treat a raw datagram as one operation. Preserve
  the pending datagram on temporary refusal. Never send a short datagram's
  suffix as a second packet. Do not apply Nagle, stream fragmentation,
  stream EOF or connection establishment rules to raw IP. Propagate a
  permanent error and retire the associated buffer once.
- Add `zi/itest/zirawip.cc` and register it in `zi/itest/CMakeLists.txt`
  as a serial Linux TAP integration test. Use an isolated network with
  raw-socket privileges and a separate kernel peer. Exchange marked
  unicast and multicast packets in both directions. Check IPv4 header
  presence, variable header length, IPv6 synthesis, destination, interface,
  original payload bytes and packet boundaries. Compare the retained
  buffer identity with the allocator's original reference.

**Handoff.** Capture peer observations for both address families. Exercise
a membership failure and lack of socket permission independently. No
failure leaves a descriptor, membership or pending completion behind.
Keep privileged results distinct from ordinary unit results. A skipped
live exchange leaves this handoff open.

### 3. Exercise the same contract on Windows IOCP

- Extend `zi/src/ZiMxIOCP.hh` and `zi/src/ZiMxIOCP.cc` with raw endpoint
  setup and overlapped datagram I/O. Associate the raw socket with IOCP.
  Request packet information on IPv6 and request hop limit and traffic
  class where Winsock supplies them. Reuse the common header construction
  path. Keep ancillary storage and buffer references with the receive
  operation and finalize them only after completion or cancellation.
- Extend `zi/itest/zirawip.cc` and its CMake registration to run on a
  supported native Windows provider. Check administrative permission
  failure, IPv4 and IPv6 receive layout, registered storage use, and
  stop while receive and transmit completions remain pending.

**Handoff.** Windows and Linux deliver the same header-at-start contract.
Record the Windows provider, observed ancillary fields and privilege
requirements. Every advertised raw operation sends one datagram per
completion and returns buffers after cancellation.

### 4. Add raw IP to the Zutcp provider and all Zpkt backends

- Extend [Zutcp.cc](../../../zutcp/src/Zutcp.cc) and the provider
  declarations to open raw endpoints by address family, protocol, local
  address and multicast membership. Dispatch validated IP packets to
  those endpoints alongside the existing TCP and UDP paths. Match raw
  endpoints before classifying an unfamiliar IP protocol as unsupported.
  Use the IP packet length and original backing from
  [ZutcpIP](../../../zutcp/src/ZutcpIP.hh). Retire each backing exactly
  once, including when multiple memberships match.
- Extend Zutcp's allocation and datagram send paths in `ZutcpAlloc`,
  `ZutcpIP` and the relevant `ZutcpUDP` helpers. Share route, neighbor,
  multicast interface, hop limit and pending-datagram handling. Compute
  the IP and Ethernet framing in native headroom. Use the current
  interface MTU and keep the Zpkt submission lease independent of the
  caller's reference and of the PGM repair window.
- Update the [Zpkt interface](../../../zpkt/INTERFACE.md) and inspect
  each backend's pool provisioning, pool selection, packet steering,
  transmit metadata, completion and stop paths. Extend the checks
  identified in the matrix in `zpkt/afp`, `zpkt/xdp`, `zpkt/dpdk`,
  `zpkt/sf` and `zpkt/mlx`. Check a raw Tx pool alongside TCP and UDP
  pools, with different counts and headroom. Confirm raw sends never
  inherit a previous TCP or UDP offload request. Preserve the existing
  hardware and caller leases and the selected backend's copy behavior.
- Extend [Zutcp IP tests](../../../zutcp/test/ZutcpIPTest.cc) and the
  [packet I/O fixtures](../../../zutcp/itest/README.md) to drive the
  public Zi endpoint on each backend. Cover exact headers on packet
  receive, protocol demultiplexing, unicast, multicast, refusal and
  retry, one completion, retained Rx, and device retirement before slot
  reuse. Run the existing TCP/UDP checks on the changed provider.

**Handoff.** Publish per-backend results and packet captures. Fixture
success on one Zpkt implementation does not verify another. Keep the
PGM interop harness out of these provider tests so a failure can be
diagnosed at the IP boundary.

### 5. Drain and publish the provider contract

- Exercise the same files under pending writes, multicast traffic and
  shutdown. Stop new ingress, cancel watches and drain Rx before Tx.
  Release endpoint state after posted work and device leases retire.
  Verify a retained receive buffer is readable through endpoint close and
  returned before its multiplexer is destroyed.
- Update `zi/README.md`, `zi/test/README.md`, `zi/itest/README.md` and
  `docs/io.md` with the API, provider capabilities, layout by family,
  ownership, permissions, fixture setup and failure contract. Update
  `zutcp/README.md`, `zutcp/GUIDELINES.md`, `zpkt/README.md` and their test
  guides with the same provider and buffer contracts.
- Check installed headers and rebuild affected dependents at this final
  milestone. Run `zi-unit-tests` and `zi-integration-tests` and their
  corresponding CTest labels with `--no-tests=error`. Run the final
  Valgrind leak and invalid-access check. Include startup failure and
  termination while work is pending.

**Release to Zmq.** Record the tested revision, available providers and
verified address families. Hand off only after raw transmit and receive,
unsupported operation, multicast, unicast and shutdown pass. The PGM
consumer then verifies protocol interoperability separately.

## Alternatives considered

**Dedicated sockets in the consumer.** Rejected by author: Zi must own
raw IP dispatch through the selected provider. Readiness watches alone
leave the actual socket operations in each consumer.

**UDP only.** Rejected by author: native PGM must remain available.

**Expose only provider-native Rx layout.** The author requires a header
for every raw consumer. Synthesize it only when the provider lacks it.

*Drafted with EGM*
