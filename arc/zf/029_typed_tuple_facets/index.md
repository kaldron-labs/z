# Typed tuple facets

[`ZfTuple<O, Facet>`](../../../zf/src/ZfTuple.hh) exposes its writable
fields through `ZuFields` for the selected facet. [Default facet lookup](../../../zu/src/ZuStruct.hh)
lets the tuple and its keys select that facet when the caller omits it.
[Schema descriptors](../../../zf/src/ZfStruct.hh) pass the parent's facet
through nested records and vector elements for printing and scanning.

[`ZfTupleTest`](../../../zf/test/ZfTupleTest.cc) checks the summary facet's
field list, runtime schema and key. It also checks that nested scans preserve
excluded fields and that typed and runtime printing use the same names.
