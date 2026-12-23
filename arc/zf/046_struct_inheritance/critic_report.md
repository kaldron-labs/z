# Feature critique

## Design

- **D1 Blocker — Registration and facets.** An unregistered derived facet
  can return secondary-base descriptors. See [field lookup](../../../zu/src/ZuStruct.hh#L474)
  and [descriptor creation](../../../zf/src/ZfStruct.hh#L4321). Require safe
  missing-facet behavior and test an explicit derived render.
- **D2 Major — Declaration and field order.** Registration plus pointer
  conversion admits plain ZuStruct accessors that lack runtime metadata.
  Distinguish plain Zu, unknown and empty Zf bases in tests.
- **D3 Major — Duplicate IDs and Lookup by field ID.** Compare direct ID
  bases with the existing uniqueness table and explain the cost of replacing
  ordinary lookup versus a separate inherited lookup API.

## Structure

- **S1 Major — Technical Plan.** Alternatives for field adaptation, lookup
  and duplicate handling remain undocumented in this partial draft.
- **S2 Major — Cost and verification boundaries.** State the data corruption
  risk and the compile-time implications of broad lists and deep inheritance.
  Specify how to assess overhead.

## Style

- **T1 Major — Non-Goals.** Distinguish stable overload behavior for existing
  registrations from the change in public macro expansion.
- **T2 Nit — Cost and verification boundaries.** Give workload sizes and
  a decision rule for timing and peak memory.
- **T3 Nit — Duplicate IDs.** Record the Clang probe cases and invocation
  so another developer can reproduce the evidence.
