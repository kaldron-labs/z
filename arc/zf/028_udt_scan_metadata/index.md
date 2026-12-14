# UDT scan metadata

`ZfVFieldUDT` carries the UDT scan and vector callbacks. Scalar scans
use `ZfVFieldScan` for both value parsing and in-place child scans.
Native fields with accessor-specific callbacks get their own bound
metadata. Runtime scalar and vector fields share the child metadata
registered by `ZfFactory`.

`VecFn` supplies live elements for in-place scanning of mutable vectors.
The scanner skips UDT vector fields without `Mutable`.

[Field descriptor](../../../zf/src/ZfStruct.hh) · [Vector scanner](../../../zf/src/ZfStruct.cc)
