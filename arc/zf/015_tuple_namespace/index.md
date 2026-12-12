# Tuple namespace

Moved Layout, TupleField and TupleAccess into `ZfTuple_` in
[ZfTuple.hh](../../../zf/src/ZfTuple.hh) and updated
[ZfTuple.cc](../../../zf/src/ZfTuple.cc). The field macro still uses
vector views from `ZfStruct_`.

ZfTupleTest passed in the Clang debug build.
