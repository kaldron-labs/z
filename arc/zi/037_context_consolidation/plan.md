# Zi context consolidation

**Author** hrogers-kaldron · **Date** 2026-12-22 · **Implementation plan** · Phase 037

## Overview

Give each connection fact one authoritative owner. Keep the receive callback's
view of source and destination consistent across TCP, UDP and raw IP. Preserve
the ability to select a different destination on each datagram send.

The scope covers [ZiCxnInfo and ZiConnection](../../../zi/src/ZiMultiplex.hh),
[ZiRxContext and ZiTxContext](../../../zi/src/ZiIOContext.hh), the epoll,
IOCP and Zutcp providers, and callers of the affected interfaces.

## The problem

[Connection construction and receive initialization](../../../zi/src/ZiMultiplex.cc)
copy the same two TCP addresses into the receive context. Each rearm repeats
those writes. TCP endpoint identity is fixed for the lifetime of the connection.
On epoll an accepted connection can also inherit a wildcard listener address.
A single source of truth only helps if it holds the accepted socket's local address.

A UDP socket bound to a wildcard port can receive traffic for several addresses.
A raw multicast receiver can receive from many senders. In either case replacing
packet addresses with the bind address and default peer loses information.

Family information has already diverged. IPv6 TCP and Zutcp IPv6 UDP can
publish the default V4 value in `ipType`. Raw endpoints need a family even
when a local address or default peer is absent.

### Starting inventory

All 27 members are accounted for below. Each row identifies the distinction
the design must preserve or the redundancy it should evaluate.

| Owner | Members | Constraint |
| --- | --- | --- |
| Connection | `type`, `options`, `ipProtocol` | The UDP option repeats the established transport. Raw IP can itself carry TCP or UDP. Preserve the distinction between an open request and a published connection. |
| Connection | `local`, `remote`, `ipType` | Track family, binding and optional default peer independently of received packets. |
| Connection | `socket`, `mps`, `rxAllocator` | Handle closure, unknown payload limit and allocation while no buffer is held remain distinct concerns. |
| Rx and Tx | `cxn` on each | Embedded contexts refer to one connection. Standalone contexts can have no connection. |
| Rx and Tx | `fn`, `buf`, `state` on each | The two owners can arm, complete and disconnect independently. |
| Rx | `src`, `dst` | TCP repeats connection endpoints. UDP and raw expose the delivered packet. |
| Rx | `burst`, `ifIndex`, `flags`, `tos` | The borrowed burst expires after dispatch. Packet metadata can be absent or change each receive. |
| Tx | `addr`, `tos` | Per-send overrides must never change connection defaults or incoming metadata. |
| Tx | `offset`, `length` | Progress and the latest signed result are independent of the buffer's range. |

## Goals

1. Initialize both directional TCP address pairs once at construction. Avoid repeated endpoint writes on rearm. Make
   peer and local endpoints available before the first receive buffer exists,
   on both connect and accept, and after every rearm.
2. Ensure consistent IPv4 and IPv6 family and transport reporting across
   providers, including wildcard listeners, unconnected UDP and raw endpoints
   without a default destination. Keep raw ports zero.
3. Preserve actual packet addresses, ingress information, optional traffic class,
   burst lifetime and raw header synthesis. A receive following a packet with
   ancillary data must never inherit missing values from that packet.
4. Preserve per-send overrides, default destination selection, partial writes,
   final sends, error reporting and teardown under the [I/O ownership rules](../../../docs/io.md).
   Introduce no cross-owner mutable access, extra allocation or payload copy.
5. Evaluate both connection back-pointers and the UDP option against actual
   callers. Document each retained duplicate and the cost of eliminating it.
   Measure rearm writes and total per-connection storage separately, including
   any provider storage. Moving bytes between structures earns no size saving.
6. Propagate interface changes through consumers, examples, tests and public
   documentation in the same phase. Verify TCP, UDP and raw over both families
   on Linux epoll and Zutcp. Keep IOCP source changes in scope.

## Non-goals

- IOCP verification remains excluded.
- No wire format, protocol, scheduler, retry policy or allocator redesign.
- No legacy compatibility wrappers or changes to unrelated buffer APIs.
- No merging of independently owned Rx and Tx operations.

## Technical plan

### Endpoint ownership

Keep `ZiCxnInfo::local` and `remote` stable. Each context exposes its own
`ZiSockAddr src` and `ZiSockAddr dst` directly. Keep the existing Rx fields.
Rename Tx `addr` to `dst` and add Tx `src` in
[ZiIOContext.hh](../../../zi/src/ZiIOContext.hh). No address accessors,
nested packet object or alias for the old name.

| Owner | Source | Destination | Written when |
| --- | --- | --- | --- |
| TCP Rx | `info.remote` | `info.local` | Connection construction |
| TCP Tx | `info.local` | `info.remote` | Connection construction |
| UDP and raw Rx | Actual sender | Actual recipient when available | Each delivery |
| UDP and raw Tx | Configured local endpoint | Explicit send destination or null for the default | Source at construction, destination per operation |

```text
                      ZiCxnInfo
                   local     remote
                     |          |
TCP Rx              dst        src
TCP Tx              src        dst

UDP / raw Rx        src and dst from packet metadata
UDP / raw Tx        src from local, dst supplied by sender
                    absent dst selects the configured peer
```

The Tx `src` describes the bind, including a wildcard or absent IP.
It cannot promise the source the kernel will select for each route. This
phase introduces no per-send source selection. Treat provider-supplied
fields as read-only in application code. An incoming packet from A to
multicast group B can overlap a send from C to D. Neither owner reads
the other's pair or writes the configured endpoints.

Copy received values before rearm or asynchronous handoff, as
[PGM](../../../zmq_pgm/src/ZmqPGMRx.cc) already does. Standalone contexts
retain directly stored addresses through a move.

### Member declaration order

Declare all non-static data members in descending order of member size
in each of the three structures. Keep the same relative order for shared
fields of equal size. The order below uses byte sizes from the
Linux x86-64 `build/mq` debug information. Sizes apply to each named member.

| Structure | Declaration order, largest first |
| --- | --- |
| `ZiCxnInfo` | `options` (80), `local`, `remote` (32 each), `rxAllocator` (8), `socket`, `type`, `mps` (4 each), `ipProtocol` (1) |
| `ZiRxContext` | `src`, `dst` (32 each), `fn` (16), `cxn`, `buf`, `burst` (8 each), `ifIndex`, `flags` (4 each), `tos` (2), `state` (1) |
| `ZiTxContext` | `src`, `dst` (32 each), `fn` (16), `cxn`, `buf` (8 each), `offset`, `length` (4 each), `tos` (2), `state` (1) |

The final layout removes stored `ipType`. While present,
keep it with the one-byte members. Place `socket` immediately after
`rxAllocator` so the order also accommodates a pointer-sized socket handle.

Update all positional, forwarded and designated aggregate initializers in
declaration order in the same change. Verify field values at each factory,
especially `socket` and `type`, which can silently interchange on Linux.
Check each adjacent pair with `sizeof` in the Zi layout tests. Measure actual
padding and total sizes separately. Keep existing Rx and Tx cache-line
alignment in `ZiConnection`.

### Establishment and address family

1. In [epoll accept](../../../zi/src/ZiMxEpoll.cc), use the explicit listener
   address when concrete. For a wildcard listener, initialize a socket address
   for the listener family, call `getsockname` on the accepted descriptor and
   `sync()` it before invoking the factory. On failure save the error, close
   that descriptor, report it and resume accepting. Preserve the listener.
   IOCP already extracts both accepted endpoints. Zutcp publishes the pair
   from its TCP state.
2. Replace the stored `ipType` with an accessor using `local.type()` when
   present, then `remote.type()`, then V4 for a valid endpoint with neither
   address, following [cxnType](../../../zi/src/ZiMultiplex.cc). Return
   `ZiIPType::Null` for an uninitialized connection. Preserve the socket
   family for mapped addresses. The family of an individual UDP sender can
   differ from the bound family. Keep per-send traffic-class selection intact.
3. Preserve the existing raw bind policy. In particular epoll may have a
   null local address and a V6 default peer. An IPv6 fixture with no peer
   must supply a typed IPv6 wildcard. Remove positional and designated family
   initializers together, checking that the protocol byte stays in its slot.
4. Use `type` for established transport decisions. Preserve `options.udp()`
   as part of the original open options, including when callers reuse them.
   Its bit shares a flags word. Clearing it saves no storage. Keep
   `ipProtocol` for raw IP, including raw observation of TCP and UDP.

### Receive lifecycle

| Event | TCP | UDP, raw and standalone |
| --- | --- | --- |
| Construction and connected callback | Read the published endpoints immediately, even with no buffer | Packet addresses initially null, even with a default peer |
| Both initialization paths | Reset state and ancillary fields without touching address storage | Clear the packet pair and ancillary fields and reset state |
| Delivery | Append stream bytes without changing endpoints | Replace packet metadata for every delivery, including when the callback stays armed |
| Completion | Release callback and backing | Same, preserving the current metadata lifetime until reset |

Initialize the pairs in [ZiConnection](../../../zi/src/ZiMultiplex.cc)
before publishing the connection to either owner. Both Rx initialization
paths clear only ancillary metadata for TCP. Keep the constructor's TCP
copies and remove the repeated copies from `resetMetadata()`.
Keep the TCP check explicit so a missing connection follows the standalone
path. Do not clear a live burst pointer on rearm inside a callback. The
provider ends the borrow upon return.

- Epoll receives into the writable source address, synchronizes it and
  populates the destination from packet info with the bound port.
- IOCP keeps its overlapped address storage alive until completion, then
  publishes the source and decoded destination. Apply the API migration to
  [ZiMxIOCP.cc](../../../zi/src/ZiMxIOCP.cc) without expanding verification.
- [ZutcpUDP.cc](../../../zutcp/src/ZutcpUDP.cc) assigns the parsed pair,
  interface, traffic class and zero flags before each callback.
- Keep raw packet addresses available before IPv6 header synthesis. Reading
  them from the synthesized header would introduce a circular dependency.
  Preserve truncation checks, zero ports and backing provenance.

### Transmission and ownership

Keep both non-owning `cxn` pointers. Each callback can reach its connection
independently. Standalone contexts have a null pointer. Recovering the
connection from a member offset would fail for standalone and moved contexts.
Keep the registered allocator available after a callback moves the buffer.

Preserve TCP addresses across Tx initialization, stream buffer promotion,
short writes and completion. For datagrams, preserve `src` and clear `dst`
on each new unaddressed send. The addressed overload takes `dst` by value
so `io.init(fn, buf, io.dst)` remains safe. Standalone initialization clears
both fields before applying any explicit destination. Keep the terminal
state guard ahead of all mutations. Apply the same rules to the direct
reset in [ZiTx.hh](../../../zi/src/ZiTx.hh).

Use `dst` for datagram validation, traffic-class selection and submission.
When absent, preserve implicit connected UDP sends and use `info.remote`
for raw and Zutcp default selection. Copy into provider storage before
adding scope or submitting asynchronous work. A retry retains the original
pair. The next unaddressed send must never inherit a prior override.

Keep each direction's callback, buffer, state and traffic class separate.
Use `ZiIOState::T` consistently for state. Preserve native flags, independent
Tx offset and signed completion length, final-send protection and sync
wakeup ordering. No new timers, locks, reference cycles or allocations.

### Compatibility and cost

Migrate all users of the changed members, including aggregate fixtures,
examples, installed-header consumers and documentation. Search by type as
well as field spelling to catch aliases and lambda captures. Keep unrelated
packet types unchanged. Rebuild consumers together at the final milestone.

Update UDP examples, Zi context and stream tests, Zutcp lease tests and
[QUIC sends](../../../zquic/src/Zquic_.hh). Keep unrelated `pkt->addr`
and IOCP private submission storage names intact.

Compare the sizes and alignment of both contexts, connection info and
`ZiConnection` before and after adding the Tx address. Record padding
and any change in cache lines. Check that TCP rearm performs no endpoint
writes. Exercise concurrent receive and send with different peers, then
send without an override and verify the configured default remains intact.

## Decisions and alternatives

1. Keep connection defaults and directional endpoints separate. Sharing one
   mutable address pair would let a receive redirect a concurrent send.
   Removing the factory endpoints would also deprive the caller of connection
   information before it creates the contexts.
2. Keep direct fields. Transport-dispatching Rx accessors would still reserve
   packet storage and add a test to address reads. TCP pays for two fixed
   copies per direction at establishment and no address writes on rearm.
3. Use the configured local address for Tx `src`. A wildcard leaves the actual
   outgoing IP to routing. Adding a source override would change the send API
   and require provider support beyond this consolidation.
4. Order members by decreasing size. Retain natural alignment and measure
   the resulting footprint. The added Tx source is an explicit storage cost.

## Detailed implementation plan

Work from the current tree, including the TCP receive initialization and
epoll datagram changes. Keep unrelated working changes intact. Use the
[repository guidelines](../../../docs/guidelines.md), [C++ rules](../../../docs/cpp.md),
[style guide](../../../docs/style.md), [I/O contract](../../../docs/io.md)
and [Zutcp guidelines](../../../zutcp/GUIDELINES.md). Check module-specific
guidance before touching each dependent.

At each handoff inspect the diff, run `scripts/zverify` on changed files,
check `git diff --check` and repair findings introduced by the slice.
Record pre-existing diagnostics separately. Batch builds at the milestones
below using the current configuration. Defer downstream builds to the last
milestone. No new build configuration or compatibility layer is required.

### 1. Publish consistent connection information

- Record baseline sizes, alignment, offsets and cache-line boundaries from
  the current build. The Linux x86-64 debug records show 192 bytes for
  `ZiCxnInfo`, 120 for Rx and 80 for Tx. Recheck against the actual baseline.
- Apply the connection information layout and family derivation in
  `zi/src/ZiMultiplex.hh`. Update raw validation in `zi/src/ZiMultiplex.cc`.
  Preserve the public factory callback and aggregate construction.
- Fix wildcard acceptance and migrate factory and family uses in
  `zi/src/ZiMxEpoll.cc`, `zi/src/ZiMxIOCP.hh` and `zi/src/ZiMxIOCP.cc`.
  Trace the arguments forwarded by the connect request constructors in
  both backends. Update the TCP and datagram constructors in
  `zutcp/src/Zutcp.cc` and `zutcp/src/ZutcpUDP.cc`.
- Update fixtures in `zi/test/ZiIOBufTest.cc`, `zi/test/ZiRxTest.cc`,
  `zi/itest/zirawip.cc`, `zutcp/test/ZutcpDataTest.cc`,
  `zutcp/test/ZutcpRuntimeTest.cc`, `zutcp/test/ZutcpUDPLeaseTest.hh`,
  `ztcp/test/ZtcpLoopTest.cc`, `zhttp/test/ZhttpTransportContractTest.cc`,
  `zquic/test/ZquicSockTest.cc` and `zquic/itest/zquicnativeudpqueuetest.cc`.
  Search for inferred braced aggregates as well as named constructors.
- Extend `zi/test/ZiMxLoopTest.cc` to check the factory values against
  concrete and wildcard IPv4 and IPv6 listeners. Include the bound port
  selected for a zero port request. Verify accepted local equals connecting
  peer and vice versa, including before receive initialization.

**Handoff** — All initializers follow the new order. The family matrix covers
TCP in both directions, UDP with and without a peer, and raw with typed
wildcard, peer-only and default IPv4 inputs. No stored family remains.
Run the Zi unit milestone before continuing.

### 2. Establish and maintain directional addresses

- Change `zi/src/ZiIOContext.hh`, `zi/src/ZiMultiplex.cc` and
  `zi/src/ZiTx.hh` together. Apply the field order, constructor assignments,
  reset rules and terminal guards from the technical plan. Share the Tx
  destination reset between initialization and queue promotion. Keep code
  needing the complete connection type out of the forward-declaration-only
  part of the header. Preserve exported linkage when templates call it.
- Migrate send paths in the three providers listed above. Update
  `zi/example/zimxudpclient.cc`, `zi/example/zimxudpserver.cc`,
  `zquic/src/Zquic_.hh`, the QUIC socket test and the Zutcp lease fixture.
  Review callbacks that assign a destination after initializing a buffer.
- Extend `zi/test/ZiIOContextTest.cc` for size ordering, standalone moves,
  destination aliasing, resets and terminal guards. Extend
  `zi/test/ZiTxTest.cc` for successive queued sends with different metadata.
  In the loop test verify both TCP pairs on their respective owners after
  rearm, queue promotion and partial completion. Never inspect the peer
  owner's live context from the test thread.
- Document the fields, wildcard meaning, null destination and migration
  from `addr` in [Zi's README](../../../zi/README.md) and the I/O contract.
  Preserve historical archive descriptions.

**Handoff** — No use of the former Tx field survives. Confirm independently
that UDP and raw receive metadata, IPv6 synthesis and retained buffers
survive the change. The terminal send keeps its destination through retry.
Run Zi unit and relevant integration tests. Compare layout with the baseline
and account for all padding and cache-line changes.

### 3. Verify downstream behavior and close the phase

Use the [testing guide](../../../docs/testing.md) and existing fixture
instructions in [Zi](../../../zi/itest/README.md) and
[Zutcp](../../../zutcp/itest/README.md). Reuse configured build trees.
The Zi unit milestone in the current checkout is

```sh
cmake --build build/mq --parallel 8 --target zi-unit-tests
ctest --test-dir build/mq -L '^zi-unit$' --no-tests=error --output-on-failure
```

Rebuild the affected providers, consumers, examples and installed-header
smoke tests against the same new headers and libraries. Discover the
available targets in each existing tree. Run affected Zutcp, Ztcp, Zhttp,
Zquic, Zmq and Zmq PGM suites. Include the existing UDP and raw PGM fixtures
after rebuilding their targets.

```sh
cmake --build build/mq --parallel 8 --target zmq-unit-tests zmq_pgm-unit-tests zmq_pgm-integration-tests
ctest --test-dir build/mq -L '^(zmq-unit|zmq_pgm-unit)$' --no-tests=error --output-on-failure
zmq_pgm/itest/pgmnet.sh build/mq
zmq_pgm/itest/pgmnet.sh --native build/mq
```

| Case | Required evidence |
| --- | --- |
| TCP connect and accept | Both directions have reversed endpoint pairs. Wildcard acceptance reports the actual local endpoint. Rearm and final short writes preserve both pairs. |
| Connected and unconnected UDP | Alternate explicit destinations and a default send. Check actual recipients, bound port and unchanged defaults. An unconnected socket never adopts the last sender. |
| Raw IPv4 and IPv6 | Check zero ports, multicast group, sender, optional traffic class, original or synthesized header and destination fallback. |
| Concurrent traffic | Use distinct Rx and Tx threads and independent UDP or raw peers. Hold a send across a receive from a different sender, resume it and check its recipient on the wire. Repeat without a destination override on an endpoint with a configured peer. |
| Failure and teardown | Check retry, terminal error, close, allocator return and sync completion. Run the final focused Valgrind leak and corruption check. |

Exercise both families on epoll and Zutcp using the existing isolated
network fixtures. Extend `zutcp/itest/zutcpudptest.cc` and
`zi/itest/zirawip.cc` where the above assertions are missing. Record
unavailable targets, privileges or skipped cases as verification gaps.
IOCP verification remains excluded.

**Completion** — Verify the implementation against this plan, repair
findings and rerun affected checks. Record commands, results, measured
layouts and any remaining limitations in [the phase index](index.md).
Keep the working tree free of generated test artifacts.
