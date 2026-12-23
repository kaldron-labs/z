# Initial architecture review

Preflight passed for 15 readable text files, zero images and zero attachments.
The target was the initial 235-line draft of the [plan](plan.md). The supporting files
were [the goal](goal.md), cmake/ZTargets.cmake, zdb/src/Zdb.hh,
zf/src/{CMakeLists.txt,ZfStruct.hh,ZfTuple.hh}, zf/test/{ZfSkipTest.cc,ZfStructTest.cc},
zfb/test/ZfbTest.cc, zfix/src/ZfixSession.hh, zfix/util/load_fix.hh,
ztc/test/ZtcSchemaTest.cc and zu/src/{ZuStruct.hh,ZuTL.hh}.

## Architecture reviewer

- **Z1 Major — Declaration and field order.** A ZuStruct-only base passes
  registration and supplies Adapt, but lacks Zf runtime field wrappers.
  Specify the Zf contract and a negative test. See
  [ZuStruct](../../../zu/src/ZuStruct.hh#L446) and
  [ZfField_Decl__](../../../zf/src/ZfStruct.hh#L4126).
- **Z2 Nit — Duplicate IDs.** Explain why eager construction of
  [ZuFieldNames](../../../zu/src/ZuStruct.hh#L500) is excluded or compare its
  cost. The author has already ruled out expensive additional validation.

## Inventive catalyst

- **I1 Major — Registration and facets.** A facet registered on the secondary
  base alone remains reachable through pointer conversion. Its field wrappers
  expect the secondary base address. Two base registrations can be ambiguous.
  Test derived fallback overloads for both fields and matchers, including
  custom and explicitly registered facets. Account for added overload resolution.
