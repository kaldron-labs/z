# Implementation readiness review of Zutcp ownership changes

## Latest implementation-readiness review

All four findings in this review and all seven findings in the previous review are resolved in the plan.

1. **Resolved — pool collection follows the allocation skeleton.** `mx->plugin(utcp)` registers the plugin. Subsequent `mx->allocator(...)` calls establish the common `rxPool` and populate `txPools`. Explicit allocation or first start then drives `mx → Zutcp → XDP` allocation with those pools. The Zi fixture uses this same sequence. [Allocation skeleton](../zutcp_skeleton.md).
2. **Resolved — pool type is Zi metadata.** Zutcp passes the role to `bufPool(type, ...)`, which forwards it unchanged through the concrete constructor to initialize the immutable `Zi::IOBufPool_::type` member. XDP uses the explicit Rx pool, Tx pool list, and geometry for UMEM layout. Both Tx roles use the same allocation path. [UMEM layout](../../../../zpkt/xdp/ZpktUMem.cc).
3. **Resolved — Zfix unit testing.** Phase 5 runs `make -C zfix/test test` after Phases 2 and 3 and can overlap Phase 4. The phase gate covers the module’s unit suite. [Unit suite](../../../../zfix/test/CMakeLists.txt), [repository test layout](../../../../docs/build.md#module-layout).
4. **Resolved — XDP initialization and Zi teardown.** XDP init returns void-or-error. After success callers read link metadata, including MTU, from the instance. Zi keeps pool and allocator storage alive through the existing final hook. [Existing hook](../../../../zi/src/ZiMultiplex.hh#L781), [destructor](../../../../zi/src/ZiMultiplex.cc#L2887).

This review checked the plan against the current worktree and build inputs. It did not run builds or tests.

## Previous implementation-readiness review

The persistent UMEM owner is settled. Successful XDP allocation installs `m_umemFD`, stop drains I/O, restart can reopen queue sockets against the existing registration, and final closes the owner. All seven findings are resolved in the implementation plan.

1. **Resolved — receive allocation and rearming (plan lines 5, 51, 115).** Protocols allocate receive objects and rearm reads through the typed allocator supplied to the receive operation. In plugin mode that call creates a typed stub without consuming a backing slot. The plugin attaches the received storage to that stub on delivery for every specialization. In kernel mode the same call returns a typed buffer with built-in storage. Preserve the existing protocol callbacks and owner handling. [Allocator selection](../../../../zi/src/ZiMultiplex.hh#L1041), [plugin Rx stub](../../../../zi/src/ZiIOBuf.hh#L598), [packet attachment](../../../../zutcp/src/ZutcpPQueue.hh#L75).
2. **Resolved — Rx allocator multiplicity (plan lines 53–55, 69).** Zi records the common ingress pool during Rx allocator acquisition. Protocols can request multiple typed Rx stub allocators on the same multiplexer and select one per receive operation. These requests leave the ingress pool geometry intact. The acceptance gate checks allocator selection and return of attached backing to the common pool.
3. **Resolved — allocator cutoff on failure (line 57).** Entry to the first explicit or implicit `alloc()` permanently closes allocator registration. If backing allocation fails, later `allocator()` calls return `nullptr` and `m_allocated` stays false. A later `alloc()` or `start()` retries the same pool set. The Zi gate covers both failure paths.
4. **Resolved — UMEM lifetime (plan lines 73, 79, 81).** Zpkt::Instance opens the registration socket and registers UMEM in `alloc()`, retains it across I/O stop and restart, and releases the registration by closing the FD in `final()`. FILL posting follows Rx start and stop. Ring storage retained with the registration is released in `final()`. The idle-stop test checks quiescence and frame accounting across restart.
5. **Resolved in the plan — pool lookup and Rx frame returns.** Phase 1 removes `provider()` and exposes the owning pool through `allocator->pool`. Phase 4 uses that pool directly for Tx and preserves the Rx owner wakeup when an ingress frame returns off-thread during active I/O. The integration check exercises that return while the Rx owner is idle. [Implementation](../zutcp_repair3.md#implementation-order), [repair-specific checks](../zutcp_repair3.md#repair-specific-checks).
6. **Resolved in the plan — documentation follows the implementation.** Update the Zi README before the Zi freeze. With XDP and Zutcp integration, align their READMEs, [XDP interface](../../../../zpkt/INTERFACE.md), and [allocation skeleton](../zutcp_skeleton.md) with the implemented signatures, ownership transfers, and lifecycle.

7. **Resolved in the plan — propagate allocator changes to all dependents.** Update downstream factories, role checks, and fixtures in their implementation phases. Use `App` for storage owned by a protocol implementation or application and used outside network I/O. The [ZiRx framing contract](../../../../zi/src/ZiRx.hh#L74) already requires an `App` allocator for frame copies. Apply that rule to private parser copies in downstream consumers. Retaining an existing receive buffer preserves its allocator. [REST copy path](../../../../zrest/src/ZrestInput.hh#L103), [JSON-RPC helper](../../../../zjrpc/src/ZjrpcIO.hh#L43).

This is a document and source review. Partial UDP test coverage remains accepted.

## Historical reviews

The dispositions below apply to earlier drafts.

## Final disposition

Review closed at the author’s request. The original blocker is resolved. All five round-two findings are resolved in the plan. Before first start, repeat registration of the same nonnull plugin object is a silent no-op. Passing null or attempting to switch plugins is a fatal application programming error.

The implementation plan incorporates the confirmed single change set and five-phase Clang release verification sequence. The final checks specify the expected finalization count for teardown before first start and the payload, exit status and timeout criteria for the pair fixture. The historical findings below retain the line numbers of their reviewed drafts. Build, test and benchmark results belong to implementation verification.

## Decisions after round 2

XDP initialization now opens device resources synchronously and returns `ZuUnion<void, ZeException>`. Successful initialization supplies MTU and queue geometry before TCP takes ownership. This resolves the timing of geometry discovery in R2-1. An allocator can allocate buffers as soon as the multiplexer returns it, including before first start. R2-1’s pre-start allocation question is settled. Acquisition allocates the pool and backing and completes device registration before returning. TCP initialization and plugin registration remain configuration and ownership transfers. The round below reviewed the preceding draft.

R2-2 is resolved. The application configures the sender thread before constructing the multiplexer, then supplies that stopped multiplexer directly to both XDP and TCP initialization. Each instance has a non-owning mx backpointer from initialization through finalization. TCP takes ownership of XDP at TCP initialization, and mx takes ownership of TCP at registration. Pointer identity is a fatal application precondition at both transfers.

R2-3 is resolved in the plan. TCP owns the intrusive Tx pool list. XDP retains per-run pool references, drains device access and callbacks, and releases its service references before stop or failed-start completion. Allocator-owned backing remains registered and outstanding buffers remain valid across failed start, stop, and restart. Allocator teardown releases the registration.

R2-4 is resolved. During stopped setup, identical init calls succeed silently. Conflicting parameters produce an error while preserving the first configuration and ownership. An inconsistent mx pointer remains fatal. TCP consumes no additional XDP reference on a repeated call. For plugin registration before first start, identity with the installed plugin gives a silent no-op. Null and a different plugin are fatal.

R2-5 is resolved. Implement the entire repair in one coordinated source change set, then rebuild and test the affected targets, clean up migration leftovers, fix failures, and rerun verification. Intermediate build checkpoints are outside the agreed workflow.

## Historical round 2 — configuration-only initialization

**Verdict.** The previous allocator-registration rollback blocker is closed. Initialization and registration transfer configuration and ownership. OS and device failures are reported through start completion. A later start uses the same installed objects. All three fresh-context reviewers completed the review of lines 18–43. They identified no blocker and five major items to resolve before implementation.

| ID | Plan lines | Decision needed |
| --- | --- | --- |
| R2-1 | 24, 26, 41 | Define the pre-start allocator contract. Callers already receive handles at registration, and the documented XDP pool factory accepts size, count and alignment. Identify which geometry callers can query before start and when allocation is supported. Follow the same handle through failed start and successful restart. Registration returns a stable handle. Successful start guarantees its backing is ready. [Zutcp buffers](../../../../zutcp/README.md#buffers-and-ownership) |
| R2-2 | 20, 26 | Assign responsibility for applying XDP sender-thread settings to the scheduler slot before scheduler startup, for standalone and TCP use. Supplying the scheduler during plugin start is too late for that step. [XDP interface](../../../../zpkt/INTERFACE.md#af_xdp) |
| R2-3 | 20, 26 | Specify the runtime-binding signature and who retains pool references, intrusive list membership and callbacks. Define cleanup at failed start and stop, and show how standalone callers use the existing synchronous and asynchronous starts. |
| R2-4 | 22, 24, 39–40 | Specify preconditions for repeating TCP init with a second XDP instance, installing a second plugin into an occupied multiplexer before first start, or passing null. Keep these rules consistent with permanent ownership and configuration-only setup. |
| R2-5 | 20–30, 38 | Identify the affected files and group each incompatible API change with the callers needed for a buildable checkpoint. The current sequence removes the TCP constructor in step 2 and migrates consumers in step 5. |

Editorial findings cover the repeated teardown-before-start check at lines 39–40 and the meaning of clean shutdown at line 42. Verify both example processes exit successfully within the fixture timeout.

Implementation readiness reported R2-2 through R2-5 and the two allocator deadlines in R2-1. Codebase details reported R2-1 and R2-3 through R2-5. Style reported the allocator deadline ambiguity and the editorial findings. The reviewers used the plan and three linked READMEs. The allocator contract is the primary implementation question because changing when geometry becomes available can affect existing callers. Source behavior and runtime tests were outside this review.

## Historical round 1

The following findings describe the previous draft. Round 2 above supersedes its verdict.

**Verdict: revise the attachment step before implementation.** It promises that callers can retry a failed attachment with the same reference, but does not explain how a failed attachment leaves the multiplexer’s permanent allocator registry untouched.

Three fresh-context reviewers completed one round on plan lines 18–43. The implementation-readiness and codebase-details reviewers applied the implementation-readiness standard. The style reviewer applied its persona. Project evidence was limited to the plan and the linked Zi, Zutcp and Zpkt READMEs. Internal factory counts, declarations, and file inventories were not independently verified. Findings below are deduplicated. Suggested resolutions have not been applied.

## Blocker

**B1 · Line 24 · Implementation readiness. Make attachment safe to retry.** Zi documents synchronous, permanent allocator registration with no unbind. Identify which allocators attachment constructs privately and which, if any, it publishes to the multiplexer. Finish all fallible preparation before publication. If attachment requires fallible permanent insertions, specify an atomic registration mechanism. Test a failure after preparation with a derived plugin reference. The caller should still own it, the multiplexer should expose neither plugin nor residual registrations, and retry should succeed. [Zi allocator contract](../../../../zi/README.md#buffers-and-streams)

## Major findings

| ID | Plan lines | Reviewers | Required clarification |
| --- | --- | --- | --- |
| M1 | 20, 26 | Readiness, codebase | The XDP sender thread must be configured before scheduler startup. Runtime binding occurs during plugin start. Name who applies the thread settings to the selected slot and when, for both standalone XDP and TCP. Verify a nondefault thread setting. [XDP interface](../../../../zpkt/INTERFACE.md#af_xdp) |
| M2 | 20–26 | Readiness, codebase | Specify the public declarations for configured interface identity, runtime bind and release, plugin attachment and finalization, including result types. Show how registration accepts a derived reference without consuming it via implicit conversion before fallible work completes. |
| M3 | 20, 26 | Readiness, codebase | Define ownership of the intrusive Tx pool list, individual pool references, scheduler pointer and callbacks through failed bind, failed start, stop, and restart. Test that retries use the current provider set once and callbacks cannot reach an old owner after release. [XDP pool lifetime](../../../../zpkt/INTERFACE.md#shared-allocation) |
| M4 | 22, 32, 39 | Readiness, codebase | Distinguish never-started XDP from XDP that returned to Stopped. Specify transfer eligibility after failed start or standalone runtime binding, and what a repeated TCP initialization does to the installed and incoming references. Cover those cases in verification. |
| M5 | 24, 39–40 | All three | Permanent binding covers one plugin offered to two multiplexers. Also specify the outcome for a second plugin offered to an occupied multiplexer before first start, repeat registration, and a null registration. Distinguish application precondition violations from recoverable errors, and test each according to that distinction. |
| M6 | 18–38 | Readiness, codebase | Identify affected public headers, implementations, fixtures, tools, downstream callers and build inputs per phase. Group each breaking API change with the consumers needed for a buildable checkpoint. This allows each ownership change to be tested before the next. |

## Editorial findings

| ID | Plan lines | Style reviewer’s finding |
| --- | --- | --- |
| N1 | 20 | State that device initialization must work before runtime resources are supplied. Their availability depends on the caller. |
| N2 | 24 | Distinguish the pointer cleared at teardown from the permanent rule against rebinding. |
| N3 | 28 | Name the three example operations explicitly as XDP init, TCP init, and plugin registration. |
| N4 | 39–40 | Consolidate the teardown-before-start case and specify the observable hook sequence, with one final call and zero start or stop calls. |
