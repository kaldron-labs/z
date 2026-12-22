---
name: import-c-library
description: Plan, implement or review a staged C library port when importing upstream source into a native Z C++ module and vertically integrating it with Z facilities.
---

# Import a C library into Z

Use the nine stages below for a source port. Keep the library's distinctive
algorithms and observable behavior. Transfer control of storage, scheduling,
configuration and I/O to Z. Aim for zero payload copies where lifetimes
permit, minimal allocation and measurable, tunable residual costs.

Read [AGENTS.md](../../AGENTS.md), the module guidance, the goal, prior
fixes and any existing plan. Establish which sources may be copied, which
are references only and which will serve as independent test peers.
For example, [Zquic](../../arc/zquic/000_quic_transport/goal.md) used
zngtcp2 for guidance only. In that case use the ownership and verification
techniques below without importing or linking the reference.

## Apply the stages to the requested work

- **Plan** with [planning](../planning/SKILL.md). Preserve the goal's stage
  boundaries, exact declarations, examples and resolved decisions. Expand
  each stage into file and symbol changes, invariants, prerequisites,
  commands and observable pass criteria. Do the source surveys during
  planning. Link large inventories from the plan in the same archive phase.
  Specify the checks below for implementation without claiming they ran.
- **Implement** with [implementation](../implementation/SKILL.md). Resume at
  the first unverified stage. Leave a working module at every handoff.
  Complete each change through its callers, tests and documentation.
- **Review** a [plan](../verify-plan/SKILL.md) or
  [implementation](../verify-implementation/SKILL.md) against each stage.
  Identify missing coverage and evidence by stage. Keep proposed checks
  distinct from results.

## Before stage 1 and at every handoff

Explain which costs and ownership boundaries motivate the port separately
from any missing feature. Pin the upstream revision, local patches and
build inputs. Run the existing suites in the current configuration.
Establish a repeatable comparison with
the original library, independent fixtures or both. Trace a typical case,
a boundary case and a failure or retry through the adapter and library.
Record who allocates, copies, retains, mutates and releases each buffer,
who performs each I/O operation and what each completion means. Measure
copies and bytes, allocations, peak use and live state after drain. Mark
invisible costs as unmeasured. Resolve baseline failures before relying on
the comparison.

Treat **each numbered stage as a verification milestone**.

1. Review the diff against the applicable guides and run
   [change verification](../verify-implementation/SKILL.md#change-verification),
   including `scripts/zverify`. Identify remaining imported patterns by
   their scheduled stage. Repair new regressions where introduced.
2. [Build incrementally](../build-and-test/SKILL.md). Run the affected
   unit and integration suites, all previous passing cases and this stage's
   focused checks. Compare output, state transitions, failures and cleanup.
   Repeat cost measurements under the same workload when a path changes.
3. Record the revision or diff, build, peer, fixture, exact commands, case
   counts, observations and repairs in the phase index. Check test selection
   and TAP skips. A failed, skipped, empty or unavailable required check
   leaves the stage open. Repair and rerun before advancing. Preserve the
   last passing comparison so a later change cannot mask a regression.

## 1. Complete the required behavior on the existing path

Isolate requested feature work while the C implementation still provides
a comparison. Specify defaults, units, boundaries, errors and the first
operation that can fail. Trace all ways to reach it. For example, a write
that fails before buffer rollover rules out a later multi-buffer flush.
Keep external guarantees within the agreed contract. If no feature is
missing, use this stage to establish the behavioral tests.

**Verify** existing defaults and each new mode, just below, at and above
limits. Check observable output and side effects of rejection. For
protocols, distinguish local acceptance from remote delivery and inspect
framing as well as payloads.

## 2. Import the source, compile minimally as C++ and isolate the peer

Build a path map from the pinned production manifest and include graph.
Account for translation units, private headers, generated tables, probes,
platform variants and exclusions. Record original path, import path, final
name, purpose and local patches. Preserve licenses, notices, provenance
and the change record through later moves and packaging.

Bring the production subset into the module's `src` target. Carry forward
required fixes and their regression cases. Limit edits to compilation and
linkage under Z's C++ compiler and options. Keep algorithms, containers,
ownership and call boundaries recognizable for comparison.

Remove the external production dependency. Where a canonical build is
needed, select it independently through Z's build configuration. Keep
upstream tooling in `interop`, interoperability assertions in `itest` and
unit and Z-to-Z integration tests in `test`. Keep production patches and ported objects out of the canonical
build. Record any peer build adjustments.

**Verify** actual compiler commands, rebuild dependencies, link inputs,
runtime dependencies and installed files. Build and install production
without the peer or its tools. Prove the peer uses the independent library.
Run [interoperability checks](../protocol-validation/SKILL.md) in both
directions, or compare equivalent inputs and results for a local library.
Carry this independent check through stage 9.

## 3. Convert C idioms to natural C++

Inventory the patterns present in the entire import. Expand these examples
with real symbols and callers. Convert declarations, definitions and uses
together under [Z's C++ rules](../../docs/cpp.md).

| C pattern | C++ change |
| --- | --- |
| `typedef struct X { ... } Y;` | Define `struct Y { ... };` and update tag references and forward declarations to `struct Y;`. |
| `R Y_foo(Y *, ...)` and `Y_foo(y, arg)` | Move receiver operations to `struct Y { R foo(...); };` and call `y->foo(arg)`. Keep independent operations free. |
| `R Y_foo(const Y *, ...)` | Use `R foo(...) const;` and review other queries for missing `const`. |
| Function pointer typedefs, `void *` contexts and C linkage blocks | Use `using Fn = R (*)(Args...);` and typed contexts. Preserve calling conventions and linkage at real external boundaries. |
| Zeroed allocations, init/free pairs and cleanup labels | Give typed objects explicit initial states and deterministic destruction. Release exactly the resources acquired on partial startup. |
| First-member casts, tail arrays and unions | Express owner access, capacity, element lifetime and active alternatives explicitly. Check layout at binary boundaries. |
| State macros, C initializers, enum and constant macros | Use typed state, ordered initialization and anonymous enums inside the owning type or namespace. Preserve widths, masks, padding and numeric values. |
| Status returns, out-parameters and temporary arrays | Preserve empty, transient, partial and terminal results. Make ownership explicit and keep borrowed scratch within scope. |

**Verify** layouts, serialized bytes, algorithm results and initialization
failure paths against stage 2. Check for stale calls. Keep systematic
renaming and framework substitutions in their own stages.

## 4. Apply Z names

Apply [Z naming](../../docs/style.md#naming) across files, namespaces,
types, functions, members, macros, guards and build inputs. For example,
`struct foo_bar { void baz(); };` becomes `struct FooBar { void baz(); };`.
Update the path map. Preserve externally mandated names and values.

**Verify** case-insensitive path uniqueness, include resolution, compile
lists and required exports. Load any module factory. Repeat stage 3 checks.

## How to adopt each layer in stages 5–8

The examples below are starting points. **Survey the whole layer against
the whole remaining port in both directions**, separately for each layer.
Keep a source inventory (e.g. `source-survey.md`) and a replacement map
(e.g. `adoption.md`) keyed by original symbols so they survive renaming.

1. Index every facility from the layer's manifest, headers, implementations
   and tests. Check individual operations against the [framework guide](../../docs/framework.md)
   and [API comparison](../../docs/z_stl_boost_folly_bde_rust.md).
2. Inventory the port and adapter by file and symbol. Include fields,
   macros, inline code, platform branches and generic work embedded in
   algorithms. Cross-check generated symbol lists by reading actual paths.
3. Map each overlap to the exact Z operation. Record source symbols and
   callers, replacement, ownership and cost changes, retained semantics,
   deletions and a focused test. Check the real API before choosing it.
   Replace every matching part through a complete working path. Delete
   displaced definitions, storage, includes and build entries.
4. Resurvey the result at each handoff. Account for unused Z facilities
   and explain remaining library-specific work. Carry the remainder into
   the next survey. Unexamined facilities and outstanding applicable
   replacements keep the stage open even when behavior tests pass.

For example, the OpenPGM plan splits peer lookup from peer iteration.
Each membership gets its own decision and check.

| Original sites | Z replacement and deletion | Invariant and check |
| --- | --- | --- |
| `pgm_sock_t::peers_hashtable`, `on_upstream`, `on_downstream` | An Rx-owned `ZmLHash` keyed by the full transport session ID owns the peer. Delete separate `pgm_hashnode_t` allocations. | Expire and recreate a peer with the same key. Verify the cached lookup cannot return the expired peer. |
| `peers_list`, `pgm_peer_t::peers_link`, `pgm_check_peer_state` | Stack a shadow `ZmList` link on the peer and remove the old list operations. | Preserve traversal order. Expire a pending peer and check that all shadow links are removed before the hash releases it. |

## 5. Adopt Zu

Replace matching primitives, traits, assertions, byte-order operations,
views, comparison, hashing, parsing and formatting. Separate generic
operations from domain rules. For example, decoding a sequence number
with a Zu endian type leaves its wraparound ordering to the protocol.

**Verify** byte boundaries, odd offsets, split inputs, sentinel values,
wraparound and exact output wherever the replacements affect them.

## 6. Adopt Zm

Map each intrusive membership individually. Identify the node, key,
ordering, owning reference, shadow links, shard, insertion and unlink
sites, bound and retirement event. Compare `ZmHash`, `ZmLHash`, `ZmList`
and other candidates against access and concurrency requirements. Stack
intrusions for simultaneous memberships. Remove all shadow links and
cached pointers before releasing the owner or reusing a slot.

Evaluate `ZmPQueue` by its sequence and range semantics. Specify the key,
span, gap handling, advancement and retirement if selected. For example,
[QUIC recovery](../../arc/zquic/004_recovery_state/plan.md) proposed
tracking outstanding stream ranges. A repair window requiring arbitrary
lookup, missing slots and retention after delivery may instead need
bounded slots and separate intrusive lists. Schedule deadlines separately.

Replace private allocation, reference counting, callbacks, synchronization,
threading and timers as applicable. Assign heap IDs for `ZmHeap` and
`ZmVHeap` allocations and identify telemetry and tuning. Consider
`ZmLocal` for scoped objects and `ZmScratch` for runtime-sized arrays.
Keep asynchronous backing alive independently.

**Verify** lookup and order, churn, rollover, cancellation, scratch fallback
and deterministic retirement under load. Distinguish live objects after
drain from capacity retained for reuse.

## 7. Adopt Zt

Check named states and flags against `ZtEnumNS` and `ZtFlagsNS`, owned
arrays and strings against Zt storage, and slot and bit operations against
`ZtWindow`, `ZtBitWindow` and `ZtBitmap`. Keep heap identification and
borrowed-view lifetimes explicit. Preserve domain policy such as when to
evict, deliver or request repair as the underlying storage changes.

**Verify** numeric and text round trips, growth and release, gaps, ordering
and eviction decisions against stage 6.

## 8. Adopt Ze, Zf and Zi

Keep separate coverage records for all three layers. Translate errors and
events through Ze, preserving result distinctions. Use Zf configuration
and `ZfStruct` metadata where applicable. Copy or derive owned settings
before a borrowed configuration expires. Keep computation-only libraries
free of unrelated I/O dependencies.

For I/O, follow [Z's ownership rules](../../docs/io.md). Migrate one
complete path at a time, including retry and recovery.

- Choose `ZiRx` and `ZiTx` where their framing and queues fit, or direct
  `ZiMultiplex` callbacks where the module already owns those decisions.
  Trace actual operations through the workload's selected provider. Watching
  a private socket for readiness leaves the library in control of I/O.
- If a required capability is missing, map affected providers, define the
  common contract and unsupported behavior, and isolate shared framework
  work as a verified prerequisite of the affected cutover. Avoid silent
  fallback to a private path.
- Register allocators on the workload multiplexer before use. Keep the
  registrations and accessors on the owning hub. Trace each
  `ZiIOBuf` and range through construction, handoff, partial progress,
  retry, retention and final release. Budget headroom and tailroom.
  Separate provider retirement, logical completion and consumer release.
  If a retry changes bytes still in use, protect the original backing and
  account for any separate storage.
- Assign mutable state to its Rx or Tx shard. Post operations to the
  owner and transfer references. Seal admission, cancel absolute-deadline
  timers on their owners, drain callbacks and resolve pending operations
  before releasing state. Cover partial startup and retained buffers that
  outlive the module.

**Verify** settings, diagnostics, provider identity, backing identity,
backpressure, completion counts and close with work outstanding. Move
fault injection to the new boundary. Repeat the baseline measurements,
explain each residual copy and identify the owner, release event, counters
and tuning for remaining allocations. See the
[Zquic copy and heap review](../../arc/zquic/001_http3_integration/quic_review.md).

## 9. Fold the imported API into the Z module

Move the last callers to the native Z interface. Delete the redundant
application API, wrappers, dispatch, headers, exports, build targets and
install rules. Propagate breaking changes without legacy shims unless
compatibility was requested. Preserve the required external contract,
independent comparison, attribution and source history.

**Verify** the staged installation with a downstream consumer using only
installed headers and libraries. Inspect exports, dependencies, notices
and installed assets. Rebuild affected dependents, run the accumulated
suites and perform the final memory and invalid-access checks through
failure, retry and teardown. Report the cost comparison, retained
domain-specific code and any unverified requirements.
