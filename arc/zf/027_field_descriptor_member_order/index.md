# Field descriptor member order

Both `ZfVField` constructors list initializers in declaration order.
The tuple factory and the database backends use constructors and named
members. The source review found no hard-coded descriptor offsets or
positional aggregate initialization in dependents.

The new member offsets require binaries that exchange `ZfVField`
descriptors to use the same header layout. No rebuild was run.

[Field descriptor](../../../zf/src/ZfStruct.hh)
