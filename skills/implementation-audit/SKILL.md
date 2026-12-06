---
name: implementation-audit
description: Audit a Z implementation against plan.md for unnecessary work, storage, copies, and thread ownership.
---

# Detailed implementation audit

act as a skeptical principal software engineer
- audit the implementation of `plan.md` against `docs/guidelines.md` and **all** [audit flags](../audit/SKILL.md)
- scrutinize all new in-memory containers
  - can they be replaced by better code algorithms?
  - can they be made leaner or simpler?
  - can multiple containers be consolidated into fewer?
- scrutinize all transforming/parsing/building/formatting/marshalling/unmarshalling
  - are any of these operations redundantly repeated?
  - can any operations be elided by retaining and re-using outputs?
  - can mutations be performed in-place (overwriting) to avoid unnecessary copying?
  - do these operations make use of the correct Z framework capabilities?
- scrutinize all copies and heap allocations
  - can the copy be elided?
  - should in-place mutation be used?
  - can the allocation be replaced by on-stack scratch storage with heap fallback, e.g. `ZtScratch`
- follow the [repair procedure](../audit/SKILL.md#repair-procedure) for each finding and repair demonstrated violations
- limit scope to `plan.md` work

---

scrutinize link, session and connection state (member data):
- are any counters, values etc. duplicative of state maintained in dependencies or in lower layers?
- can member data be simplified or consolidated?
- member data must be clearly marked as one of:
  - immutable: stable following initialization
  - rx-owned: only mutated by the rx thread once initialized
  - tx-owned: only mutated by the tx thread once initialized
  - shared: contended data protected by a lock or atomic, shared by multiple threads
- sharded data access must be consistently respected and asserted
  - cross-sharded access/mutation of rx- or tx-owned data is a fatal error
  - unclean snapshots are permitted for telemetry, logging, etc.
- evaluate if shared/contended data should be rx- or tx-owned and sharded:
  - shared/contended data should be minimized
  - follow `docs/guidelines.md` guidance in this regard
- rx-owned, tx-owned and shared member data members should be:
  - grouped together largest to smallest
  - cache-line aligned in the usual way (refer to existing examples)
- check inheritance, MI and containing of cache-line-aligned data
  - rx-owned, tx-owned and shared cache-line-aligned member data must NOT be inherited or contained by a derived class that **also** declares its own rx-owned, tx-owned or shared cache-line-aligned groups of member data
  - in such cases, member data groups must be flattened and consolidated using appropriate techniques, e.g. CRTP

find performance impairments
- unnecessary copying
- unnecessary use of heap (where stack scratch would be better)
- unnecessary validation
- unnecessary hand-rolled code
  - where use of dependency Z framework capabilities would be better
  - particularly format conversions, printing, scanning, byte-swapping, etc.
- unnecessarily complex algorithms
- repeated evaluation of stable expressions

## Change verification

Run `scripts/zverify --json --change BASE PLAN_PATH` from the checkout
root. Use the plan's baseline for `BASE` and pass the relevant files or
directories after it. Review the findings and coverage gaps against
the plan. On native Windows use `scripts/zverify.cmd`.

Review wrapped C++ declarations for logical parameter groups and template
layout using the [code structure audit reference](../audit/references/code-structure.md#multiline-declarations).
Check declarator columns across inline struct and class definitions using
the [nested data member audit](../audit/references/code-structure.md#nested-data-members).
Check that explicit template arguments cannot bypass function template
constraints. Review predicate-only `decltype` probes for the intended
participation condition.
[SFINAE audit](../audit/references/code-structure.md#sfinae-parameter-constraints)
