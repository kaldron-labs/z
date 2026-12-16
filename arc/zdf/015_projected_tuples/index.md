# 015 · Projected dataframe tuples

The dataframe callbacks for `follow`, `followBy` and `followTime` now take
a `const ZfVTuple &` after the control and offset. Rebuild callers and
read selected fields through the tuple's own schema. The
[projection example](../../../zdf/example/zdfprojection.cc) selects price
and quantity from a trade and reads them as `Float` and `UInt64`.

[FollowCtrl](../../../zdf/src/ZdfRead.cc) builds the projection once per
subscription. Each selected field needs a distinct name. The schema keeps
the requested order and field types. [TupleBinding](../../../zdf/src/Zdf.cc)
populates the destination from either the historical batch or live values.
The tuple owns its string fields and lives for the callback. Bound readers
continue to populate their native object or runtime tuple directly.
Individual series still deliver scalar values.

The [dataframe guide](../../../zdf/README.md#reading-tuples-and-series)
describes the callback and the separate bulk series buffers. The new
tuple contract also applies to future direct text and byte fields.

## Verification

Rebuilt the current Clang debug configuration. The Zdf and ZdfPq unit
and integration suites passed. All four examples produced their documented
output, including both epoch modes for the import example. Memcheck found
zero errors and zero lost bytes in `ZdfTest`. It reported 33,952 bytes
still reachable. The change-scoped Zdf audit selected 14 files with no
findings or errors. It also emitted parser recovery diagnostics.
