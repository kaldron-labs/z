# Container symbol compression

The audit found concrete container aliases that exposed their full queue or
node specializations in downstream symbols. The conversion gives the reviewed
containers and generated nodes their own type names.

- Zfix constructs the reference-counted payload directly in its queue node for
  [control work](../../../zfix/src/ZfixLinkTx.hh),
  [transmit output](../../../zfix/src/ZfixTx.hh),
  [wire output](../../../zfix/src/ZfixWire.hh), and
  [FIXP history](../../../zfix/src/ZfixFIXPLink.hh).
  [FIXP receive](../../../zfix/src/ZfixFIXPRx.hh) and
  [trace](../../../zfix/src/ZfixTrace.hh) retain their existing node policies.
- [gRPC work](../../../zgrpc/src/ZgrpcEndpoint.hh) uses `WorkData` as the
  polymorphic base. [MCP serial work](../../../zmcp/src/ZmcpClient.hh) keeps the
  `ZmObject` base shared by its stacked nodes. The inner heaps stay disabled.
- The client queues in [gRPC](../../../zgrpc/src/ZgrpcClient.hh),
  [MCP](../../../zmcp/src/ZmcpClient.hh), [REST](../../../zrest/src/ZrestClient.hh),
  and [JSON-RPC](../../../zjrpc/src/ZjrpcHTTP.hh) use `ZmPQueueDeriveT`.
  [WebSocket](../../../zws/src/ZwsHub.hh) uses the
  [explicit-node form](../../../zm/src/ZmPQueue.hh) to keep the existing
  `ClientLink` allocation and links.
- Both [Zi I/O buffer lists](../../../zi/src/ZiIOBuf.hh) now use their concrete
  generated node as the actual storage type.

The mangled `ZmPQTx::send(ZmRef<...>)` symbol in `ZfixTxTest` fell from 507
characters to 144 with the same Clang configuration.

Clang ASan and LeakSanitizer passed the priority queue test, the Zi, Zfix,
gRPC, MCP, REST, and WebSocket unit suites, and all 279 Zfix integration checks.
The gRPC, JSON-RPC, and MCP HTTP client integration sources also passed Clang
syntax checks. `ZjrpcJSONTest` failed its numeric formatting assertion in
both the rebuilt and pre-change binaries. The source verifier found no issues
on changed lines.
