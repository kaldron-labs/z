# Minimal Zrest examples

The [client](../../../zrest/example/zrest.cc) and
[server](../../../zrest/example/zrestd.cc) share one
[JSON message](../../../zrest/example/zrest.hh) and a loopback POST route.
The [OAuth fixtures](../../../zrest/itest/EGM.md) own the former workload
options and schemas. The unit and interoperability targets have no dependency
on the example sources or programs.

The OAuth callback requests port zero from the TCP listener and uses the
assigned port in the redirect. This removes the separate bind and close
that left the port available to another process before listener startup.
[Zhttp](../../../zhttp/src/ZhttpServerImpl.hh) accepts port zero for TCP
alone. [Zi](../../../zi/src/ZiMultiplex.hh) already reports the assigned port.

## Verification

On Linux with the existing Clang network build, the manual echo exchange,
a second curl POST, interrupt shutdown, ZhttpTransportContractTest,
zrest-unit and zrest-interop passed. Ninja listed no example paths for
the two Zrest test targets. The change audit found no issues in the new
examples. Existing findings remain in the moved fixtures and dependencies.
