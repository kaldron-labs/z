# OpenPGM multicast interoperability fixture

Build the fixture from the repository root. The
[canonical C peer](../interop/README.md) is a fixture dependency.

```sh
git submodule update --init -- zmq_pgm/ext/openpgm
./zconfig.sh --components mq_pgm --itest-modules mq_pgm --build-dir build/mq
cmake --build build/mq --target zmq_pgm-itest-tests
zmq_pgm/itest/pgmnet.sh build/mq
zmq_pgm/itest/pgmnet.sh --native build/mq
zmq_pgm/itest/pgmnet.sh --shared build/mq
```

Use your configured build directory in place of `build/mq`. The helper
uses `sudo` and `ip` to create and clean up a private veth network.
The default puts the Hub and peer on distinct IPv4 addresses. The native
run grants raw socket permission inside the fixture namespaces. The
fixture uses PGM destination port 21200 and UDP encapsulation port 21201.
It runs serially. Set `ZMQ_CAPTURE` to an output path to keep a
`tcpdump` capture on the Hub's interface. The AF_PACKET fixture captures on
the peer interface so it can observe output sent with queue bypass.

The standalone C peer echoes marked updates in the other direction.
The fixture exercises omitted and explicit `fragment: true` with a
multi-buffer publication and a second-fragment retry. For
`fragment: false`, it checks the exact single-packet payload boundary, successive
flushes, and rejection before any packet or completion. The send hook
counts data packets and inspects the fragment option separately from
the echo. To inspect the emitted packets on an isolated veth interface,
capture `udp port 21201` with `tcpdump` on that interface.

The peer suppresses multicast delivery of selected originals while keeping
them in its repair window. The fixture drops one update for the repair
case and forty updates for interruption with a 32-packet peer window.
In the distinct-address topology the fixture also suppresses one Hub
original and verifies that the standalone peer sees the Hub's repair.
The shared-port case puts both implementations on one address and
selects matching socket sharing options. The last bind receives local
UDP unicast repair requests in that case.

Configure `mq_pgm,utcp,pkt_afp` with the `--itest-modules mq_pgm` selector to
include the Zutcp/AF_PACKET fixture. It uses a namespace-local nftables
rule to suppress one original while allowing its repair through.

```sh
cmake --build build/mq-provider --target zmq_pgm-itest-tests
zmq_pgm/itest/pgmnet.sh --afp build/mq-provider
zmq_pgm/itest/pgmnet.sh --afp --native build/mq-provider
```
