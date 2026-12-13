# UDT vectors and reusable field metadata

The [final plan](plan.md) defines the implementation and release checks. The
[implementation readiness review](implementation_readiness_report.md)
and [resolution report](goldfish_review_report.md) cover all 16 findings.
The [working hypothesis](hypothesis.md) and [concept brief](concepts_brief.md)
record the original design.

The plan extends [ZfStruct](../../../zf/src/ZfStruct.hh) with a common
view of contiguous native UDTs and separately owned runtime children.
[Mutable vector getters](plan.md#mutable-vector-getters) support indexed
assignment, append and growth beyond the end. Scanning `[1,2]` into
`[2,3,4]` yields `[1,2,4]`. The whole-vector setter still replaces or
clears the field. A mapped vector getter borrows the row that supplies
its wire view. The [reflection guide](../../../zf/README.md#zfstruct-describe-the-object-first)
describes both getter exceptions.

The dashboard uses a display format for scalar UDT cells, keeping
versions and CPU masks in their existing text form. [Dashboard renderer](../../../zdash/src/zdash.cc)

[ZfFactory](../../../zf/src/ZfTuple.hh) separates metadata
registration from type creation. The [tuple lifetime rules](plan.md#destruction-and-failed-construction)
keep runtime headers in place while typed tuples copy or move their
values. The exported `ZfAnySchema` supports whole-record scanning with
[configurable delimiters](plan.md#formatting-and-scope-matching),
a 128-scope limit and an `int` byte count.

## Verification

The retained configuration is `build/clang-debug`, a Clang Debug
contributor build with all components selected. Its build graph exposes
`zdash`, `ZdbTest`, `zdbsltest` and `zfbiobench` for the explicit
dependent build. The [focused test commands](../../../zf/test/README.md#reflection-tuple-ownership-and-record-round-trips)
also cover the shared-library record scan and Memcheck checks.

- The six focused executables passed under zprove with 288 top-level
  tests. The Zf module suite passed with 15 executables and 420 tests.
- The FlatBuffers unit executable passed with the mapped vector
  binding. An additional probe read every reflected value after the
  accessor returned and confirmed that the mapped view rejected writes.
- Full Memcheck runs of `ZfStructTest`, `ZfTupleTest` and
  `ZfVectorTest` reported zero errors and zero definite or indirect
  leaks. `ZfTupleTest` observed all 14 expected aborts in isolated
  subprocesses. Its counting heaps balanced allocations and releases.
- The implementation audit found no issues on changed lines. Broader
  checks of the mapped benchmark and dashboard reported existing
  findings outside the edits.
- The root production build and explicit targets `zdash`, `ZdbTest`,
  `zdbsltest` and `zfbiobench` passed. All 31 enabled suites passed
  under `make test`, with 428 test programs and 4,511 reported tests.

Release the live views and tuples before deploying or rolling back the
matching headers, libraries and dependents as a set.

## Compact printing

The formatter now supports `ZtFmt::Compact<>` and `ZtVFmt::compact`.
The default adds one ASCII space after vector, key and field-pair
separators. Compact printing omits those spaces. Both forms use the
same scanner. See the [format guide](../../../zt/README.md).
