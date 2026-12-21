# OpenPGM multicast integration fixture

Build and run from the repository root:

```sh
cmake --build build/mq --target zmq_pgm-integration-tests
ctest --test-dir build/mq -L '^zmq_pgm-integration$' --no-tests=error --output-on-failure
```

Use your configured build directory in place of `build/mq`. CTest
supplies `ZMQ_MODULE` and `ZMQ_PEER`. Set `ZMQ_NETWORK` to select the IPv4
interface and group, for example `eth0;239.192.42.2`. The default uses
the host's multicast route to `239.192.42.2`. The fixture uses PGM
destination port 21200 and UDP encapsulation port 21201. It runs serially.

The standalone C peer echoes marked updates in the other direction.
To exercise loss, it temporarily turns off local copies of original
multicast data. The originals still enter the sender's repair window.
The fixture drops one update for the repair case and forty updates for
the interruption case with a 32-packet transmit window. The peer binds
last so it receives local UDP unicast repair requests. Run on an
isolated test network when possible because suppressed local copies may
still leave the interface. Native PGM requires raw socket permissions
and is outside the UDP fixture.

For isolated Linux testing, run the fixture in a private network namespace
with a veth pair and an IPv4 address on the selected endpoint. Bring both
links up, route the fixture group through that endpoint, and map the
namespace hostname to the selected interface address for OpenPGM's
interface lookup. Set `ZMQ_NETWORK` to that IPv4 address followed by the
group. Keep the standalone peer in the same namespace to exercise local
multicast loss and unicast repair.
