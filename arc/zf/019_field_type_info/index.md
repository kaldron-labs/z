# Direct field metadata access

[ZfVFieldType::Info](../../../zf/src/ZfStruct.hh) is a union of pointers.
Typed descriptors and [runtime tuple schemas](../../../zf/src/ZfTuple.cc)
populate the same members. Readers use `info.enum_`, `info.flags` and
`info.udt` directly. The memory, PostgreSQL and SQLite stores now read
the UDT pointer directly as well. Metadata ownership is unchanged.

The Clang debug build passed for ZdbMem, ZdbPQ and ZdbSL. The zf-unit
suite and git diff --check passed. zverify reported existing member
alignment issues outside the edited lines.
