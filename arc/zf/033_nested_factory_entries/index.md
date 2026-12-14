# Nested factory entries

[`ZfFactory::UDTs`](../../../zf/src/ZfTuple.hh) is a named array of
`Nested` entries. A loaded entry retains the child factory and its format
descriptor. The descriptor backs the field names, delimiters and formatting
settings for that child. A manually registered entry borrows the supplied
factory. Its descriptor remains at a stable address as the array grows.

[Loading](../../../zf/src/ZfFactoryData.cc) resolves child indexes while
walking the saved schemas in order. Parents retain the child entries they
use. This replaces the root-wide child array and its reverse teardown loop.

[ZfTupleTest](../../../zf/test/ZfTupleTest.cc) exercises a child shared by
the root and a branch, extension after reloading and round trips of renamed
fields after the original factories have been destroyed.
