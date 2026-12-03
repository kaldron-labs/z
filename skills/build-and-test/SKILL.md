---
name: build-and-test
description: Plan or run incremental Z builds and tests at verification milestones using the current configuration.
---

# Build and test constraints

Apply these constraints during implementation and verification. Include them in the plan.

`plan.md`: retain current build configuration:
- rebuild infrequently
  - batch source code changes into large batches
  - do not rebuild or retest until major milestones are reached
- rebuild incrementally, re-using current build artifacts
- other build configurations are out of scope
  - other compilers
  - other release/debug build flags
  - other platforms
- defer dependent rebuilding to the end of the implementation
- use valgrind sparingly:
  - to debug memory corruption as needed
  - as a final memory leak and corruption gate
