# OpenPGM backend

On Linux install the OpenPGM build prerequisites and initialize the pinned
submodule. The build stages and patches OpenPGM inside its binary tree and
installs its SONAME and LGPL notices alongside the SDK. See
[Dependencies](../docs/dependencies.md#linux-messaging).

```sh
git submodule update --init -- zmq_pgm/ext/openpgm
./zconfig.sh --components mq_pgm --profile contributor
make
make test
make itest
```

Configure the [Zmq Hub](../zmq/README.md) with `PGMCf{"interface;group",
port, udpPort}` from `<zof/ZmqPGM.hh>` and a module filename in
`ZMQ_MODULE`. The module is `libZmqPGM.so`. Set the Hub's `rx` and `tx`
to two isolated worker names on the supplied multiplexer. Each OpenPGM
Hub needs its own pair, separate from Zi's reserved threads. This backend
maps a Hub to one multicast group. Application framing supplies the
feed and topic for each publication.

Use an interface and multicast group reachable by all participants.
Choose the same PGM destination port and UDP encapsulation port on each
participant. A zero UDP port selects native PGM, which requires raw socket
permission on Linux. Local UDP multicast reaches all joined Hubs.
OpenPGM's UDP repair requests are unicast to the sender's host and
encapsulation port. For deployments that rely on repair, put UDP senders
on distinct IP addresses or use distinct port assignments and compatible
receivers. Multiple local sockets sharing a unicast port cannot each
receive every repair request.

The local send limit is the socket's `PGM_PDU`. OpenPGM controls its
retransmit window and owns the transport buffers. The adapter holds one
APDU at the head across would-block or rate limiting. If its send becomes
ambiguous, closing admission on that transport prevents reuse of stale
OpenPGM retry state. Pending publications then settle before the watches
and socket are retired.
