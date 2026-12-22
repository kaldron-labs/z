# Hub module path

[`HubCf::module`](../../../zmq/src/Zmq.hh) uses `Zmq::CfString` with
the same `ZuDerive` pattern as [`Zdb_::String`](../../../zdb/src/ZdbTypes.hh)
and a dedicated `Zmq.CfString` heap ID.

The [lifecycle test](../../../zmq/test/ZmqHubTest.cc) changes the source
buffer after passing a `const char *` and checks that the configured path
is unchanged.
