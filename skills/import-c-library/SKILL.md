---
name: import-c-library
description: Plan, implement or review a staged C library port when importing upstream source into a native Z C++ module and vertically integrating it with Z facilities.
---

# Import a C library into Z

Use the nine stages below for a source port. Keep the library's distinctive
algorithms and the behavior required by the Z contract. Transfer control
of storage, scheduling, configuration and I/O to Z. Aim for zero payload
copies where lifetimes permit, minimal allocation and measurable, tunable
residual costs.

**Decide what to delete before deciding how to port it.** For each
operation ask what would break in the supported Z module if it vanished.
Delete unnecessary work outright. Simplify what remains, use Z for common
work and port only the distinctive logic. A C++ spelling, a Z name or a
call into a Z facility can still leave the entire C abstraction in place.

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
  Distinguish required behavior from upstream conveniences, optional modes
  and temporary concessions in the original adapter. Resolve changes to
  supported behavior explicitly. Specify checks without claiming they ran.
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
Establish a repeatable comparison with the original library, independent
fixtures or both. Trace a typical case, a boundary case and a failure or
retry through the adapter and library.
Record who allocates, copies, retains, mutates and releases each buffer,
who performs each I/O operation and what each completion means. Measure
copies and bytes, allocations, peak use and live state after drain. Mark
invisible costs as unmeasured. Resolve baseline failures before relying on
the comparison.

### Look for deletions independently of framework adoption

Walk inward from required entry points, callbacks and supported build
variants. Compare that reachability with the upstream manifest. A caller
elsewhere in the import is insufficient justification. Trace chains back
to the requirement they serve. Check indirect dispatch, registration,
exports and conditional builds before declaring code dead.

- Drop unused modes, obsolete compiler and OS workarounds, compatibility
  typedefs, feature probes, fallback implementations and standalone
  library services that the host already supplies or never needs.
- Challenge live code too. Follow values through adapters. Remove
  round trips, mirror structures, one-element collections for a single
  value, redundant flags, no-op lifecycle pairs, forwarding functions
  and macros that only emulate language features. Pass the final type
  directly. For example, keep the address selected during setup instead
  of converting it to an index and looking it up again.
- After each change follow dependencies in both directions. Remove the
  callers' setup and teardown, then prune newly unused helpers, fields,
  files, switches and build dependencies. Repeat until no further code
  loses its purpose. A deletion needs no replacement API.

### Track what must disappear

Use the path map and source survey as a working record from planning
through stage 9. For each imported responsibility, record its original
and current files and symbols, callers, intended owner, stage due and how
to prove the old implementation is gone. Split mixed files and types by
operation. Include dead code and infrastructure even where Z has no
direct equivalent.

At each handoff, reconcile the record **from the current tree back to the
plan**. Inspect the entire maintained port, adapter, build inputs and tests,
including new wrappers, inline code and disabled branches. Classify each
entry using the following criteria.

- **Removed or replaced** — identify the surviving call path if any. Check
  for the old mechanism under new names, dead definitions, backing state,
  configuration, build rules and tests that still require it.
- **Temporary** — name the remaining caller, blocking dependency, removal
  stage and check. Revisit when the dependency moves or the last caller
  disappears, whichever comes first.
- **Retained** — identify the required behavior, actual caller, why Z
  cannot supply it directly, residual cost and focused test.

For example, a test counting balanced frees on a private packet heap
proves that heap still exists. When Zi takes over, verify the old heap
and its allocation sites are gone and observe the registered pool during
both normal delivery and recovery.

The repairs below are acceptance criteria wherever the pattern occurs.
Search for and repair every equivalent site across maintained headers,
sources, tests and peer drivers. Leave canonical upstream code untouched.
An unexplained survivor, overdue conversion or missing check keeps its
stage open. A clean scanner report and matching output alone cannot
establish these facts.

### Verify each numbered stage

1. Review the diff against the applicable guides and run
   [change verification](../verify-implementation/SKILL.md#change-verification),
   including `scripts/zverify`. Check coverage and inspect skipped or
   partially parsed code directly. For a missing mechanical check within
   verifier scope, add the rule and regression cases including legitimate
   lookalikes. For example, verify `gnu_alignment` catches `__aligned__`
   and `__alignof__`. Repair new regressions where introduced.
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
name or planned deletion, purpose and local patches. Trace each generated
setting to a consumer on a supported target. Replace config templates
that only convey feature switches with private target definitions.
Delete guarded includes, stale platform branches, probes and definitions
as their last users go. Check the generated build graph. Preserve licenses,
notices, provenance and the change record through later moves and packaging.

Exclude clearly unrelated source before copying. Mark scaffolding needed
for the minimal comparison build with its removal stage. Bring the
production subset into the module's `src` target. Carry forward
required fixes and their regression cases. Limit edits to compilation and
linkage under Z's C++ compiler and options. Keep algorithms, containers,
ownership and call boundaries recognizable for comparison.

Remove the external production dependency. Where a canonical build is
needed, select it independently through Z's build configuration. Keep
upstream tooling in `interop`, interoperability assertions in `itest` and
unit and Z-to-Z integration tests in `test`. Keep production patches and
ported objects out of the canonical build. Record any peer build adjustments.

**Verify** actual compiler commands, rebuild dependencies, link inputs,
runtime dependencies and installed files. Build and install production
without the peer or its tools. Prove the peer uses the independent library.
Run [interoperability checks](../protocol-validation/SKILL.md) in both
directions, or compare equivalent inputs and results for a local library.
Carry this independent check through stage 9.

## 3. Convert C idioms to natural C++

With the stage 2 comparison available, delete unnecessary C machinery
before translating or renaming it. Inventory patterns across the surviving
import. Expand these examples with real symbols and callers. Convert
declarations, definitions and uses together under
[Z's C++ rules](../../docs/cpp.md).

| C pattern | C++ change |
| --- | --- |
| `typedef struct X { ... } Y;` | Define one type `Y`. Choose `class` or `struct` below and update all tag references and forward declarations. |
| `R Y_foo(Y *, ...)` and `Y_foo(y, arg)` | Move receiver operations to `Y::foo` and call `y->foo(arg)`. Keep independent operations free. |
| `R Y_foo(const Y *, ...)` | Use `R foo(...) const;` and review other queries for missing `const`. |
| Function pointer typedefs, `void *` contexts and C linkage blocks | Use `using Fn = R (*)(Args...);` and typed contexts. Preserve calling conventions and linkage at real external boundaries. |
| Zeroed allocations, init/free pairs and cleanup labels | Give typed objects explicit initial states and deterministic destruction. Release exactly the resources acquired on partial startup. |
| First-member casts, tail arrays and unions | Express owner access, capacity, element lifetime and active alternatives explicitly. Check layout at binary boundaries. |
| State macros, C initializers, enum and constant macros | Use typed state, ordered initialization and anonymous enums inside the owning type or namespace. Preserve widths, masks, padding and numeric values. |
| Status returns, out-parameters and temporary arrays | Preserve empty, transient, partial and terminal results. Make ownership explicit and keep borrowed scratch within scope. |

### Decide class or struct for every type

Inventory every `struct`, including nested types and new types introduced
during adoption. Record external reads and writes by caller, including
templates, generated accessors and tests. Apply [Z's class and struct
rules](../../docs/style.md#class-and-struct-shape).

Decide by purpose. Use current field access to find callers to migrate.

- **If the type is primarily data, keep it a `struct`.** Put public,
  unprefixed fields before methods. A wire header with methods that
  decode its fields is still a data record.
- **If member functions are intended to encapsulate state, convert the
  type to a `class`.** Migrate all dependents to member functions to
  query and manipulate that state. Prefix data members with `m_` and put
  them in a trailing `private:` block. Make internal methods private.
  Split genuinely shared data into a separate record if necessary.

Move whole operations onto the owner. For example, a connection takes
settings and allocators in `init()`, installs output in `start()` and
exposes membership and limits through const queries. Delete field-by-field
setup in the adapter. Avoid a getter and setter per field.

Compile with private fields to catch missed callers. Test via operations
or, exceptionally, a private test accessor. Friends cannot reach into
`m_` fields directly.

Record the converted classes and justify each remaining data struct.
Recheck the list whenever callers move and at stage 9.

### Remove C operations and compiler workarounds

- Review every `create_*`, init macro and teardown pair. Use `{}`,
  constructors or value factories for value creation, including static
  registration. Configure nonmovable state in place. Keep fallible setup
  and asynchronous start explicit. Remove empty cleanup functions.
- Give value types natural operators, including `operator ==` for equality,
  and Z stream output. Migrate **callers** to the operators. Delete
  comparison wrappers. Use `!x` for equivalent `0 == x` tests and typed
  assignment for assignable values in place of byte copies. Verify full identity,
  embedded zeros, sentinels and binary layout.
- Eliminate C-style casts and redundant conversions. Use implicit
  conversions, intentional `T(value)` conversions or justified explicit
  casts at layout boundaries. Replace width-dependent `UL`/`ULL` assumptions
  and constant macros with typed expressions such as `uint32_t(1) << n`,
  anonymous enums or `constexpr` per Z rules. Name domain arithmetic types,
  preserve actual precision and test rounding. Delete unused width variants.
- Replace GNU alignment syntax with `alignas` and `alignof`. Remove legacy
  compiler gates. Replace attributes with Zu facilities where available.
  Remove `__restrict__` and `__may_alias__` unless a demonstrated need and
  all access paths justify them. Use byte views for object representations.
  Delete unmeasured prefetch hints and private CPU probes duplicated by
  compiler facilities. Preserve required runtime dispatch and fallback.

**Verify** layouts, serialized bytes, algorithm results and initialization
failure paths against stage 2. Check for stale calls. Compile optional
paths explicitly (e.g. SIMD and tracing), check casts with compiler
diagnostics (e.g. Clang `-Wold-style-cast`) and compare optimized
strict-aliasing variants with scalar results over varying lengths and
alignments. Leave renaming and framework adoption to their own stages.

## 4. Apply Z names and source layout

Apply [Z naming](../../docs/style.md#naming) across files, namespaces,
types, functions, members, macros, guards and build inputs.
Name things for their current role. Revisit names after ownership moves.
Use Z vocabulary such as `Rx`, `Tx` and `Cxn` for a receiver, transmitter
and connection. Distinguish protocol state from the provider socket and
datagram adapter. Remove inherited prefixes and trailing underscores on
headers that have no distinct implementation role. Update the path map.
Preserve externally mandated names and values.

Apply [Z layout](../../docs/style.md#code-style) throughout, including
macros, editor settings and tests. Use two-column indentation with hard
tabs. Convert standalone and trailing block comments to `//`, preserving
license text and `#endif /* ... */` labels. Delete EOF markers and correct
stale comments. Remove aggregate include headers, umbrella-only guards
and redundant forward declarations. Include direct Z dependencies via
`<zof/...>`, separating layers by blank lines before all declarations.
Move orphan declarations to their owners and delete empty headers.

Put nested types and constants first in their sections. Group methods
by operation and fields by responsibility. Order fields by decreasing
size within each group, then logically among equal sizes. Keep locks
with guarded data. Preserve required layout and initialization order.
Measure sizes and padding with the target build.

Resolve inherited TODOs on supported paths. Check sibling encoders and
decoders for the same defect. For variable records, derive each field's
extent independently, share the format logic, finish bounded parsing
before mutating state and handle every requested item. Test mixed widths,
truncation, maximum lists, option limits and complete responses.

**Verify** case-insensitive path uniqueness, include resolution, compile
lists and required exports. Compile each self-contained header as the
first include without a precompiled umbrella. Load any module factory.
Repeat stage 3 checks.

## How to adopt each layer in stages 5–8

The examples below are starting points. **Survey the whole layer against
the whole remaining port in both directions**, separately for each layer.
Keep a source inventory (e.g. `source-survey.md`) and a replacement map
(e.g. `adoption.md`) keyed by original symbols so they survive renaming.

1. Index every facility from the layer's manifest, headers, implementations
   and tests. Check individual operations against the [framework guide](../../docs/framework.md)
   and [API comparison](../../docs/z_stl_boost_folly_bde_rust.md).
   Check how sibling modules solve the same problem. Look for a simpler
   composition or a missing shared facility before retaining a private one.
2. Inventory the port and adapter by file and symbol. Include fields,
   macros, inline code, platform branches and generic work embedded in
   algorithms. Cross-check generated symbol lists by reading actual paths.
3. Map each overlap to the exact Z operation. Record source symbols and
   callers, replacement, ownership and cost changes, retained semantics,
   deletions and a focused test. Check the real API before choosing it.
   Replace every matching part through a complete working path. Delete
   displaced definitions, storage, includes and build entries.
4. Resurvey at each handoff. Repeat the deletion pass even where the
   layer has no matching API. Account for unused facilities and carry
   retained work into the next survey. Unexamined facilities and
   outstanding applicable replacements keep the stage open.

For example, the [OpenPGM implementation](../../arc/zmq/004_zmq_pgm/index.md#stage-6--zm-ownership-queues-and-runtime)
needed stable peer addresses for shadow links. The planned `ZmLHash`
can move nodes. Check the proposed substitution against every membership.

| Original sites | Z replacement and deletion | Invariant and check |
| --- | --- | --- |
| `pgm_sock_t::peers_hashtable`, `on_upstream`, `on_downstream` | An Rx-owned `ZmHash` keyed by the full transport session ID owns the peer. Delete separate `pgm_hashnode_t` allocations. | Expire and recreate a peer with the same key. Verify the cached lookup cannot return the expired peer. |
| `peers_list`, `pgm_peer_t::peers_link`, `pgm_check_peer_state` | Stack a shadow `ZmList` link on the peer and remove the old list operations. | Preserve traversal order. Expire a pending peer and check that all shadow links are removed before the hash releases it. |

## 5. Adopt Zu

Replace matching primitives, traits, assertions, byte-order operations,
views, comparison, hashing, parsing and formatting. Separate generic
operations from domain rules. For example, decoding a sequence number
with a Zu endian type leaves its wraparound ordering to the protocol.

Carry known lengths through to the operation. Convert internal pointer
and length APIs to `ZuCSpan`, `ZuBSpan` or mutable `ZuSpan<T>`. Check
`strlen`, redundant span conversions and `cspan().data()` at callers.
Pass interoperable values and slices directly. Change the callee to
accept a span instead of rebuilding it or recomputing lengths. Unpack
only where raw access is necessary. Replace `static_assert` with
`ZuAssert`. Use Zu endian fields and verify packed sizes. Remove redundant
sequence utilities while preserving protocol wrap and half-range behavior.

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
`ZmVHeap` allocations and identify telemetry and tuning. Use
`ZmLocal` for large scoped objects and `ZmScratch` for runtime-sized
scratch arrays, including formatting and algorithm workspaces.
Keep asynchronous backing alive independently. Trace allocation and
release pairs through setup, diagnostics, scratch and failure paths too.
Delete the entire displaced allocator family, including unused variants,
debug switches and initialization hooks. Respect external release APIs.

Eliminate separate allocations and pointer-only cache lines for state
that can live inside its sole owner. Make fixed schedules and tables
shared constants. Replace per-instance generators with worker-local
`ZmRand` for jitter unless independent state is required. Verify ranges.
Replace complex template aliases, including containers, callbacks and
heap-tagged strings, with the component's `...Derive` or `ZuDerive`
as specified in [type mechanics](../../docs/framework.md#type-mechanics).

**Verify** lookup and order, churn, rollover, cancellation, scratch fallback
and deterministic retirement under load. Distinguish live objects after
drain from capacity retained for reuse.

## 7. Adopt Zt

Use `ZtEnumNS` and `ZtFlagsNS` for named states, errors and flags that
require external names or runtime lookup, including diagnostic domains.
Remove redundant prefixes and lookup tables. Distinguish borrowed views
from owned storage even behind `const char *`. Use heap-identified
`ZtString` for owned terminated text and `ZtArray` for counted storage.
Check slot and bit operations against `ZtWindow`, `ZtBitWindow` and
`ZtBitmap`. Preserve domain policy such as when to evict, deliver or
request repair as the underlying storage changes.

**Verify** numeric and text round trips, growth and release, gaps, ordering
and eviction decisions against stage 6.

## 8. Adopt Ze, Zf and Zi

Keep separate coverage records for all three layers. Translate errors and
events through Ze, preserving result distinctions. Use Zf configuration
and `ZfStruct` metadata where applicable. Copy or derive owned settings
before a borrowed configuration expires. Keep computation-only libraries
free of unrelated I/O dependencies. Remove duplicate settings, inherited
environment knobs, unused localization, private message handlers and
error translation shims. Fold worker reservation and release into the
host protocol lifecycle. Delete the standalone engine.

Follow [errors and events](../../docs/framework.md#errors-and-events)
through the callers. Replace allocated `Error **` results on higher-level
steady-state paths with `ZuUnion<T, ZeException>` (`void` for no value).
Return named results such as `InitResult` by value. Handle previously
discarded failures at the owning boundary and delete error allocation
and cleanup helpers. Replace printf-style logging at the call site
with `ZiLOG`, explicit captures and `<<`. Capture values that survive
deferred formatting. A copied span still borrows storage.

For ports that perform I/O, apply the [Zi adoption checks](references/zi.md)
during planning, implementation and review. Verify the selected provider
owns I/O, registered buffers replace private packet storage, and each
shard owns its state through shutdown. All applicable checks must pass
before stage 8 closes. Repeat them after the stage 9 API changes.

**Verify** settings, diagnostics (including deferred output after the
caller releases its inputs), provider identity, backing identity,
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

Repeat the source review after the last cutover. Recheck stages 3–8
against the surviving private implementation, including code written
during adoption. Fold duplicate engines and lifecycle hooks into their Z
owners. Follow each remaining file, type and service to a required use.
Reconcile the final manifest and provenance with the survey. No temporary
entries may remain. Record evidence for deletions alongside the reasons
for keeping domain code and unavoidable platform boundaries.

**Verify** the staged installation with a downstream consumer using only
installed headers and libraries. Inspect exports, dependencies, notices
and installed assets. Rebuild affected dependents, run the accumulated
suites and perform the final memory and invalid-access checks through
failure, retry and teardown. Report the cost comparison, retained
domain-specific code and any unverified requirements.
