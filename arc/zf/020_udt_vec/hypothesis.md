# UDT vectors and reusable field metadata

`ZfTupleSchema` will register enum, flags and UDT metadata separately and return stable pointers. `addType` will accept `Info` by value with a null default, and callers will explicitly set enum or flags properties for scalar and vector codes. `UDTVec` will expose a borrowed `ZuVArray<const void *>` with metadata-driven printing and scanning where supported, preserve contiguous native values and inline scalar children, and deep-copy runtime vector elements into `ZtArray<ZuPtr<ZfAnyTuple>>` with schema-directed destruction and matching heap deallocation.

## Agreed requirements

1. `addEnum`, `addFlags` and `addUDT` each add only the named metadata to a schema-owned list. `addType` takes `ZfVFieldType::Info` by value.
2. Runtime vector setters deep-copy each child. `~ZfAnyTuple()` calls the schema to destroy fields. Field size and offset stay constant as the vector grows.
3. Native reflected UDT vectors such as `ZtArray<MyStruct>` keep contiguous elements and expose the same borrowed view. Use element UDT metadata for printing and scanning where available.
4. Callers explicitly set the enum or flags property. The type code identifies UDT metadata.
