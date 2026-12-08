# Workload buffer allocator ownership

Local telemetry exposed repeated `ZiMultiplex.Connect` tables. Several protocol
and serialization helpers constructed separate multiplexers solely to register
buffer allocators. Those allocators could supply backing storage incompatible
with the transport provider running the workload.

Protocol setup now registers buffer allocators on the workload multiplexer
and passes handles to the code that builds or reassembles buffers. HTTP/2
frame splitting uses the active transmit allocator. Codec-only test fixtures
construct their sample allocators directly. Fixtures that exercise real
transport I/O register through its workload multiplexer. The telemetry
publisher builds shared ring and alert file frames in owned byte storage.
These frames stay within the publisher's ring and file paths.

The [I/O guidelines](../../../docs/io.md#allocator-registration) and
[audit skill](../../../skills/audit/SKILL.md#static-verification) specify the
ownership rule. [zverify](../../../tools/zverify/cpp.mjs) checks static and
temporary instances, including directly embedded multiplexer members,
allocations into static storage, and local multiplexers used only for
allocator registration or lookup.

Verification covered the Zdb buffer and saga suites, QUIC and user-mode TCP
provider tests, HTTP/1 through HTTP/3, REST and JSON-RPC endpoint tests,
telemetry frame reassembly, D-Bus and Vault interoperability, and native
FIX sessions and recovery over TCP and TLS.
