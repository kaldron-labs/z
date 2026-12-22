# zmq_pgm · OpenPGM backend

`zmq_pgm` is a C++ port and fork of [OpenPGM](https://github.com/steve-o/openpgm)
5.3.128 for Z's messaging backend on Linux and Windows. The module is licensed under the
[GNU Lesser General Public License, version 2.1 or later](COPYING)
(`LGPL-2.1-or-later`), as specified in [OpenPGM's license notice](LICENSE).
The [source map](PROVENANCE.md) records the upstream commit and local changes.

## Build

The build installs the module, license files and provenance together.
See the [local price example](../zmq/README.md#local-price-example) for a
publisher and subscriber using this module.

```sh
./zconfig.sh --components mq_pgm --profile consumer
make
```

Use `--test-modules mq_pgm` for unit tests and Z-to-Z multicast delivery.
The two hubs use the production module without the upstream submodule.
On Linux, select `--itest-modules mq_pgm` for [OpenPGM interoperability](itest/README.md).
This builds the [independent peer](interop/README.md) automatically.
Use `--interop-modules mq_pgm` to build the peer separately.

## Configuration

Set `Zmq::HubCf::protocolCf` to the PGM configuration node and
`Zmq::HubCf::module` to the path of the built `ZmqPGM` module. Pass the
resulting node from `ZfCf::scan()` on this configuration to the
[Zmq Hub](../zmq/README.md).

```text
network: "eth0;239.192.42.2",
port: 21200,
udp: 21201,
fragment: false
```

`network` and `port` are required. Omit `udp` or set it to zero for native
PGM. The `window` defaults to 1,024 packets, and a zero `rate` leaves the
sender uncapped. Set the Hub's `rx` and `tx`
to two isolated worker names on the supplied multiplexer. Each OpenPGM
Hub needs its own pair, separate from Zi's reserved threads. This backend
maps a Hub to one multicast group. Application framing supplies the
feed and topic for each publication.

Use an interface and multicast group reachable by all participants.
Before the semicolon, specify a device name, local address or CIDR subnet
such as `192.0.2.0/24`. A subnet must identify one multicast-capable device.
An IPv6 zone may be a device name or index, as in `[fe80::1%eth0]`.
An empty interface selects an active multicast-capable interface of the requested
family, preferring a non-link-local address. Specify the interface explicitly
on hosts with multiple eligible devices. Hostnames use the first address
returned by Zi. Use a multicast address or DNS name for the group.
The module no longer reads `PGM_NETDB` or the system network alias database.
Choose the same PGM destination port and UDP encapsulation port on each
participant. Native PGM on the epoll provider requires raw socket permission
on Linux. With Zutcp, configure the packet device before initializing the Hub.
Local UDP multicast reaches all joined Hubs.
OpenPGM's UDP repair requests are unicast to the sender's host and
encapsulation port. For deployments that rely on repair, put UDP senders
on distinct IP addresses or use distinct port assignments and compatible
receivers. Multiple local sockets sharing a unicast port cannot each
receive every repair request.

The publication limit depends on the configured window and packet size.
Fragmentation defaults to enabled. With `fragment: false` each nonempty
flush sends one packet. At a 1,500-byte IPv4 MTU, the payload limit is 1,448
bytes for UDP encapsulation and 1,452 bytes for native PGM. Native PGM
reserves enough space to repair the packet with IP Router Alert. The Zi
provider's available transmit buffer space can lower these limits. A write
that crosses the bound discards the current publication and fails the
stream immediately. Flush each publication separately to reuse the full
payload allowance.

The Hub uses the selected Zi provider for receive, original sends and repair.
UDP binds the encapsulation port. Native PGM uses IP protocol 113 and opens
an additional transmit endpoint for packets that carry Router Alert.
The receive window retains provider backing. The Hub passes an eligible
single-packet publication to application framing in that backing and
gathers multi-packet publications into one application buffer. Parity can
require the receive window to retain its own bytes.

The PGM transmit window retains each original in provider Tx backing. An
outstanding provider submission holds a separate reference. Repairs use
their own backing so they can update the header while leaving the original
available. If the Tx pool is full, the publication waits at its current
fragment. A publication completes after its final original packet receives
a provider send result. A local refusal keeps the pending packet in place.
Hub close drains publication callbacks and closes the provider endpoints.
