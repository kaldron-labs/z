# Repair plan for the repair-review follow-up

Date: 2026-10-18.

Sources: the follow-up review of [zhttp/repair-review.md](zhttp/repair-review.md),
the current implementation, and [GUIDELINES.md](GUIDELINES.md). Historical
implementation and validation evidence remains in [findings.md](findings.md).

This document is a plan, not an implementation or a new acceptance result.
Repair the demonstrated correctness and API defects first. Address added
storage/allocation costs and retained guideline issues separately, preserving
the shutdown and shard-ownership guarantees established by the earlier work.

## Governing requirements

- Follow GUIDELINES.md and applicable module instructions in full. Establish
  the contract, violated invariant, owning component and dependent callers
  before each edit. Preserve unrelated working-tree changes and diagnostics.
- Retain the current build configuration:
  - Rebuild infrequently. Batch source code changes into large batches; do
    not rebuild or retest until major milestones are reached.
  - Rebuild incrementally with `make -j8`, reusing current build artifacts.
    Do not clean or reconfigure.
  - Other build configurations are out of scope: other compilers, other
    release/debug build flags, other platforms, additional build directories
    and sanitizer configurations.
  - Defer dependent rebuilding to the end of implementation.
- Use Valgrind sparingly:
  - To debug memory corruption as needed.
  - As a final memory leak and corruption gate.
  Use `libtool exec` for source-tree debugging tools; never execute `.libs`
  binaries directly.
- Stop remains idempotent and best effort. Complete every shutdown step and
  leave Stopped even on failure. Do not restart resources to undo a failed
  stop. A separately queued start performs fresh startup.
- Main controls process multiplexer startup independently of activation.
  Zdb up/down controls listeners, preserving role/generation fences and
  retirement before reactivation. Keep database readiness distinct from
  process engine state.
- Final releases stopped, drained resources. It must neither initiate stop
  nor wait. Preserve callback-finalization and queued-opposite semantics.
- Keep Rx/Tx state on its owning shard. Do not remove lifetime credits or
  synchronization merely to reduce a cost. Prove the replacement drain
  contract before removing a reference, allocation, post or atomic operation.
- Propagate necessary API changes through dependents without compatibility
  shims, pure base-forwarding setters or additional public tuning knobs.
- Record allocations, size-class effects, bytes, copies, reference operations,
  atomics, scheduler posts and inspected work. Distinguish source-proven costs
  from measured latency/throughput; passing functional tests proves neither.

## Findings and priorities

| ID | Priority | Finding | Classification |
| --- | --- | --- | --- |
| R1 | High | Alt-Svc eviction advances its iterator only inside a debug assertion. | Introduced correctness defect; release admission can exceed maxOrigins. |
| R2 | Medium | H2Config exposes inherited TLS setters returning TLSConfig references. | Introduced dependent API defect; inline configuration loses its outer type. |
| R3 | Medium | Dynamic ZmLHash backing adds an alignment prefix before power-of-two rounding. | Introduced framework-wide memory-footprint cost. |
| R4 | Medium | ResponseRecord carries H1 ordering tree links for every protocol. | Introduced common-path storage cost; H1 algorithmic repair remains necessary. |
| R5 | Medium | Daemon/provider graph credits add separate allocations and completion posts. | Introduced hot-path cost; graph lifetime coverage remains necessary. |
| R6 | Medium | REST shutdown repeatedly reposts a readiness check without progress. | Retained polling issue, extended by session-drain accounting. |
| R7 | Policy | Inactive Alt-Svc entries can retain expired storage. | Retained, explicitly documented deterministic-reclamation exception. |

Do not treat a documented amber as an automatic permission to expand scope,
or a source cost as proof of a measured performance regression. Conversely,
documenting a cost does not establish that it is minimal or guideline-compliant.

## Phase 0: contracts and occurrence inventory

Before implementation, inventory:

1. Alt-Svc update/lookup/removal, admission limits and owning lifecycle.
2. H2Config TLS getters/setters, implicit base conversions, constructors and
   inline expressions throughout source, tests, examples and other dependents.
3. Dynamic/static/local ZmLHash allocation and free paths, resize old-capacity
   handling, codec identities and the heap-manager bootstrap specialization.
4. ResponseRecord concrete allocation shapes, protocol use and route/ready
   queue membership, including cancellation and late application submissions.
5. DaemonWork/ServerWork allocations and every DB/saga/signing/HTTP descendant
   that can survive the application result or request-node retirement.
6. REST work retirement, SSE producer credit release, session cancellation,
   transport-stop completion and final Rx/Tx barriers.

Record introduced changes separately from retained behavior. Use current
symbols rather than historical line numbers. Audit declarations and callers;
audit scope does not authorize unrelated edits.

## Phase 1: repair the two demonstrated defects

### R1: Alt-Svc admission must enforce its bound in every build

Files: `zhttp/src/ZhttpAltSvc.cc`, `ZhttpDiscovery.hh`, relevant cache tests.

- Move the required iterator advancement outside the debug-only assertion.
  The iterator must select a victim before deletion regardless of ZDEBUG.
- Preserve the iterator's narrow scope: finish deletion/traversal before
  adding or replacing an entry. Do not add an expired-entry scan or timer.
- Preserve existing replacement, clear and max-age-zero invalidation behavior.
  Keep maxOrigins zero admission behavior explicit and consistent.
- Inspect assertions in the touched admission/removal paths for other required
  side effects. Use the appropriate assertion/fallback only for the invariant;
  required work must not depend on whether an assertion is compiled out.

Acceptance: zero-, one- and multiple-origin cases; repeated admission at full
capacity; replacement; clear; invalidation; and malformed-input preservation.
Assert the actual count and expected victim/remnant behavior. Source review
must establish identical required execution with or without ZDEBUG; do not
introduce a second build configuration to verify this repair.

### R2: preserve H2 inline configuration without exposing narrowing setters

File: `zhttp/src/ZhttpConfig.hh`, with all necessary dependent migrations.

- Retain the canonical `tls()` accessor and `tls(lambda)` operation returning
  the outer H2Config as an rvalue, following ZiMxParams::scheduler().
- Prevent TLS setters from being callable directly on H2Config with a narrower
  return type. Removing the public using declarations alone is insufficient
  while TLSConfig remains a public base.
- Prefer composition or restricted inheritance with explicit TLS access.
  Migrate TLS field access and required base conversions through `tls()`.
  Do not replace the old forwarding-setter family with another such family.
- Audit initialization, copying/moving, metadata and dependent fluent
  expressions after changing the representation or inheritance boundary.

Acceptance: compile-time ZuAssert/detector checks establish the outer type of
the supported fluent expression and reject narrowing direct-setter exposure.
Exercise mixed H2/TLS configuration in a representative dependent, confirming
that both sets of values survive. Propagate intentional source incompatibility
through repository callers rather than preserving the defective interface.

## Phase 2: remove avoidable storage and allocation amplification

### R3: identified hash backing without unnecessary size-class amplification

Files: `zm/src/ZmLHash.hh`, `ZmHeap.cc`, related heap/hash tests and codec users.

The current variable heap adds an alignment-sized prefix to a payload whose
size is already known by the table. A 4,096-byte payload plus 64 bytes selects
an 8,192-byte class. The change affects ordinary dynamic ZmLHash users beyond
HTTP; static inline tables and the bootstrap exception are distinct cases.

- Derive allocation and matching deallocation sizes from the table's actual
  slot count and element size. Carry the old allocation capacity correctly
  through resize and every destruction/free path.
- Select an existing identified framework allocation strategy that avoids
  the unnecessary prefix/class-boundary jump where size is already known.
  Evaluate bounded size dispatch or a narrowly factored foundational facility
  before changing shared variable-heap behavior.
- Preserve concrete heap identity, telemetry/tuning, alignment, allocation
  failure policy and allocator/deallocator pairing. Do not restore anonymous
  malloc storage or invent a generic allocation base for concrete objects.
- Preserve the heap-manager bootstrap escape from recursive manager locking.
  Audit specialization signatures and startup/destruction dependencies.
- Record payload versus allocated bytes at representative small, power-of-two,
  adjacent-boundary and jumbo sizes. Include retained cache/arena effects and
  any template/code-size cost of the replacement; do not assert an RSS or
  latency improvement from requested-byte arithmetic alone.

Acceptance: alignment, grow/rehash, lookup, resize/free pairing, recycling and
bootstrap regression coverage. Compare allocation classes deterministically
under the current configuration; require no unexplained doubling at the
demonstrated boundary and no loss of heap identification.

### R4: avoid charging H1 ordering storage to unrelated responses

Files: `zhttp/src/ZhttpCore.hh`, `ZhttpServerImpl.hh`, response allocation/binding
sites and response-stream tests.

- Keep logarithmic H1 pending insertion; do not restore the unbounded sorted
  list. Keep unique sequence rejection and separate ready-queue membership.
- Investigate moving H1 tree intrusion to the concrete H1 record/node or
  another existing protocol-specific allocation. Alternatively, reuse storage
  only after proving that the relevant memberships and lifetimes are disjoint.
- Do not add a wrapper allocation per response, hidden contiguous copies or
  an owner reference to recover the saved words. If the current type-erased
  allocation contract cannot support specialization locally, document that
  constraint and compare the concrete alternatives before broadening the API.
- Measure actual sizeof/alignment and allocator classes for representative
  H1/H2/H3 response types. The three link words are 24 bytes on this target;
  the allocated-byte effect depends on the full concrete object.

Acceptance: reverse-order replies across a scheduler yield, duplicate rejection,
ordered transmission, cancellation, early disconnect and late ChannelRef
submission. Publish the resulting per-protocol size/class comparison. Retaining
the common links requires an explicit, justified cost disposition; it must not
be described as a footprint repair.

### R5: consolidate graph lifetime credits where the concrete lifetime permits

Files: `zum/src/zumd_daemon.*`, `zumd_server.*`, their concrete request/helper
families and relevant lifecycle tests.

- Identify the allocation that necessarily outlives each complete admitted
  graph, including descendants remaining after an early application result.
  Co-locate the credit with that allocation where the lifetime proof permits.
- Do not embed the credit in a request node that can retire before its DB,
  saga or signing descendants. Preserve exactly-once credit return, concrete
  destruction and raw owner back-pointers protected by the full graph drain.
- Audit atomic admission and owner-return posts independently. Remove or
  coalesce work only when the owning-shard and stop/admission race proof
  supports it; do not trade a necessary handoff for a non-owner field access.
- Keep a separate identified concrete credit where sharing genuinely requires
  it and consolidation would add allocations, cycles or broader lifetime
  changes. State which operation families retain it and why.

Acceptance: held signing/DB/saga completions, application completion before
helper retirement, stop during active work, callback-driven finalization and
restart. Record allocations/ref operations/atomics/posts per admitted operation
before and after; benchmark only the affected path if a runtime speed claim is
needed. Do not use synthetic correctness tests as latency evidence.

## Phase 3: event-driven drainage and retained residency

### R6: replace REST shutdown polling with completion notifications

File: `zrest/src/ZrestServer.hh`, with necessary SSE/producer interfaces.

- Arm stop's drain condition on the owner shard and retain the transport-stop
  result. Re-evaluate it when a relevant prerequisite changes: work retires,
  the last SSE post/producer credit returns, session cancellation finishes,
  or transport stop completes.
- Replace unconditional self-reposting while nothing has changed with these
  actual completion notifications. Bound and coalesce cross-shard notifications;
  do not add a post per SSE byte/chunk or poll through a timer.
- Prove the last-credit-before/after-arm race cannot lose a wakeup. Keep owner
  lifetime valid until the final notification and Rx/Tx barriers complete.
- Reuse canonical engine transition state; retain only bookkeeping for real
  transport/credit/barrier prerequisites. Do not introduce a second lifecycle
  state machine or call stop from final.
- Keep bounded cancellation continuations that perform actual work. Verify
  their budget counts inspected entries, including cancelled/nonmatching ones;
  distinguish these from readiness checks that merely repost themselves.

Acceptance: deterministically hold each prerequisite separately, confirm stop
remains pending, then release it and observe one completion after the final
barriers. Include release-before-arm, release-after-arm, simultaneous final
credits, failed transport stop, repeated stop and restart. Use continuations
and main-thread ZmBlock/ZmSemaphore; no sleeps or completion polling.

### R7: resolve the inactive-expiry contract explicitly

Files: `zhttp/src/ZhttpDiscovery.hh`, `ZhttpAltSvc.cc`, cache lifetime owners.

- Separate logical expiry, admission bounds and physical residency. R1 fixes
  the bound; it does not reclaim entries merely because time passes.
- Establish which real owner events can reclaim entries deterministically:
  replacement, lookup, explicit invalidation, owner retirement and cache final.
  Do not add background scans, periodic GC or scan-on-admission as a shortcut.
- Immediate wall-clock reclamation during complete inactivity requires a
  triggering event; it cannot be promised while forbidding all such events.
  Record that contract conflict explicitly. If bounded inactive residency is
  retained, it remains a named policy exception, not full compliance with
  immediate deterministic reclamation. Do not silently disable useful caching
  or invent a user-approved exception.

Acceptance: expired alternatives are never returned, explicit owner events
release their owned values, admission remains bounded, and documentation states
the actual residency contract. If policy remains unresolved, mark this item
unresolved separately from the repaired release admission defect.

## Related cost checks within the changed paths

Preserve the separate H2 Rx/Tx native/id snapshots and ordered publication.
Their extra post/reference/storage cost repairs a shard violation; removing
them requires another valid ownership design, not a return to shared access.

While touching drain paths, qualify budgets precisely. H2 collection-array
growth can relocate multiple handles inside one logical batch, and a hash
iterator can scan empty buckets before returning one entry. A returned-entry
budget is not proof of a bound on all inspected slots or allocator latency.
Repair a demonstrated starvation path with owner-affine cursors/intrusive
enumeration or bounded storage where appropriate; otherwise retain the exact
limitation without claiming a hard per-turn latency bound. Do not mechanically
replace every hash or dynamic array in the repository.

## Implementation order and validation milestones

1. Complete the occurrence inventory and source/design review. Implement R1/R2
   together; batch the chosen R3/R4/R5 changes and R6 drainage repair before
   dependent rebuilding. Keep independent patches reviewable. Resolve or
   explicitly retain R7's policy status without disguising it as implemented.
2. At implementation completion, rebuild changed foundational libraries before
   dependents. Use one coherent top-level incremental `make -j8 all` where
   necessary to refresh the hierarchy. Require a warning-free build and build
   default all targets before the corresponding make test targets.
3. Run the affected heap/hash, Alt-Svc/configuration, response-ordering,
   REST/SSE and Zum graph-lifecycle tests against those fresh artifacts.
   Use ZuTest/ZuTestUtil, parse/log conventions and directory make test wiring.
   Keep isolated cases in test and complete-program/network cases in itest.
4. Check dependent source and examples for the H2 API migration. Re-run real
   DB-role/cluster gates only if implementation touches their activation or
   runtime contracts; preserve earlier evidence with its actual chronology.
5. Run the final Valgrind gate over changed allocation, response, endpoint and
   graph lifetimes. Preserve raw records and inspect selected leak kinds and
   errors. If using the existing opt-in OpenSSL conditional suppression,
   recheck its documented tool/library version and build ID; disclose matched
   contexts and limitations. Do not mask new errors or lost allocations.
6. Batch any resulting repairs before another validation pass. Repeat checks
   only for a concrete remaining risk or required gate. No build matrix or
   routine per-edit rebuild/test/Valgrind cycle is authorized by this plan.

## Closure

Append dated per-finding dispositions to findings.md and update the current
conclusion in zhttp/repair-review.md, preserving historical evidence. Record
files/symbols, invariant/lifetime proofs, dependent API changes, actual storage
and operation counts, tests run and unmeasured performance properties.

R1/R2 require concrete repair and regression coverage. R3-R5 require a repair
or a specifically justified cost disposition consistent with their contracts.
R6 requires event-driven drainage and its race/lifetime proof. Unresolved
guideline conflicts must remain visible; R7 requires its own policy status.
Do not equate an explained cost, green build or clean Memcheck record
with proof of minimal overhead or full guideline compliance. Review changed
lines for necessity, hard-tab alignment, 98-column source width and the
28-byte naming limit before claiming completion.
