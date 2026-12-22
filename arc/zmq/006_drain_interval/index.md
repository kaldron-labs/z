# Hub drain interval

Renamed the [hub configuration field](../../../zmq/src/Zmq.hh) from
`HubCf::drain` to `HubCf::drainInterval`. The default remains 10 seconds.
The [publication test](../../../zmq/test/ZmqHubTest.cc) sets a 50 ms interval.
