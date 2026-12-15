# Dependent field declarations and adapters

Stored arrays of records now use `UDTVec`. The
[FlatBuffers](../../../zfb/src/zflatc.cc) and
[Protobuf](../../../zpb/src/zprotoc.cc) generators emit that field code.
Their codecs and reflection paths use the same declaration. The
[FIX adapter](../../../zfix/src/ZfixFmt.hh) uses it for repeating groups
and checks the element schema. Maps and custom representations retain
their format-specific handlers.

[ZfStruct](../../../zf/src/ZfStruct.hh) selects the concrete element type
when loading record vectors and boxed integers. Optional computed values
and empty unions can be omitted without comparing unrelated types or
inactive payloads. JSON declarations use the common field properties.
[MCP parameter headers](../../../zmcp/src/ZmcpClient.hh) follow the same
omission rules. [GTK columns](../../../zgtk/src/ZGtkTreeModel.hh) use
the active fields for formatting and sorting.

[ZfConfigTest](../../../zf/test/ZfConfigTest.cc) checks that a factory
built from a typed TOML declaration can read and reproduce the native
schema's output for nested vectors. [ZumMgmtTest](../../../zum/test/ZumMgmtTest.cc)
covers empty and populated catalog lists. The ASN.1 and CBOR tests
exercise record vectors on the wire.
