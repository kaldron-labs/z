# Hub buffer allocator accessors

[Phase 070](../070_workload_buffer_allocators/index.md) moved registrations to
the workload multiplexer. The hub retains each registration at startup.
Callers use the owning hub directly or reach it through a link or channel.

HTTP channels resolve app and metadata allocators through their server or
client pool. WebSocket codecs use their link's hub. JSON-RPC, gRPC, and
SSE assemblers use their bound channel or hub. FIX transmit and control
paths follow their existing owner. D-Bus build callbacks take only a
message serial and use their client or server's allocator accessor. REST
work delegates SSE producer creation to its server. The administration
cursor encoder uses the table already held by its query.

The [I/O guidelines](../../../docs/io.md#allocator-registration) and
[audit skill](../../../skills/audit/SKILL.md#static-verification) specify the
startup and accessor requirements.

The Clang Debug build and focused allocator, protocol, and headless
integration tests passed, including REST, MCP, FIX over TCP and TLS, and
D-Bus Vault calls.

The follow-up D-Bus audit replaced seven single-pointer callback closures
with built-in `ZmFn` bindings in the client and server. The bindings preserve
the existing callback signatures, frame moves, and shutdown order.
