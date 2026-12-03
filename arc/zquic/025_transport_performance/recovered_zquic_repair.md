# zquic recovery repair plan

Status: proposed; implementation changes have not been made.

Repair the three validated defects in [zquic_findings.md](zquic_findings.md):
the congestion recovery boundary, ACK growth eligibility, and the falling-RTT
loss threshold. Preserve the existing ownership, batching, accounting, and
retransmission machinery. This plan concerns QUIC recovery, independently of
any proposed reuse for TCP.

## Evidence and validation limits

Source tracing and an isolated executable using the unchanged recovery header
reproduced these results:

| Case | Current result | Required result for the test |
| --- | --- | --- |
| Two separately reported losses, both sent before recovery began | `cwnd` goes from 12000 to 6000 to 3000 | Second loss leaves `cwnd` at 6000 |
| ACK of a 1200-byte packet sent before the recovery boundary | `cwnd` grows from 6000 to 6240 | Retire bytes in flight; leave `cwnd` at 6000 |
| RTT samples of 100 ms then 10 ms, without ACK delay | Loss threshold is 11.25 ms | Threshold is 99.84375 ms |
| A 20 ms-old packet with a later packet acknowledged | Packet is declared lost | Retain it under the corrected threshold |
| One packet-threshold loss scan split into two batches | Two window reductions | One reduction for those pre-recovery packets |

The five test cases failed their intended assertions; their setup and
accounting controls passed. These were algorithm-level reproductions, not a
successful full runtime test run. Temporary files under `/tmp` are investigation
artifacts, not permanent regression coverage.

Normal compilation was blocked by current `zi`/`zquic` API mismatches involving
`Zi::RxRange`, `ZiMxBackend`, and `ZiTxContext::flags`. A later attempt to add a
same-ACK ordering reproduction encountered additional incompatibilities in
`ZquicPQueue.hh` involving `override`, `storageMemory_()`, and buffer `memory()`.
Recheck these blockers against the working tree before implementation; do not
silently include the ongoing I/O migration in this repair.

## Existing mechanisms to retain

The implementation was reexamined before proposing changes. In
[ZquicRecovery.hh](zquic/src/ZquicRecovery.hh) and
[ZquicLink.hh](zquic/src/ZquicLink.hh), the following already exist:

| Mechanism | Existing behavior | Repair implication |
| --- | --- | --- |
| `PktAckBatch` and `PktLossBatch` | Preserve scan progress across bounded continuations | Extend existing work state only where needed; keep the scan budget |
| `PktTxUpdate::lost()` | Aggregates ordinary losses and retains their latest send time | Keep this timestamp as the congestion-event eligibility input |
| `PktTxUpdate::ackd()` | Excludes previously lost packets from fresh ACK-byte totals while retaining frame completion work | Preserve late-ACK handling and avoid double retirement |
| PMTUD accounting | Separates probe ACK/loss bytes and suppresses their ordinary window response | Keep this separation |
| `TxAckWork::ceDelta` | Is carried across batches and consumed after a successful ECN congestion response | Do not add a duplicate per-ACK ECN suppression mechanism |
| `TxAckWork::gen` | Rejects ACK work from an earlier runtime reset | Preserve it; it is not a congestion-epoch identifier |
| `congestionOpened` | Requests a send flush after ACK processing completes | It does not defer or filter congestion-window growth |
| `NewReno::release()` | Retires bytes without changing the window | Reuse this operation when separating retirement from growth |

`PktAckBatch::latestSentTime` supports RTT sampling. It cannot classify the
bytes in a mixed old/new ACK batch. Likewise, `ecnAckdSentTime` covers ECN-marked
packets and is not a substitute for ordinary ACK eligibility.

The current `inRecovery()` merely tests whether a boundary has ever been set.
It is not used to gate ACK growth. Do not add an unconditional return based on
that boolean: it would also suppress eligible ACKs of later transmissions.

## 1. Establish permanent failing regressions

Port the isolated cases into `ZquicRecoveryTest.cc` and
`ZquicCongestionTest.cc`, using `ZuTestUtil` and explicit synthetic timestamps.
Keep setup within valid send/accounting constraints. Test the protocol
invariants rather than asserting the current implementation's intermediate
values.

Correct the existing test that expects `recoveryStartTime()` to equal the lost
packet's send timestamp. Its replacement must distinguish packet transmission
from loss detection. Retain the useful existing tests for older losses,
duplicate processing, PMTUD, persistent congestion, and batch progress.

Add an ordering regression before selecting an ACK integration design:
acknowledging PN 4 can also declare PN 1 lost by the packet threshold. The
current caller applies ACK growth first and loss response second. For an
initial window of 12000 and a 1200-byte ACK, those calls compute 13200 then
6600. This arithmetic is source-derived; the attempted additional executable
test did not compile in the changing workspace. Exercise the actual runtime
path when the build is coherent. Add the corresponding ECN case.

These tests determine the smallest necessary ordering change. Do not assume
that a general deferred-growth subsystem is required.

## 2. Correct the recovery boundary

Change the congestion-event API to accept both the triggering packet's send
timestamp and the time the congestion event is processed. Compare the former
against the saved boundary; store the latter only when starting a new recovery
period. Keep the comparison inclusive at the boundary. This follows
[RFC 9002 B.6](https://www.rfc-editor.org/rfc/rfc9002.html#appendix-B.6).

Apply this contract to both `lostAt()` and the ECN caller. Use the existing
clock domain and consistent units. Obtain the event time on the owning Tx
thread; do not substitute a lost-packet timestamp or an arbitrarily old scan
snapshot. A timer scan's fixed `now` for deciding which packets are overdue
has a different purpose from the time a new recovery period actually starts.

Retain the maximum ordinary lost-packet send time already accumulated in
`PktTxUpdate`. Suppressed congestion responses must still retire newly lost
bytes. Preserve the minimum congestion window and PMTUD exceptions.

Migrate all callers and tests together. Remove or reshape timestamp-free
entry points that would bypass the corrected contract; do not retain a
zero-timestamp compatibility path merely to avoid updating tests.

Required cases:

- Older, equal-boundary, and later-but-still-pre-recovery packet losses.
- A subsequent event for a packet transmitted after the boundary.
- Packet-threshold and time-threshold scans split across continuations.
- Loss and ECN signals referring to the same pre-recovery flight.
- Different packet-number spaces sharing the same congestion controller.
- PMTUD loss, byte retirement, minimum-window behavior, and runtime reset.

## 3. Separate ACK retirement from ACK growth eligibility

Classify ordinary newly acknowledged bytes using each packet's send time
while that metadata is still available. Keep total bytes to retire distinct
from bytes eligible to grow the window. A packet sent at or before the
recovery boundary contributes no growth; a later packet can contribute.
This is the distinction in
[RFC 9002 B.5](https://www.rfc-editor.org/rfc/rfc9002.html#appendix-B.5).

Prefer adding the necessary scalar accounting to the existing update/work
types and passing the boundary through the existing traversal. Do not retain
packet objects, payloads, or an unbounded timestamp list solely for this test.
Inspect the placement carefully: `ack_()` currently clears `p.inFlight`
before `PktTxUpdate::ackd()` runs. Any classification requiring the original
in-flight state must capture it before that mutation.

Reuse `release()` for retirement, or reshape the ACK API to take separate
retirement and eligible-growth totals. Use widths consistent with the existing
64-bit aggregates. Zero eligible bytes must leave the window unchanged,
including the congestion-avoidance minimum-increment branch.

Integrate the classification with the ordering regressions from step 1:

- A boundary change before a later batch is processed must affect that batch's
  eligibility. Do not freeze an obsolete boundary for the whole continuation
  chain without accounting for changes.
- `applyAckUpdateTx_()` currently grows the window before calling
  `applyECNAckTx_()`. The packet-loss phase runs after the ACK phase. Establish
  congestion responses before committing growth attributable to the same ACK,
  following the dependency order in
  [RFC 9002 A.7](https://www.rfc-editor.org/rfc/rfc9002.html#appendix-A.7).
- If the smallest implementation defers eligible-byte totals until the existing
  ACK/loss work completes, put them in `TxAckWork`. Prove that any intervening
  boundary change invalidates or reclassifies those totals correctly; do not
  reuse the reset generation as an epoch guard. Cover reset, packet-space
  discard, and persistent-congestion interactions before adopting this design.
- Preserve frame completion, stream reaping, ACK-of-ACK processing, and the
  existing flush decision. Retiring old bytes can permit transmission even
  when the congestion window does not grow.

Use the ordering test results to choose between local reordering and limited
staging in existing work state. Record that choice and its invariant in the
implementation review. A broad ACK-pipeline rewrite is not a prerequisite.

Required cases include all-old, all-new, and mixed-epoch ACKs; equality at the
boundary; duplicate and late ACKs; zero eligible bytes; PMTUD; same-ACK loss
and ECN; and a boundary change between two ACK continuations. Verify both
window behavior and exactly-once byte retirement.

## 4. Correct the time-threshold calculation

In `RttEstimator::timeThreshold()`, use the maximum of the available latest
and smoothed RTT, apply the existing 9/8 multiplier, and clamp to the existing
granularity. Preserve the initial-RTT fallback before measurements exist.
Minimum RTT is not a substitute for the smoothed RTT in this calculation.
See [RFC 9002 6.1.2](https://www.rfc-editor.org/rfc/rfc9002.html#section-6.1.2).

Keep the calculation in `ZuTime` precision. Assert the exact 99.84375 ms result
for the falling-RTT example rather than rounding the test expectation to whole
microseconds. Cover rising RTT, constant RTT, no samples, and the granularity
floor. Verify both `nextLossTime()` and packet classification immediately
before and at the deadline, with a later packet acknowledged and without
satisfying the packet-number threshold.

The current runtime already routes loss deadlines and time-based detection
through `timeThreshold()`. Reuse those paths; do not add a second threshold
calculation or a new timer. Broader RTT/ACK-delay estimation changes require
their own demonstrated failure and are outside these three repairs.

## Implementation boundaries

Primary implementation files are `ZquicRecovery.hh` and `ZquicLink.hh`.
Primary unit tests are `ZquicRecoveryTest.cc` and `ZquicCongestionTest.cc`;
extend relevant timer/PMTUD tests where they cover the changed contract.
Use existing runtime fixtures where suitable. New tests launching complete
network endpoints belong under `zquic/itest` per repository policy.

Keep mutations on the owning Tx thread. Preserve bounded scheduler work and
intrusive ownership. Avoid new hot-path allocations, retained packet history,
locks, extra scans, or a new epoch counter unless a reproduced case requires
them. Preserve qlog compile-out and value-capture rules in any touched logging.

Preserve unrelated working-tree changes, including existing edits in
`ZquicStream.hh`, `ZquicRuntimeTest.cc`, and the I/O modules. Resolve build
incompatibilities as an explicit prerequisite or separately scoped change.

## Verification and completion

1. Recheck the working tree and build configuration. Establish a coherent
   dependency baseline without reverting other work. Read the applicable
   repository guidance before implementation.
2. Demonstrate the permanent targeted regressions failing before the repair,
   then passing afterward. Complete the runtime ordering tests before claiming
   that the ACK integration is verified.
3. Build changed library code before dependents. For a coherent existing
   configuration, use `make -C zquic/src -j8`, then
   `make -C zquic/test -j8`, then `make -C zquic/test test`.
   Build `zquic/itest` with `make -j8` before its `make test` target.
4. Run top-level `make -j8` to refresh dependencies and check affected
   dependents. Follow `docs/BUILD.md` for configuration changes: configure via
   `z.config`, then perform a top-level clean and rebuild when switching build
   type. Do not claim release verification from a mixed partial rebuild.
5. Complete the required Clang address/leak sanitizer and Valgrind leak checks
   on the affected tests. Record toolchain, platform, commands, and any blocked
   checks. Confirm supported GCC/Clang and platform builds where available.
6. Review every changed line against a reproduced failure or required caller
   migration. Update the findings' validation status with actual results once
   implementation is complete.

Completion requires all three original regressions and their runtime paths to
pass, no duplicate accounting or newly introduced batch-dependent recovery
reductions, and no unexplained failures in the affected suites. An isolated
header reproduction or a green compile alone does not satisfy acceptance.
