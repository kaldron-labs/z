# Zutcp/Zpkt performance work: continuation status

The author accepted the 2026-11-15 performance milestone: serial all-native
throughput is 51.2%/54.7% above kernel and median RTT is 37.4%/39.6% lower
(IPv4/IPv6). At 128 connections the corresponding gains are 22.8%/19.1%
throughput and 18.1%/15.5% median RTT. All 48 combined timer/ACK comparison
cases passed with 4,256,000 replies, 96 endpoint drains and 480 telemetry CSVs.
The checked-in milestone record is zutcp/bench/MILESTONE.md with exact results
in zutcp/bench/results/2026-11-15-milestone.json. The milestone was committed and
pushed to origin/work as 76fdf49bb. The author resumed the broader tuning goal;
full acceptance remains unmet. The author revised acceptance to prioritize
median latency, p99 and throughput, allowing p99.9 up to 10% above kernel.
Maximum-latency outliers remain diagnostic rather than an independent parity
gate; delivery and sustained-progress requirements remain unchanged.
Remaining tails, scheduler full encounters and callback/context-switch
costs are recorded rather than delaying recognition of the milestone.

## Current repeated-DATA ACK candidate

The reviewed patch is now applied to ZutcpConnection.hh and ZutcpDataTest.cc.
Ordinary DATA ACK notifications retain FIFO/generation semantics but capture
only two packed words plus their guarded callable. After qualified window
updates, a real unchanged DATA ACK can return without recovery work only with
CC/ECN/logging disabled, no unsent or unretired bytes/records, no FIN/reset, and
no active RACK/TLP/SACK recovery. The existing non-SACK branch is unchanged.
No notification is removed and no shared state is added.

The optimized Clang build completed, and validation stopped at native-mx under
fast-paths/build-repeat-data-v1. All 321 unit cases, the fresh passive check,
31 common native cases and six IP cases passed. Native-mx passed 71/72 cases;
test 66 crashed in mapped IPv6 DATA loss with one-slot producer pools. The
original logs and packet captures are retained in native-mx-residue; investigation
is in progress. The two remaining phases ran separately against unchanged inputs
under fast-paths/build-repeat-data-tail-v1: all 36 Linux-peer cases and the benchmark
selftest passed. The failed native-mx attempt remains recorded. No saved core was
available: apport ignored the unpackaged executable. One debugger run plus a
bounded 32-case diagnostic all passed; these do not erase the original failure.
The fixture uses congestion control enabled, excluding the new CC-off early return.

A debugger-controlled interleaving then proved a cold telemetry lifetime defect:
Stack::allQueues released its final server-connection observation reference on
main. Its derived destructor posted Tx-to-Rx object retirement before the base
destructor completed. Both listener destructor variants ran on Rx while main
still had to call app()->linkDeleted_() in the connection base destructor.
The exact listener address and both stacks are retained under
repeat-data-close-crash/interleave-v4. This proves a use-after-free interleaving;
the original uninstrumented SIGSEGV itself has no stack. Diagnostic v1 did not
hit the deleting destructor due debugger symbol aliasing; v3 stopped on an
ambiguous debugger field expression. Both remain recorded.

The three-line repair in ZutcpMx.cc returns the observation references to Rx for
final release, allowing the destructor chain to finish before Rx processes its
retirement notification. No packet path changes. The failed ELF/source closure
is retained under repeat-data-close-crash/before. Optimized validation completed all 14 phases under fast-paths/build-repeat-data-v2:
321 units, fresh passive, 109 native, 36 Linux-peer and benchmark selftest passed;
source inputs and all 27 pinned unchanged ELF identities remained stable. Native-mx
logged one transient AF_XDP EBUSY during its existing startup helper, then passed
all 72 cases. The matched debugger interleaving passed: destruction moved to Rx,
m_objects stayed one while the base destructor was pending, and both Listener
destructor variants ran only after that hold ended. Evidence is in
repeat-data-close-crash/after and lifetime-verification.json.

Only affected Zutcp consumers were rebuilt, using mixed-burst-window/build-candidate.py.
All 14 frozen baseline ELFs and 13 unchanged source ELFs were pinned throughout.
Foundation, Zpkt and the benchmark executable were not rebuilt. Comparative
candidate traffic began only after the corrected build and lifetime validation. The paired 192-case diagnostic completed under repeat-ack-comparison, with only
libZutcp changed between the frozen arms. The 30-file preparation digest is
2be8f1bf38b9719bde0b2c38c930eef1d27ed1f62f5874436163bc9c2d2a1778.
All 192 cases passed strict validation: 4,992,000 measured replies, 384 drains,
1,152 empty scheduler queues and 1,920 CSV hashes. Independent reread verified
all raw sequences/quantiles, links, current source inputs, ELF identities and
96 paired ratio calculations. No retry, invalid, failure or unrun row.

The candidate is not a broad performance win. Kernel-client/native-server IPv6
order and updates bursts improve rate/p50/p99 in all three paired repetitions.
But pure-native IPv4 sustained regresses all three: median paired rate -8.1%,
p50 +8.5%, p99 +4.3%. Native-client IPv6 sustained likewise regresses all three:
rate -3.2%, p50 +3.2%, p99 +1.2%. The original native-client four-connection burst
gaps are not consistently repaired. Kernel sustained controls move much less
than the pure-native IPv4 regression; burst controls remain noisy. Three pairs
remain discovery evidence, not confidence/acceptance.

Across native endpoints scheduler bytes fall 4.58%, but callbacks rise 0.108%,
traffic user CPU rises 1.71%, and voluntary switches rise 2.62%. No hash resized
and no non-thread queue overflowed. There are 21 nonzero scheduler full snapshots
across all arms/backends; full and fallback counts remain distinct. Targeted
ZiIOBuf/OutstandingRange/TxSentNode backing allocations stay zero; do not conflate
scheduler fallback allocations with ordinary ring lambda posting.

Retain the debugger-proven cold lifetime repair. The ACK changes remain an
experimental candidate, not an accepted optimization. Next: bounded paired user
CPU profiles of pure-native IPv4 sustained against the same frozen baseline and
candidate, to identify the regression before revising/reverting that part.
The four-case paired profile is running under repeat-data-sustained-profile. Its
39-file preparation digest is d718a13e6e09de08d0c57c8e5c917b7a8574d81c08516f00186a14cdcbf235c0.
All four captures and raw validation passed with 1,024,000 replies; offline
source/stack reports and independent perf-record validation are still running.
Instrumented timings are not acceptance evidence.
Full performance acceptance remains unmet.

## Resumed workload coverage

The committed milestone C++ and its frozen 14-ELF closure remain unchanged.
The next declared discovery matrix covers order/marketdata/updates, IPv4/IPv6,
1/4/16 connections and ping-pong/pipeline/sustained/burst shapes, with two
groups per configuration and reversed backend order. This is 576 cases and
50,400,000 measured replies if all complete. Counts per connection are
2,000/8,000/32,000/8,000 respectively; these are short discovery runs, not
final sustained-exposure or scheduled-offer capacity acceptance. All four
backend combinations, fixed CPU/ring/CC/cache settings and both endpoint
heap/hash/live+drained queue CSVs remain required.

Preparation is under review_context/zutcp-stack-audit/milestone-coverage.
The proposed finite budget is 2,700 seconds, with a 120-second per-case bound
plus ten-second kill grace, no automatic retries or replacement rows, and a
4 GiB artifact estimate (6 GiB free required before launch; stop later cases
if less than 2 GiB remains). The exact 576-case campaign completed on
unchanged binaries after its 27-file harness freeze
6f5bdbc525aa907480ee3136bf0260e2b4f8ae3957cb3b75759f788ee452e702.
All 576 cases passed strict validation: 50,400,000 measured replies, 1,152
endpoint drains, 3,456 empty scheduler queues and 5,760 telemetry CSVs. Traffic
took 761.9 seconds and the artifact tree is about 1.3 GiB. No retry, invalid
or unrun row occurred. There were no hash resizes or non-thread queue full
encounters; 171 distinct scheduler queues reported 285 full encounters in total.
All frozen source/ELF identities and cleanup checks passed.

Across the 72 configurations per backend, pure native has no p50 or p99 deficit
present in both repetitions. Its one repeated rate deficit is a paced one-connection
IPv4 marketdata burst (0.9895/0.9970 of kernel), not a capacity measurement.
The strongest repeated primary gaps are native-client/kernel-server order and
updates bursts at four connections in both families: p50 ratios 1.066–1.796.
Native-client one-connection marketdata bursts have repeated p99 deficits in
both families; native-server has one repeated p99 deficit in single-connection
IPv6 sustained order. Kernel-client/native-server has no repeated p50 or
throughput deficit. All raw ratios and single-observation tails remain in
milestone-coverage/report.md, summary.json and observations.csv. Two observations
remain discovery evidence, not final statistical acceptance.

Investigate these primary-metric gaps before selecting another production change;
tail outliers alone do not take precedence. The preceding goal turn made progress by recording
the revised acceptance contract; this continuation resumes measurement work.

The current-build unloaded offer-generator calibration is complete
under milestone-calibration (81 cases, 9,936,000 offers, aggregate 24–240K/s,
1/4/16 connections and three repetitions). It ran after coverage validation and
analysis ended; all 81 cases and offers passed independent raw readback in
125.819 seconds, using 461,685,081 bytes. Maximum lateness was 8.713 ms,
5,924 offers exceeded 1 ms, none exceeded 10 ms and maximum pending was
790/4,096. This does not prove headroom under native Rx/FIX workload. The existing shared
scheduled-offer measurement already preserves planned/admitted/completed times,
pending bounds and per-connection progress. Historical calibration and scheduled
traffic used older closures, so fresh equal-rate capacity evidence is still needed.

The bounded diagnostic under mixed-burst-profile has captured all four client
profiles on the same milestone closure: IPv6 order, four connections,
burst16/1000us and pipeline16, 64,000 measured exchanges per connection.
All four workloads and offline phases exited successfully in 258.733 seconds,
using 223.9 MB. Raw validation confirms 1,024,000 replies, and independent perf
record decoding reconciles 841/990/2450/2615 samples (native-server/kernel/
native-client/native), with zero lost records and correct sampled owner CPUs.
All 30 frozen inputs remain unchanged and no workload or namespace remains.
Instrumented timing is not acceptance evidence. Source-line attribution shows
large probe/spin costs in both native clients; these totals alone do not explain
the mixed-client median gap. Independent review is retained in
mixed-burst-profile/independent-review.md; identifiable Tx ring waiting accounts
for 299/946 native-client Tx samples versus 147/862 pure-native Tx samples.

The two-case direct-veth packet diagnostic completed in 29.863 seconds with
51.2 MB of artifacts and independent exact FIX wire checks. Both reconstructions
are valid with no per-flow uncertainty. In the native-client measured response
region, 24,724 of 31,999 DATA packets carried an unchanged ACK with unchanged
positive window and no SACK/ECN/control exception. All 24,724 fail the ordinary
coalescing predicate only because the ACK does not advance. The kernel control
has 12,676 such DATA packets out of 31,988. No measured header in either case
is excluded solely by a changed positive window, so that proposed optimization
is dropped. Wire eligibility does not measure actual callback counts or prove
critical-path delay. A safe Tx-side repeated-ACK work reduction is under review;
blind Rx skipping/coalescing could lose duplicate-ACK reset/window ordering. The 30-file preparation SHA is
5ab906e590d354ce312a8bc2fe3d98734bf886154c9ac43816ded9f3b8e53d2a.
No C++ change or rebuild occurred during that discovery. Fresh equal-rate transport discovery
completed under milestone-offered-order: 216 order-corpus cases, IPv4/IPv6,
1/4/16 connections, all four backends and nine aggregate rates from 24K through
240K/s, with two-second schedules. All 52,992,000 planned records were retained,
including unadmitted requests; 31,415,744 completed across successful and failed
cases. Strict validation reports 150 complete and 66 offer-overflow cases,
zero other failures/errors/unrun rows. Traffic took 550.179 seconds and about
2.304 GB; traffic plus validation ended successfully in 608.255 seconds. No
retries or replacement rows occurred. The input-manifest SHA is
a3468edd46794a723b63ef7cd1807f15092afe3992ad8fd1014066377425166c.

All three plugin combinations completed every one of the 34 strata completed
by kernel-only. Native-client completed 38/54, native-server 35/54 and pure
native 43/54; kernel completed 34/54. This is short discovery, not certified
sustained capacity. At equal rates where kernel completed, p50 was worse in
3/34 native-client, 13/34 native-server and 1/34 pure-native observations;
p99 was worse in 9/34, 9/34 and 7/34 respectively. All individual rows and
failures remain in discovery-report.md/.json; no confidence or holdout claim.
No hash resized; 132 failed endpoint snapshots have partial telemetry, retained
rather than treated as successful full snapshots.

A separate offline wire-frontier proxy confirms 24,038/24,724 (97.23%) of the
native-client repeated DATA ACKs equaled all client bytes visible at the server
tap. That supports testing a fully retired Tx fast path but does not prove the
owner had retired records or finished recovery. The separately reviewed candidate, now applied as described above, uses compact ordinary DATA ACK captures
and a quiescent Tx repeat-ACK early return, preserving FIFO events, window
precedence, loss recovery and trace semantics. The frozen baseline remains unchanged.

Current work replaces ordinary owner-state mirror posts with atomic frontier
publications and exposes actual native queues for benchmark telemetry. The
sections below retain historical experiments, failures and superseded closures.
Full performance acceptance remains unmet.

## Current sizing follow-up and deferred-ACK pressure

The cold heap/hash sizing implementation passed 290 Zutcp units (702 scoped
units including unchanged XDP/FIX checks), 117 native cases, 36 kernel-peer
cases and benchmark selftest. Evidence: `fast-paths/build-sizing-followup-v2`.
The paired 144-case `sizing-followup` campaign passed 12,768,000 measured replies
and all 1,440 telemetry CSVs. Its frozen closures/results remain unchanged.

Targeted backing allocations largely became cache hits and native hash resize
flags fell from 36 to zero. At 128 connections, paired all-native rate ratios
were 1.068 IPv4 and 1.039 IPv6, but same-build native/kernel rates remained
about 0.996/0.980 and tails did not establish parity. Actual instantiated object
cache storage was about 13–22.4 MB per endpoint. Scheduler pressure persisted.
`sizing-followup/report.md` and `independent-review.md` retain every repetition.

Readback identified the Connect hash configuration key mismatch: telemetry uses
`ZiMultiplex.Connect`, but configuration uses `ZiMxParams::requestHash()`
(`ZiMultiplex.RequestHash`). The minimal benchmark correction and actual-key
readback are applied but not yet rebuilt; captured campaign results still
correctly show the ineffective old setting.

More importantly, candidate live queues recorded 301 deferred-ACK full encounters
on 23 connection rows, all on the earliest observed connection. Baseline had
none. Pure-native server cases each recorded 23 (=32-burst minus one held and
eight queued packets). Two bounded debugger replays confirm established deferred
validation, rather than initial SYN acknowledgment. The successful all-thread
capture found Tx still completing the first FIX Logon response, with the accepted
frontier already caught up and Rx awaiting queued validation. It did not observe
cache initialization; that earlier cause remains unproven. Evidence is under
`deferred-ack-observe-replay` and `deferred-ack-all-stop`.

The attempted post-return publication patch was rejected by the author because
it still leaves a peer-response race. Its scoped build was intentionally stopped
with exit130 during test compilation (`build-frontier-accept-v1`); no validation
or benchmark claim applies to that patch.

The current revision publishes cumulative sent state and Last.ACK.sent before
an AF_XDP descriptor becomes visible, after all refusal checks and ring
reservation. A synchronous borrowed commit hook carries this ordering through
the existing send path without allocation. Rx validates ACKs directly from
cumulative state. The deferred-ACK packet queue and both validation/replay round
trips are removed; handshake bookkeeping uses a one-way scalar event after
direct Rx validation. Refusal/reset, pre-return peer bursts, SYN/TFO, timestamp
and queue enumeration tests accompany the change. DWARF layout inspection
shows each concrete connection is 1,344 bytes smaller, with cache-line isolation
preserved (commit-frontier/final-layout).

Validation build-precommit-v1 exposed two new fixture expectations, repaired
without production changes. Build-precommit-v2 passed 295 Zutcp unit cases,
11 XDP unit cases, 8 XDP native cases and fresh passive connection smoke. Its
native-common suite passed 30 of 31 cases: IPv6 Fast Open setup-duplicate failed
on the second connection. A retained wire capture shows early application
processing followed by RST before a second SYNACK. One focused replay of the
unchanged binaries passed; this intermittent failure is not declared resolved.
Evidence: precommit-tfo-duplicate/report.md and the retained build logs.

Source review identifies an early-delivery readiness hole: accepted SYN data
can reach application process() before queued Tx setup publishes native writer
capacity. The application may then fail to allocate its reply. The current
repair uses the existing MPS checkpoint and Reader, with no new queue or
persistent state. It delivers the retained early bytes before establishment,
checks generation/abort state across application callbacks, and coalesces
repeated readiness requests. Four controlled-owner tests exercise the actual
TxTCP writer allocator, peer-ACK ordering, stale completion and callback reset.
Its responsibility for the captured failure remains a hypothesis, not a proven
runtime attribution. Independent source review found no blocker.

Build-precommit-v3 stopped during test compilation: a new generic readiness
call instantiated a handshake-only method on bare connection fixtures, and one
fixture called a private handshake method. The correction routes readiness
through the existing concrete client/server hook and uses the existing pending
checkpoint in the fixture. No production compatibility stub was added.
Build-precommit-v4 completed all 21 scoped phases with frozen inputs and no
warnings: 299 Zutcp units, 11 XDP units, 117 native integrations, 36 Linux-peer
cases, fresh passive smoke and benchmark selftest pass. Both Fast Open matrices,
including the previously failing IPv6 duplicate-SYN case, passed in this run.
The earlier 401 FIX unit/schema cases remain applicable to unchanged source and
build inputs; they were not rerun. commit-frontier/validation.json records the
fresh checks separately from those reused results.

Fresh compiled-layout inspection confirms Cli 6,400 bytes and Srv 5,824 bytes,
each 1,344 bytes smaller than the pre-removal revision, with checked owner
boundaries and shared read views still cache-line aligned. The complete 14-ELF
benchmark closure has been frozen; only libZutcp, libZpkt and zfixbench differ
from the retained sizing candidate. The eight-case queue/hash readback completed: 1,056,000 exact replies, 16 clean
endpoint drains, 48 empty scheduler queues and 80 validated telemetry CSVs.
The removed queue is absent, all 16 endpoint request-hash checks pass and no
hash resized. Final closure identities and namespace/process cleanup passed.

Eight unique scheduler queues still report full encounters, all in the
128-connection rows: six Tx and two Rx queues. Using each drained snapshot once,
counts are 281, 23, 145, 197, 461, 485, 3 and 515 (total 2,110, maximum 515).
No remaining non-thread queue reports full. These eight cases have one
repetition and no fresh kernel/kernel control; no timing improvement or
performance-parity claim follows. Evidence: deferred-ack-readback/report.md,
report.json, validation.json and retained raw CSVs.

The next separate candidate is reuse of Tx-owned RTO, established probe and
User timer service reservations across later logical deadlines and ordinary
disarms. Teardown/reset keep hard cancellation. The hypothesis is fewer
scheduler timer-tree locks and node updates, not automatically fewer callbacks,
syscalls or context switches. The implementation is frozen in Connection.hh and TimerTest only, and
the timer-only revision has not completed validation (300 expected Zutcp unit cases).
The v1 attempt failed test compilation (scratch-size narrowing and a helper name
hiding ZiMultiplex::watch), fixed only in the fixture. The v2 unit run exposed a
production sentinel mistake: dereferencing the reservation pointer once invoked
ZuTime's nonzero test, so a null timestamp could suppress the first physical arm.
GDB confirmed an unchanged add count and an empty stored callback. The fix uses
the timestamp-validity operator, matching the existing deadline test. The fixture
now reports an absent callback instead of crashing. SACK tests now check logical
RTO/PTO obligations and retained reservations rather than physical node removal.
Those failed attempts and debugger evidence are retained. The v3 build then
found a test-helper assertion outside a ZuTest scope. The helper now returns a
boolean and its callers assert within their existing scopes; no production
change was needed for that compile issue. Timer-only final source snapshots
are retained under timer-reservation-v1/timer-only-final. No timer-candidate
benchmark has run.
Regressions cover physical add/cancel counts, actual scheduler-stored callbacks
after earlier rearm and reset, full ACK followed by a new original before the
old User wake, active RTO/User expiry, and retained RTO service across RACK
suppression/restoration. Hard cancellation still clears all reservations.
The author has now explicitly requested advancing peer-ACK coalescing. That
implementation is now frozen on top of the timer changes, using an isolated
coherent scalar view and a separate generation-tagged notification gate.
Rx alone publishes/enrolls; Tx clears before one read. An overlapping writer
supplies the next notification, so there is no reader spin or retry post.
Ordinary CC-off, ECN-unnegotiated advancing ACKs coalesce; duplicate/old ACKs,
window changes, SACK and lifecycle exceptions retain the full path. The planned
48-case comparison now measures the combined timer/ACK candidate against the
frozen precommit revision. Matrix, heap/hash tuning, ring sizes and all four
backends are unchanged. It cannot attribute results to timers alone. The
scoped build-ack-coalesce-v1 ran all 311 Zutcp cases; all ACK cases passed, but
two TimerTest checks failed. Those fixtures expected immediate removal of
intentionally retained timer nodes and bypassed the real timer-entry callback.
The correction checks logical disarm before disconnect and strict physical
emptiness afterward, and drives RTO expiry through the stored callback.
Build-ack-coalesce-v2 passed all 21 phases without warnings: 311 Zutcp and
11 XDP unit cases, 117 native integrations, 36 Linux-peer cases, fresh passive
smoke and benchmark selftest. Source inputs and untouched ELFs remained
identical throughout validation. Eleven new cases cover 32-to-one notification, overlap,
reentrant publication, reset, true duplicate ACKs, window ordering, wrap/TS,
bounded cumulative retirement, SACK/DSACK above a newer frontier and FIN.
Proof and incremental snapshots: peer-ack-coalesce/implementation.md and inputs.json.
The combined 48-case comparison completed after this validation;
peer-ack-coalesce/validation.json records the correctness evidence and
timer-reservation/report.md records all results. Native 128-connection rate
improved 20.0%/21.3% and p99 fell 41.5%/32.3% versus the retained baseline.
Native scheduler allocations fell 1,304,395 to 694,753, fallback entries
1,230,907 to 286,922, and full encounters 2,583 to 1,876. Tx callback counts
and traffic context switches increased; serial tail outliers remain.
Full acceptance remains unmet.

A separate read-only allocation trace reconciles the preceding readback:
native endpoints report 225,587 Scheduler.Fn allocations, 166,438 protected
fallback entries and 1,962 ring-full encounters (the other 148 full encounters
belong to kernel-client endpoints). Once fallback storage is nonempty, new posts
preserve ordering through it without another ring push/full increment. Ordinary
successful ring posts do not allocate based on capture size. The arithmetic
difference of 59,149 is not a measured timer-allocation count; stored timer
functions are another source whose exact contribution is not isolated by these
CSVs. See timer-reservation/baseline-analysis/allocation-attribution.md.

## Current owner-publication and queue-telemetry iteration

Rx/Tx frontier publications and actual `Ztc::Queue` telemetry are implemented.
`ZiMultiplex::allQueues` obtains native queues through `ZiMxPlugin::allQueues`;
bounded queues retain overflow counts. Benchmark live/drained queue and heap
CSVs, live hash CSVs and a traffic resource envelope are prepared. The new
72-case same-build comparison passed: 6,384,000 measured replies, 144 endpoint
drains, 432 scheduler drains and 720 validated telemetry CSVs. Its full report is
`review_context/zutcp-stack-audit/owner-publication/report.md`; the independent
CSV analysis is `owner-publication/independent-current-analysis.md`.

Optimized Clang checks pass 288 Zutcp unit cases, 11 unchanged Zpkt unit cases,
401 unchanged FIX unit cases, all 117 native cases, all 36 kernel-peer cases and
the benchmark self-test. The new
fresh-passive regression covers constructor initialization of the atomic Tx read
view. The Mx observer test now reads actual queues during disconnect, returns
its borrowed owners, then completes synchronous shutdown. Relevant evidence is
under `fast-paths/build-owner-queues-v2` through `v6`,
`owner-publication/validation.json` and `owner-publication/queue-telemetry/mx-lifetime`.

Kernel-peer validation exposed and then verified a repair for a duplicate final
ACK provoking a kernel reset after LAST_ACK closed. A queued first-FIN request
can now be satisfied by an already accepted final ACK; duplicate FINs still
force a reply and refused output still retries. The focused capture and unit
evidence are under `owner-publication/covered-fin`. No performance-parity claim
is made for this iteration.

Ratios of median native/native to kernel rates are about 1.368/1.333 for serial
IPv4/IPv6 and 1.090/1.090 at four connections; at 128 they remain 0.864/0.936.
Actual traffic-envelope context switches are lower for native despite about
11 Rx/Tx scheduler records per exchange versus kernel's 9. These are different
measurements; no syscall count is inferred. All 4,098 reported `full` events
belong to scheduler rings, with none on the native transport or XDP queue rows.
The 42 resized hash rows cover four IDs at 128 connections. Disabled object
caches cause per-message backing allocations, including native recovery/queue
metadata. A bounded cold heap-cache/hash-sizing follow-up is being implemented
and will use this coherent closure as its retained baseline. Ring capacities,
UMEM pools, flow control and packet scheduling are outside that tuning change.

## Previously verified fast-path state

The combined Rx/Tx fast paths, scheduler CQ service, coalesced pending-descriptor
sendto sender, 32768-descriptor kernel drain budget, configurable CC disablement,
and cache-line isolation repairs are implemented and verified. The optimized
Clang build has no ASan/LSan; Valgrind remains explicitly deferred. Scoped checks
pass: **1,167 unit, 117 native and 36 kernel-peer cases**, plus benchmark self-test.
See `review_context/zutcp-stack-audit/fast-paths/cache-audit/report.md` for the
complete ownership inventory, actual layouts, heap alignment checks and costs.

The fixed 144-case comparison passed strict and independent raw verification:
12,768,000 measured replies, 288 endpoint drains and 864 empty scheduler rings.
Both arms retain coherent 14-ELF sets; changed candidate files are libZm, libZi,
libZdbus, libZpkt, libZutcp and the benchmark. Native CC is enabled in the retained
baseline and explicitly disabled in the candidate; kernel CC stays enabled.
The candidate guard is a plain cached bool with ZuUnlikely(enabled); optimized
pacingReady assembly returns on the disabled path before the clock read.
The effects of implementation and CC policy are combined, not separately attributed.

Median paired native/native throughput ratios (candidate/baseline) are:

| Connections / pipeline | IPv4 | IPv6 |
| --- | ---: | ---: |
| 1 / 1 | 1.337 | 1.332 |
| 4 / 32 | 1.094 | 1.144 |
| 128 / 32 | 1.093 | 0.985 |

Serial all-native median RTT is about 28 microseconds versus 37 before. At 128
connections, same-build native/kernel throughput ratios remain about 0.609 IPv4
and 0.618 IPv6. IPv4 native p99 and p99.9 worsened in every paired repetition
(median ratios 1.205 and 1.280); IPv6 native rate decreased in every pair.
Kernel controls also vary, and all 24 strata are retained in `fast-paths/summary.md`
and `summary.json`. These three repetitions are development evidence, not full
performance acceptance. Full goal remains unmet; no component rollback or
cache-line-only benefit is inferred. Loaded Tx scheduler fallback counts remain
high and warrant the next focused investigation.

All final source identities and validation evidence are recorded under
`fast-paths/cache-audit/`; the independent audit is
`fast-paths/independent-raw-audit.json`. No build or traffic remains active.

Earlier verification attempts are preserved. A release diagnostic assignment
needed explicit uint64_t zero. Root-run Zi permission cases were corrected by
running units unprivileged, without changing Zi. Two new CC tests needed explicit
zero ACK timeout rather than ZuTime's null sentinel, and actual packet-flight
assertions rather than expecting release-disabled diagnostics. Production behavior
was not altered for those fixtures. The interrupted Valgrind/build attempts remain
historical incomplete attempts, not failed performance comparisons.

### Prior standalone receive-validation experiment

The `rx-validation` candidate is rejected after all 144 matched cases passed
strict and independent raw validation: 12,768,000 measured replies, 288 endpoint
drains and 864 empty scheduler rings. Only libZutcp differed; both arms used the
current repaired LL0 foundation. All 262 unit, 109 native and 36 Linux-peer cases
and benchmark selftest passed. Tests verified one ordinary timestamped receive
clock sample and no fresh-timestamp routing sample. The native-mx suite retained
one EBUSY bind diagnostic and passed all 72 cases.

No native stratum met the complete favorable criterion. Four-connection IPv4
native-client p99.9 was worse in all three repetitions (ratios 1.033883,
1.069559, 1.083359). There were no >100 ms replies in either arm; one candidate
serial reply was 1.067355 ms. No causal slowdown or performance acceptance is
claimed. Evidence is closed in `rx-validation/`: 9,889 files, manifest SHA256
`9994d146dcb8356bc73dd881029b8535b713d4791f8a0c6d900a86cbd904a13e`.

The timestamp candidate source changes were initially removed. A distinct
`rx-contiguous` candidate then bypassed scratch/gap calculation for contiguous DATA with
empty reassembly. Admission, service-copy fallback, existing queue delivery,
post-callback state validation and owner publication order remain unchanged.
Its partial verification is described above. Both mechanisms are now being
evaluated in the explicitly authorized combination. The immutable repaired LL0
baseline remains available for comparisons. Full performance acceptance is unmet.

The author authorized both LL0 and LL1 targeted foundation repairs. Work has
resumed: LL0 spins before full-width waiter registration, and LL1 revisits
overflow after an empty nonblocking ring read. The shared ZiRing blocker has
the matching immediate-wait adjustment. All 315 foundation tests pass, including
46 controlled ring scenarios and the overflow regression. Original code reproduces
all 12 spin-case wakes/blocker entries versus zero after repair, and the LL1
progress failure with successful bounded cleanup. Both new tests pass Valgrind
with zero errors and zero definite/indirect leaks. Full scoped validation passes
1,134 unit, 116 native and 36 Linux-peer cases plus benchmark selftest.

The privileged 216-case LL0/LL1 matrix completed and passed strict and independent
raw validation: 19,152,000 measured replies, 432 endpoint drains and 1,296 empty
scheduler ring/fallback pairs. Both repaired settings use the identical closure;
only libZm, libZi, libZdbus and benchmark ELF differ from the original baseline.
An initial launch without sudo produced 216 namespace failures before network
endpoints; that failed execution is preserved separately, including its selftests.

Both code repairs are retained; LL0 stays the default. LL1 improved serial
latency but failed the declared loaded-setting gate (six favorable, nine worse
strata). LL0 repair performance is mixed, including slower IPv4 serial mixed
cases. At 128 connections, repaired LL0 all-native median rates are 71,573/s IPv4
and 75,875/s IPv6 versus same-arm kernel 116,559/s and 124,725/s. Loaded tails remain:
250 baseline replies and 3,468 repaired LL0 replies exceeded 100 ms in two
different high128 cases; no causal diagnosis or stall-repair claim is made.

Post-run topology readback shows four physical cores/eight logical CPUs. Current
Rx/XDP-Tx assignments share SMT cores (client 0/4, server 2/6); this is a possible
contention factor for a separately declared configuration investigation, not a
proven cause or a reason to change this campaign's results. See
`scheduler-spin-repair/decision.md` and
`scheduler-spin-repair-privileged/result-analysis.md`, `decision.md`,
`supplemental-validation.json`. Original inputs are
preserved under `scheduler-spin-repair/original`; the previous uninstrumented
baseline remains the comparison reference. The repaired closure is now installed.
Full performance acceptance remains unmet; this is a three-repetition development
comparison, not the required confidence/holdout acceptance.
Both evidence directories are closed. Repair manifest: 375 files, SHA256
`12395c56ffcc81691c66fdc7e203a9a061a1e4552ad8650ef0b653d9bf0f8f85`.
Privileged comparison manifest: 14,866 files, SHA256
`5101aa9115d3e42f328220ad8e1dd3df6247133d74f8c0a9ece9478b27e55461`.
All final compiled source snapshots and installed fourteen-ELF identities match.

Read-only next-step review: existing checksum code is already vectorized in
the current hash-matched libZutcp. An independent recount of six retained
profiles finds the entire IP/TCP codec at0.57–0.76% of process leaf samples;
these whole-lifetime user-CPU samples do not establish latency savings or
explain queue dwell. No checksum experiment is selected. All14 current baseline
ELFs and both restored Echo source files still match exactly.

Before authorization, the separately documented scheduler proposal was
revalidated against the unchanged foundation. That scope decision is now
resolved by the author's approval above. The earlier read-only evidence remains:
`next-step-review/assessment.md`, `codec-counts.json`, `current-state.json`, and
the existing `cq-service-observe/scheduler-proposal.md`.

Latest candidate: `echo-capture` is rejected under its frozen retention rule.
All144 cases passed strict and independent raw validation:12,768,000 measured
replies,288 endpoint drains and864 empty scheduler ring/fallback pairs. There
were no failed/invalid/unrun or replacement cases. Only libZutcp changed among
the fourteen compared ELFs; benchmark and twelve other DSOs stayed identical.

The candidate preserved Echo post count/order and full SACK fallback while
reducing no-SACK captures120→56 bytes (MW ring records144→80), verified in both
native client/server code. Full Echo120/144 and receiveTCP208/224 stayed unchanged.
Native Tx mean bytes/record fell in all72 paired endpoint observations; loaded
total Tx bytes fell15.8–20.7%. High128 mixed-endpoint fallback nevertheless remained
about3.12–3.18million entries. Smaller storage did not meet the performance gate.

Four native strata were consistently worse: IPv4 serial native-client p99/p99.9;
IPv6 serial native-client and native/native rate/p50; IPv6 high128 native-client
rate/p50. The latter rate ratios are0.900641/0.986661/0.933610, with p50 ratios
1.117658/1.017831/1.068588. Four-connection IPv6 native-client was consistently
favorable, but cannot override those failures. All controls and individual ratios
remain visible; this directional gate is not a causal slowdown/confidence claim.

All serial RTTs were below1ms. There were4,453 RTTs above100ms in two BASELINE
all-native high128 cases, and none in candidate cases; maximum baseline was
109.507714ms. These favorable candidate tails do not compensate for the rejecting
strata or establish a repaired stall cause. Baseline loaded latency remains unmet.

Candidate checks passed255unit,109native,36Linux-peer cases and benchmarkselftest
without compiler warnings. Three recovered startup AF_XDP bind-busy errors remain
in native logs; no new retry was introduced. Restoration is complete: both original
source files and all14baselineELFs match exactly;249original unit cases and
benchmarkselftest pass, with affected dependents refreshed. Evidence is closed:
`echo-capture/evidence.sha256` covers9,884files, SHA256
`650d1341905f90fc7858011a1369385c99cd3b396d0a1dc85243d052814e7563`.
See `echo-capture/decision.md`, `result-analysis.md` and `raw-review.md`.
No adjacent capture rewrite follows automatically from this rejected mechanism.

Offline reanalysis of six retained high-scale captures identified specific Echo
allocation/enqueue ancestry without new profiling traffic. The source-specific
evidence justified this distinct representation experiment, not a savings claim.
The offline callchain evidence is closed:32files, manifest SHA256
`92f7a5cde44c67928ae92ee2ca03efd73afe65efe4de9874570c925bd22a64cc`.
All six original profile captures still match their closed input hashes.

Latest diagnostic: `service-timing` completed all 72 predeclared cases, with
9,288,000 verified measured replies and all 12 matched blocks valid. No case
failed, was invalid, or remained unrun. Independent raw review confirms 144
endpoint drains, 432 empty scheduler ring/fallback pairs, 8,370 counter records
and 1,522,979 timing records. All 216 trace stores have zero drops/clock errors;
all 86,639 selected descriptors retire through CQ. All 144 stable-link snapshot
phases pass, retaining 936 raw reads. No rows were replaced or rerun. The total
144-attempt counter/timing diagnostic allowance is exhausted.

Exact interval joins establish different service regimes. Serial descriptors
have about 5.9–6.3 us median observed residence and 12–18 intervening CQ calls
at the median; queued CQ callbacks are 55.0–69.4% of serial Tx output. High128
main-class publications have median queue wait above 1 ms at 19/36 endpoints,
often 1.4–1.8 ms, versus 1.959–2.442 us synchronous execution medians. Long
high128 descriptor residence generally contains only one or two CQ calls. These
measurements do not isolate actual kernel completion time or the specific work
producing the Tx backlog. App admission/allocation-wait dwell remains unmeasured.
Systematic Rx sampling visibly biases class proportions; only conditional service
durations are reported, without all-call CPU extrapolation or cross-family joins.

No new production candidate is selected. Source review confirms that simply
dropping the serial CQ chain can strand the idle last descriptor, CQ-last grants
and drain. Replacement idle/completion service needs a separate progress design
and scope review; a timer, in-callback spin or repeated publication consolidation
is not justified by these observations. Both earlier candidates remain rejected.
This is an attribution limit, not proof that all in-scope improvements are
impossible. See `service-timing/decision.md`, `interval-analysis.md`,
`interpretation-limits.md`, `cq-design-review.md` and `raw-review.md`.

All three optimized Clang timed closures passed 249/263/266 Zutcp unit cases,
74 timing-enabled native cases each and benchmark selftests. Shared checks pass
six helper tests, 72 C++/Python selector vectors, 10 XDP unit and six XDP native
cases. The first helper compile failure and the first native run with timing
disabled by sudo environment filtering remain preserved; repaired/enabled checks
pass. The harness was frozen before traffic with SHA256
`029621a86612c739a63727270b063c803f592b996aab0c6ab64053859ad08e35`;
final preparation SHA256 is
`7a1e2bcf5579a1481054d50b6eb37c22c050f1afede4e87bf20710e7d9e55b58`.

Restoration completed after traffic and verification: all five original source
inputs and all fourteen baseline ELFs match exactly. The restored 249 Zutcp and
10 XDP unit cases plus benchmark selftest pass; affected dependent binaries are
refreshed. No instrumentation remains in production inputs. The closed census
and its invalid row are unchanged. Full performance acceptance remains unmet.
Timing evidence is closed: `service-timing/evidence.sha256` covers 5,062 files,
SHA256 `59b60667a9aac6a3ff1c7dd4abf3679feaabbc27bd04563a2ae722b385dc5e01`.
All retained hashes, final source identities and baseline ELF identities passed
the closure check after writers, builds and traffic terminated.

Current diagnostic: `service-census` completed all 72 launches successfully.
Strict verification is 71 complete / 1 invalid: g20/native (combined IPv4 high128)
has unequal initial peer link snapshots (client RX2/server TX3), though final
packet/byte totals match. No row was replaced or reclassified. Independent raw
validation separately confirms all 9,288,000 measured replies, 144 endpoint drains,
432 empty scheduler ring/fallback pairs and 8,370 valid native counter records.
The invalid row and matched block 7 remain flagged. See `service-census/decision.md`,
`raw-review.md` and `counter-analysis.md`; this is frequency attribution only.

Serial empty CQ polls account for 50.6–72.1% of native Tx scheduler entries.
Both rejected variants reduce Rx service turns from about six to five/exchange,
with descriptor-empty turns about five to four; safe removal or timing benefit
is unproven. Serial allocator waits and backing-writability refusals are zero;
actual ACK timer adds only 4–6/lifetime. High128 CQ/pressure patterns vary by
role/repetition. Sender epoll remains about one call/exchange, without an active-
only or context-switch claim. Neither rejected candidate is reinstated.

All three diagnostic closures passed source review, 249/263/266 unit cases,
74 native cases each and benchmark selftests. Early native checks logged one
recovered startup bind EBUSY. Baseline restoration is complete: all five source inputs and all fourteen ELFs
match their pre-census identities exactly. The original 249 unit cases and benchmark
selftest pass; affected dependent targets are refreshed. Full performance acceptance is unmet.
The census evidence is closed: `service-census/evidence.sha256` covers 2991 files,
SHA256 `f6b30f2845c9faf2bbce9833d86d7a8179845af85960a2c371038c353c0d4696`. `service-census/next-timing.md` specifies
the subsequently completed sparse-timing pass summarized above.

Latest candidate: `rx-early-ack` completed 144 traffic runs and 12,768,000
verified replies. It is rejected: IPv6 serial native-client p50/p99 worsened in
all three pairs, and IPv6 128-connection all-native p99.9 worsened in all three.
Five native strata were consistently favorable, but cannot override those failures.
All 266 unit, 109 native, 36 Linux-peer cases and benchmark selftest passed.
Only libZutcp differed. Source/test and all fourteen baseline ELFs are restored exactly; 249 original
unit cases and benchmark selftest pass, and dependent targets are refreshed. The first launch failed before traffic due a non-executable wrapper;
all 144 zero-sample failures are preserved, independently reviewed and distinguished
from the actual unchanged matrix. No timed row was replaced. The repeated serial
result now requires direct owner/service timing attribution before another change.
Evidence is closed: `rx-early-ack/evidence.sha256` covers 5,865 files, SHA256
`dfd6dc9f94d264d9252e39709c4ebffb51dfff74c01b3780fda5e3df873d9b82`.
Independent raw review confirms every sequence, count, quantile and retained tail.
`rx-early-ack/next-diagnostic.md` proposes bounded owner-local counters/timing for
Rx service versus wake-only returns, protocol/app queue wait, actual ACK timer
mutations and empty CQ polling. It compares the accepted baseline and both frozen
rejected candidates; implementation and diagnostic runs remain next work. No third
structural change, confidence/holdout acceptance or parity conclusion is claimed.

Previous candidate: `rx-publication` completed all 144 matched runs with
12,768,000 verified measured replies and all endpoint drains. Its preregistered
rule rejects it: IPv6 serial native-client throughput ratios are
0.954598/0.967232/0.989636 and p50 ratios 1.047733/1.024587/1.011049.
Eight native strata were consistently favorable, including five of six at128
connections, but those gains cannot override the serial regression. All18 high-
connection native comparisons improved rate; measured callback counts decreased.
This is descriptive development evidence, not causal proof, confidence/holdout or
performance acceptance. Source/test and all fourteen baseline ELFs are restored exactly. The original
249 unit cases and benchmark selftest pass; util/example/native/interop targets
are refreshed. The frozen candidate,
raw results and failed preliminary regressions remain in `rx-publication/`.

Candidate correctness passed: 263 unit, 109 native integration, 36 independent
Linux-peer cases and benchmark selftest, optimized Clang without compiler warnings.
One native restart case logged an existing transient AF_XDP bind EBUSY before
succeeding. The overlap fixture repair followed debugger evidence; a reproduced
ordinary window-update hold problem was fixed by explicit urgency normalization.
Only libZutcp differed in the frozen fourteen-ELF comparison.
Evidence is closed: `rx-publication/evidence.sha256` covers 5,718 files; SHA256
`01b7c8113b170cffb86ea9831f68ec99b62f8fbcda66b29fe45bed253f8ec8bc`.
Independent raw review confirms every sequence, count, quantile and retained tail.
The next source-supported design in `rx-publication/next-design.md` restores early
peer-ACK/Rx acceptance overlap and moves fresh ACK timer setup to finalization.
It retains native ACK completion removal, at one extra Tx publication versus the
rejected candidate. These are unproven critical-path hypotheses; implementation,
focused ordering tests and the same finite matched comparison remain next work.

Latest diagnostic: `owner-post-census` is complete and closed. All eight
128-connection cases passed: 2,048,000 verified measured replies, sixteen endpoint
drains, 48 empty scheduler ring/fallback pairs and 352 valid native counter records.
The mixed-native receive-publication/ACK classes account for 53.8404–54.2646% of
Tx entries, meeting the predeclared design-review gate. Deferred ACK validation
occurred only three times total. Native Rx has about twelve entries per exchange
versus four for kernel; about eight remain unclassified by this plugin census.
The existing Rx wake path can add packet-service entries, but the whole residual
is not attributed to it. No performance improvement is claimed from instrumentation.
The original three sources and all fourteen baseline ELFs are restored exactly;
249 restored unit tests and benchmark selftest pass, and native drivers rebuilt.

Previous candidate: `mx-credit-notify` was rejected under its predeclared latency
rule. All 257 candidate unit cases and 74 native pool/Mx cases passed, followed
by 96/96 validated comparison runs and 12,672,000 measured replies. Three
all-native strata improved consistently, but 128-connection IPv4 native-server
p99 worsened in every repetition (ratios 1.0142, 1.0254, 1.0363). The original
three source files and all fourteen baseline ELFs are restored exactly; all 249
original unit cases and benchmark selftest pass. The native drivers rebuilt.
Only libZutcp differed between the compared closures. Original/candidate source,
patch, exact decision rule and all results are retained in that directory.
No foundation, packet pool, scheduler setting or benchmark semantics changed.

- Current libraries: `tx-allocation-pressure/candidate`; current benchmark
  includes the closed `ring-capacity-diagnostic` cold telemetry. Optimized Clang
  -O3 -DNDEBUG without sanitizers or profiling instrumentation. Benchmark SHA256
  `f6fce2fe374c3640b459c88d64929ecf69e13f4956847b3b6890729140e9b5e2`;
  Zutcp DSO `80d08ea9bd746c3080372fb58a7917ef52a23bf0105c253d1bfdac82d57c67c0`;
  Zpkt DSO `269171a6d7f0f9f9a6ae6fbfaefcac3e4c111f2c08936815883fa3a41518c398`.
  Zi and Zfix also changed for asynchronous exact buffer grants and producer
  resume. The fourteen-ELF manifest records all identities.
- The original 64/128-connection discovery exposed independent failures:
  full application Tx providers became fatal FIX Output errors, and an on-Tx
  queue-presence notification could let newer FIX bodies bypass older held ones.
  Both are repaired without pool growth. All sixteen unchanged discovery rows
  now complete: 3,072,000 measured replies independently verified and all32
  endpoints drained. Earlier replays had9/16 then10/16 complete cases.
- Current targeted correctness: Zi152, Ztcp7, Zpkt10, Zutcp249, Zfix401 top-level
  TAP tests, FIX schema/typed-send/typed-reply compile checks, and two native
  provider cases. A real one-slot native pool checks exact FIFO grants,
  cancellation, separate app/mx Tx slots, no-traffic returns and both lease
  orders. Managed FIX tests cover Logon, cancellation and replacement.
  ZiIOBufTest and ZfixWireTest Valgrind report zero errors and zero lost bytes.
  The full108 native/36 Linux-peer transport matrix was verified before this
  allocation repair; it has not yet been rerun on the latest closure.
- At128 connections, current native-containing rows deliver77.8–83.6k replies/s
  versus138.3–144.3k/s kernel; latency is also worse. IPv6 all-native p99 is85.34ms
  versus28.85ms kernel. These are single feedback discovery runs, not confidence,
  holdout or sustained-capacity acceptance. Current high-scale CPU attribution
  is complete: four captures, six native endpoint profiles, 5,120,000 verified
  replies and all eight endpoint drains. Metadata and independent raw-perf
  validation pass with no lost samples. The original offline timeout is retained;
  separate resumed analysis used the existing captures without repeating traffic.
  See `high-scale-profile-resume/decision.md` for endpoint-specific attribution.
- Earlier offered-load pilot evidence remains retained:192 cases and41,472,000
  planned records,118 complete and74 pending-cap overflows. At120k/s kernel
  completed all six corpus/family rows while all-native completed three; at144k/s
  kernel completed three and all native-containing combinations completed zero.
  Those results used an older closure and are not current-candidate acceptance.
- Earlier TLP diagnostic found only0.0184–0.3167% redundant timer selections;
  rejected plugin experiments remain rejected. The four native profiles in
  current-profile-refresh have exact delivery and1.2million verified RTTs but
  do not measure the newly repaired high-scale allocation-pressure path.
- Process-replacement rollback was rehearsed over persistent IPv4/IPv6 veth:
  all eight native/kernel endpoint phases completed,160,000 replies verified,
  owned XDP attachments removed before fresh kernel startup. The procedure is
  in zutcp/README.md and evidence in rollback-rehearsal. Recheck final lifecycle
  acceptance after the latest allocator/teardown changes; no in-process switch
  is claimed.
- The original four-combination throughput/latency objective remains active.
  Required simultaneous confidence, untouched holdout, sustained offered-load,
  required connection coverage and rare-stall gates remain open. No scheduler
  foundation rewrite or LL1 workaround is authorized or applied. The
  shared 64/128 KiB scheduler-ring diagnostic is now complete: 96/96 cases,
  12,672,000 verified replies, all 192 endpoint drains and 576 empty ring/fallback
  pairs after stop. No stratum met its predeclared consistently favorable
  directional criterion. Only benchmark cold configuration/readback and
  after-stop telemetry changed; all thirteen linked DSOs remain identical.
  The benchmark default remains 64 KiB. The producer-credit experiment is now
  rejected and restored. The completed owner-post census selects a combined
  receive-publication/ACK design review; no new optimization is retained.

## Owner-post census closed (2026-11-15)

`owner-post-census/evidence.sha256` covers 387 retained files; manifest SHA256
`3b9c652d49f7d27e80582949ea524ecdca8d352fb542da4cbdb26601fa871150`.
Preparation SHA256 is
`c2d6e2a4dbd911232fbe7ffab665d2ce514af83170dab061ee89429baf7465a7`;
results SHA256 is
`ada37e678ecef42b4d957d1601133ddb7d5ee2789ae8175caedc4d9c8297d32e`.
The diagnostic used owner-local counters with cold stopped reporting; no new
callbacks, captures, atomics, environment reads, scheduler operations or packet
capture. Optimized Clang builds, 249 units, 74 native cases and selftest passed.
The native test log retains one existing startup EBUSY retry; all benchmark stderr
files are empty. Restored baseline identity and checks are in `restore/`.

Raw counts establish about six normal receive-publication/ACK Tx entries per
exchange, plus roughly four reverse protocol callbacks. Three echo origins each
occur about once per exchange. ACK completion/reissue is recurring; established
deferred validation is not (three total pairs, no deferred-queue attempts).
CQ polling varies strongly by endpoint, so no uniform CQ-cost conclusion follows.
The gate applies to the four mixed-native endpoints; the IPv4 all-native server's
publication share is 49.2722%, retained explicitly rather than generalized away.

The first three-to-one pre-app publication design would save at most about 18% of
mixed Tx entries and 8.7% of combined Rx+Tx entries, leaving the Rx excess intact.
`review_context/zutcp-stack-audit/rx-publication-design.md` develops the next,
larger candidate: couple ordinary accepted receive progress with Tx-owned pending
ACK state, retain post-app finalization for DATA priority, and remove the native
ACK completion/reissue round trip. Its optimistic direct saving is approximately
three Tx plus one Rx entry per exchange; an additional receive-service saving is
source-inferred, not independently counted. That candidate has now been implemented, tested and rejected under its frozen
serial-latency rule; see the latest state above and rx-publication/decision.md.
The next design restores early peer-ACK processing overlap while retaining most
of the owner-work reduction. No scheduler/foundation rewrite, pool growth or
change to the kernel reference follows.

## Credit-notification experiment closed (2026-11-15)

`mx-credit-notify/evidence.sha256` covers 3,818 retained files; manifest SHA256
`cd576fbdd3e5efbefd2f416dddc506052fde1b0d85821ee905993a56169e2068`.
The predeclared rule rejected the candidate after all 96 runs passed integrity
checks. It removed about one native Tx callback per application message, but
128-connection IPv4 native-server p99 increased in all three pairs. Kernel p99
also increased in those paired groups; the rule determines rejection without
claiming statistical proof of a causal slowdown. Source and all fourteen ELFs
were restored exactly, with 249 original unit tests and benchmark selftest passing.

The packet-count bound in `mx-credit-notify/next-packetization.md` rules out a
large wire-DATA amplification explanation: total native link packets are at most
1.017544 times same-group kernel original DATA packets across the retained
128-connection diagnostic. Native DATA classification is not directly measured.
`next-owner-work.md` instead identifies several distinct receive publications and
ACK-feedback posts. These are source opportunities, not measured counts. A finite
owner-local counter diagnostic will distinguish their actual frequencies before
another performance change; no foundation rewrite or packetization change follows
from these observations.

## Objective and current phase

### Current high-scale profile closure (2026-11-15)

The four captures and all six endpoint analyses are closed. Original capture
manifest SHA256: `443d1534dc208d59ae3ee304dd6d81b8c948a649b7bead16e45190716474e0fd`.
Resumed analysis manifest SHA256:
`70ad033e395d63cce61f39f129a9e13551ffa9f06974b77072b3a7506fbe16f4`.
Both `evidence.sha256` files include the retained original failure and the final
analysis separately. No traffic was repeated after the offline timeout.

The 128-connection profiles show differing endpoint costs. Selected libc
allocation/free accounts for 5.81–7.19% of process self samples on four endpoints,
but only 2.14–2.64% on the other two. Native scheduler callback allocation is
visible in inclusive rows; shared FIX allocation remains separate. Inclusive
rows overlap and do not establish removable cost or overflow frequency. The
dedicated XDP sender spends 92.21–93.47% of its user CPU samples in ring waiting;
that does not establish a throughput bottleneck. No self samples match the new
allocation-wait or repaired deferred-ACK paths. This does not mean zero calls.

The subsequent bounded diagnostic compared the existing 64 KiB benchmark ring
with the scheduler's 128 KiB default, equally for all backends, while retaining
LL0 and all packet-pool sizes. Whole-process sampled CPU is not active-only CPU
or syscall-frequency evidence.

### Ring capacity diagnostic completed (2026-11-15)

`ring-capacity-diagnostic/decision.md`, `summary.json` and `scaling/results.json`
retain all 96 runs and 48 capacity/backend comparisons. Each of 16 strata has
three paired repetitions: 4/128 connections, IPv4/IPv6, all four backends, order
traffic and pipeline 32. All delivery, configuration and drain checks passed.
No measured sample exceeded 100 ms; rare-stall acceptance remains open.
The 3,833-file evidence closure is verified; `evidence.sha256` digest is
`bc2022d904c9268613f11b3f8d9cb2e27b3ed41880781166012ffdf0b2effb05`.
All campaign, analysis and build processes are terminal.

No stratum met all of its predeclared rate and latency inequalities. The 128 KiB
setting is not adopted. Native endpoints still enter the scheduler fallback
queue millions of times at 128 connections. At four connections, endpoint
fallback totals were at most 216, while the native throughput gap remained.
This establishes a high-load mechanism but does not explain the full gap.

The diagnostic uses existing protected fallback queue input/output counters and
after-stop occupancy, as well as approximate ring counters. Those ring counters
can lose concurrent updates and must not be used for exact input/output
reconciliation. Fallback counters cover the entire lifecycle and do not measure
peak backlog. All 576 fallback queues had matching input/output totals and zero
remaining entries after stop. No foundation or hot-path counter was added.

Final benchmark SHA256:
`f6fce2fe374c3640b459c88d64929ecf69e13f4956847b3b6890729140e9b5e2`.
The thirteen DSOs are byte-identical to the previous allocation-pressure closure.
Both optimized Clang benchmark builds were warning-free; default/64/128 KiB
calibration, invalid-option rejection and selftest passed on the final closure.
The initial build and checks before adding fallback telemetry are preserved and
were never used for network traffic. The configurable benchmark and documented
cold telemetry remain, with the 64 KiB default unchanged.

Next: review and measure whether native multiplexer producer-credit callbacks
posted during active sendMx merely repeat work that its existing loop already
performs. Preserve generic per-buffer credit callbacks, asynchronous notification
when service is inactive, ordering and teardown. This is an unimplemented
candidate, not a claimed improvement or permission to change foundations.

The requested plan is `zutcp_perf.md` in the repository root. Work has advanced
through Phase 0 repairs into diagnostic performance testing. The user explicitly
authorized repairs across
`zfix` / `ztcp` / `zi` / `zutcp` / `zpkt` when needed to meet the expectations
below. The dated audit/repair evidence records the basis for subsequent
diagnostic comparisons; it does not establish final performance acceptance.

The comparison is the same client/server software using `ZiMultiplex`, default
kernel TCP versus the Zutcp/Zpkt plugin. All four combinations are required;
client is on the left:

| Client | Server | Existing benchmark selector |
| --- | --- | --- |
| kernel | kernel | `kernel` |
| zutcp | kernel | `native-client` |
| kernel | zutcp | `native-server` |
| zutcp | zutcp | `native` |

Compare every plugin combination separately against kernel/kernel. Every case,
including kernel/kernel, must traverse the same veth/network-namespace path;
loopback is not a fair baseline. Target throughput >= kernel and latency <=
kernel. Do not expand cost accounting outside Zutcp/Zpkt. The stack audit is
broader because the user explicitly requested it. Use FIX over plain TCP,
**without TLS**.

Expected advantages to establish:

1. Fewer context switches.
2. Fewer user/kernel transitions and syscalls.
3. Consolidated protocol state, less duplicate state.
4. Consolidated buffer management, less copying.
5. Zero-copy application-to-veth and veth-to-application payload handling.

The user's latest clarification makes zero-copy and syscall-less sustained
Rx/Tx **optimization goals, not gates that stop tuning when unmet**. Minimize
context switches, syscalls and copies as far as this path permits. Audit actual
driver requirements; do not delete required AF_XDP progress kicks or claim
zero syscalls where the generic/copy path requires them.

## Authorization and working rules

- Work autonomously; no interactive confirmation. Existing full system/network
  access and `sudo` authorization apply.
- Follow `AGENTS.md`; read relevant repository guidance before further edits.
  Already consulted: `docs/GUIDELINES.md`, `AUDIT.md`, `IO.md`, relevant CPP/STYLE
  rules, `zpkt/GUIDELINES.md`, `zpkt/INTERFACE.md`, and
  `zutcp/GUIDELINES.md` (current Phase 8 header supersedes historical text).
- Do not rebuild/test potential dependents indiscriminately. Ztls is excluded
  from this performance task. The five named modules are now authorized for
  necessary architecture repairs. Other foundations remain source-frozen.
- Maximum **8 compiler jobs total**. Build affected libraries before their
  tests, sequential module builds. Do not edit compiled inputs while compilers
  are running, even after a make error until remaining jobs terminate.
- Latest user direction supersedes the earlier Clang/ASan instruction: rebuild
  the necessary five-module test closure with optimized Clang, without
  ASan/LSan. GCC, MinGW and ARM are out of scope. Profiling is authorized.
  Follow `REBUILD.md` for rebuilds while honoring the user's narrower build
  scope; its debug-only instruction is superseded by the optimized-build
  direction. Existing ASan test results below are historical correctness
  evidence, not verification of the pending optimized closure.
- Regenerate Makefiles using `z.config -c`, preserving the current configuration,
  if build inputs change. Prior exact command:
  `PKG_CONFIG_PATH=/home/ubuntu/postgres/lib/pkgconfig ./z.config -c -L -D -k /home/ubuntu/rebuild-evidence/quickfix-debug/install /usr/local`.
  Capture `config.status --config` before/after.
- No `git add -A`; substantial unrelated/untracked evidence exists. Plan/status
  root Markdown files are ignored by repository rules. Do not force-add them
  unless publishing is explicitly requested. Current audit work is not committed.
- Preserve logs/evidence. Do not delete live logs. Runtime diagnostics use ZiLOG;
  tests use project test logging, not `fputs(..., stderr)`.
- EGM brainstorm skill was explicitly invoked and read at
  `/home/ubuntu/.codex/plugins/cache/egm/egm/0.1.1/skills/egm-brainstorm/SKILL.md`.
  Its fresh-context reviews were performed. User autonomy overrides interactive
  gates. Do not spawn agents unless applicable skill/user instructions authorize
  them. The three stack reviewers below have finished; their work was read-only.

## Repository and publication baseline

- Workspace: `/home/ubuntu/src/z`, branch `work`.
- HEAD: `fec7a2c4f5b2d8fe70e7e116340f995a9b7fed05`.
- Origin: `git@kaldron-github:kaldron-labs/z.git`.
- This HEAD was already committed/pushed for the previous implementation task:
  “Complete native TCP over AF_XDP and audit Zi, Zpkt and Zutcp.”
- That prior goal is complete; do not resume it or create a new tool goal unless
  explicitly requested. Its evidence is under
  `review_context/zutcp-execution/phase8-current/guidelines-audit/`.
- Prior baseline had full TCP correctness/interop evidence and an optimized
  profiling closure. Those results do **not** validate the current uncommitted
  changes. Historical optional Ztls evidence is not current; do not execute its
  potentially stale ABI artifacts.

## Current changes and verified build state

Exactly four tracked C++ files are modified, plus three Zpkt documentation
files updated to describe the park-only eventfd notification (and ignored
plan/status files):

1. `zpkt/src/Zpkt.cc`
   - Added atomic `parking` beside counted wake pulses.
   - `notify()` always publishes one logical pulse, but writes eventfd only if
     Rx has published a parking attempt.
   - `woken()` consumes a pulse without eventfd I/O.
   - Before epoll: `parking.xch(1)`, recheck pulse count; clear parking after
     epoll on all return paths. Drain stale eventfd readiness only on parking
     path; FD readiness itself is not a logical pulse.
   - `pollTx()` now consumes CQ first and only kicks if `txHeld` remains,
     avoiding empty/completed Tx kicks.
   - Preserve the full-barrier exchange: ordinary atomic store/load ordering is
     insufficient for this publish/recheck handshake.
2. `zutcp/src/ZutcpConnection.hh`
   - `receiveSegment()` now passes `ZuMv(d.buf)` into `processFrame()` instead
     of an extra reference. The extra live reference defeated exclusive
     registered-buffer attachment and forced an ingress copy.
3. `zpkt/itest/zpktwaketest.cc`
   - Test-only syscall interposition counts captured eventfd reads/writes.
   - Active/preposted/concurrent wake checks require zero eventfd I/O.
   - Added delayed-notifier race: writer observes parking, pauses, a real packet
     wakes Rx, logical pulse is consumed, delayed FD write becomes stale; stale
     readiness must not create an additional logical return.
   - Retains existing real epoll interposition. Check this new race carefully
     for deadlock/incorrect wait-count assumptions when running it.
4. `zutcp/test/ZutcpDataTest.cc`
   - Added `testMxRxRegistered()` exercising actual receive/registered-buffer
     delivery, checking exact backing address, payload offset, and release.
     It should fail the former extra-reference/copy path.

`git diff --check` and changed C++ line-width check passed before building.
Sequential builds **completed successfully**, confirmed at handoff:

```
make -C zpkt/src -j8
make -C zutcp/src -j8
make -C zpkt/itest -j8 zpktwaketest
make -C zutcp/test -j8 ZutcpDataTest
```

Logs: `review_context/zutcp-stack-audit/build-{zpkt,zutcp,wake-test,data-test}.log`.
Build tool session `41552` exited 0 with “PASS initial audit repair builds”.
**No build remains running from that session.**

Focused correctness verification completed on this worktree (not performance):

```
ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 ./zutcp/test/ZutcpDataTest
sudo -n unshare --net bash zutcp/util/zutcpfixture.sh \
  env ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 \
  bash -c 'cd zpkt/itest && prove zpktwaketest'
```

Both commands passed with exit 0. Captured output is under
`review_context/zutcp-stack-audit/{data-test-current,wake-test-current}.log`.
The wake test includes real eventfd syscall counting and the delayed-notifier
race. Zpkt interface, README and module guidelines now describe counted
userspace pulses with eventfd writes only for published wait attempts.

Further code tracing confirmed that `ZiRxContext::operator()` returning true
ends only immediate callback processing; `complete()` disarms physical ingress.
`ZiConnection::recv_()` is the existing rearm entry for both kernel and plugin.
`Zfix::NetInput::resumeRx()` currently drains the borrowed `Ztcp::RxStream`,
but cannot rearm a disarmed physical receive. A bounded fix therefore needs a
Ztcp rearm continuation, a distinct admission-blocked signal (ordinary parser
return 0 also means incomplete frame), and connection-generation-safe teardown.

The current worktree has since been reconfigured with
`PKG_CONFIG_PATH=/home/ubuntu/postgres/lib/pkgconfig ./z.config -L -p -k
/home/ubuntu/rebuild-evidence/quickfix-debug/install /usr/local`, yielding
Clang `-O3 -g -DNDEBUG -pg` and no sanitizer flags. Only the required source
library closure was cleaned and rebuilt, in dependency order:
`zu zm zt ze zf zi zpkt zutcp ztcp zdbus ztls zfix`. `zdbus` and `ztls` are
actual Linux link dependencies of `libZfix`; no TLS test was run. Logs and
configuration readback: `review_context/zutcp-stack-audit/*-clang-pg.log` and
`config-clang-pg.txt`. The profiling build is diagnostic; final performance
acceptance still needs an uninstrumented optimized closure.

Optimized focused tests currently pass: Zi Rx (29), Zpkt units (9), four Zpkt
kernel integration drivers (7 after rebuilding its previously stale ASan
`zpktpacket` utility), Zutcp data (81), Ztcp units (6), Zfix focused units
(66), six plain-TCP Zfix integration drivers (130), the five native Zutcp
drivers (108), independent Linux-kernel peer interop (36), and the plain
Ztcp application driver with kernel/native backends (4). All native runs used
private namespaces/veth. The independent runner printed a transient
missing-capture-path diagnostic in one readiness loop, but all 36 final
capture/byte/drain cases passed. None of these are comparative performance
measurements.

`zpkt/itest/zpktpackettest.cc` now emits the actual `Instance::zeroCopy()`
readback. The current veth reports `AF_XDP mode=copy`. A test-only `strace`
of its packet driver observed 98 zero-length AF_XDP `sendto(...,
MSG_DONTWAIT)` calls, including repeated Tx service. Source inspection of
local `/tmp/zutcp-support/xsk.c` confirms generic Tx runs through sendmsg/
poll kicks; mapped rings alone cannot replace them. Thus the strict target of
zero syscalls during sustained spinning and application-to-veth driver
zero-copy cannot be claimed for this generic/copy veth mode. This is an
explicit external driver boundary, not a reason to remove required kicks.

`ZutcpDataTest` initially failed four `originalCap` cases only in release:
`Zutcp::DiagCounter` compiles to a zero-valued no-op without `Zutcp_DEBUG`.
The test now conditionally checks the diagnostic count only when present,
while checking repeated failure, admission closure and original backing
ownership in release. The optimized retest passes 81/81.

## Audit findings still to repair or resolve

### Sustained spin/driver progress

Reviewer `/root/stack_wake_review` established:

- Keep **one counted pulse per Rx return**: `ZiMultiplex::wakeRx()` queues another
  rx callback for each wake. Replacing the counter with a coalesced boolean can
  strand work.
- Parking handshake must survive wait-entry races, packet/wake races, delayed
  writes, stale readiness, EINTR/error, and shutdown. Current repairs need tests.
- Local kernel source `/tmp/zutcp-support/xsk.c`: generic AF_XDP Tx actually runs
  `xsk_generic_xmit` via sendmsg (around 920); poll can kick generic Tx (992);
  generic NEED_WAKEUP stays set (1354). Ring stores alone do not ensure progress.
  Zero-copy dispatch uses `ndo_xsk_wakeup`.
- Binding currently permits generic/copy fallback, in
  `zpkt/src/ZpktUMem.cc::Xsk::bind_`, using XDP_USE_NEED_WAKEUP. Do not equate
  application-to-UMEM buffer identity with verified driver zero-copy mode.
- `ZutcpMx.cc::Stack::pollTx` falls back to a **1ms scheduler timer** when no CQ
  progress; scheduler workers may sleep/futex with low-latency mode disabled.
  Active-eventfd repair alone does not fulfill strict sustained-spin behavior.
  Investigate an explicit bounded service/spin policy that preserves fairness
  for Tx tasks, with no unnecessary timer/futex transitions under sustained load.

### Blocked FIX admission does not bound upper Rx queues

Reviewer `/root/stack_rx_review` found a concrete flow-control gap:

- `ztcp/src/Ztcp.hh::recvRaw_` (~278) always moves delivered buffer to an app Rx
  callback and immediately arms the next network buffer.
- `rcvd_` (~393) always appends to `m_rxStream`. Parser return 0 only stops
  parsing; it does not pause physical ingress.
- `zfix/src/ZfixLink.hh::process_` (~415) returns 0 while `m_pending` awaits
  admission. Default `fixBlockedRx` (~675) does nothing.
- Native core retires transport receive credit before the callback and may
  reopen its window; fallback heap backing can keep the upper queue growing.
- This contradicts the blocked-ingress contracts in `ZfixRx.hh` and the
  no-resume-needed assumption in `ZfixNet.hh`.

No code repair yet. Need explicit pause/disarm/rearm or a defensible bounded
handoff, preserving incomplete-frame progression. Do not treat every parser
return 0 as admission-blocked. Review Zfix client/server admission-resume paths.
Tests must hold admission, deliver repeated packets, verify bounded queued
bytes/transport credit, resume in order, and disconnect while paused.

Read-only design review favors a finite per-connection ingress-credit window
that counts physical-to-app posted bytes and buffered stream bytes. Stay armed
while below the cap; pause at a high watermark or blocked admission, then
rearm once when credit drops below a lower watermark. The cap must allow the
configured maximum FIX frame plus a physical receive buffer so a fragmented
frame can finish. Publish/recheck is required around park/rearm. Credit and
generation must belong to the physical Cxn; stale A callbacks cannot rearm B
or A after replacement. A simpler one-buffer disarm/rearm would add a kernel
`epoll_ctl` per buffer and distort the reference, so it is only a correctness
fallback, not the preferred production repair.

Root was investigating this when interrupted for this handoff:

- `Ztcp::AppHub::rxRun` posts to app Rx; `rxInvoke` is owner-aware.
- Common same-owner delivery could avoid a redundant post; cross-owner delivery
  needs an explicit continuation/bounded in-flight handoff, not shared mutable
  state or speculative locks.
- `m_cxn` is app-Rx-owned; do not read it unsafely from physical Rx callbacks.
- `disconnected_1` cleans `m_rxStream`; generation/stale-connection guards and
  teardown semantics must survive pausing and deferred rearming.
- Check `ZiConnection::recv`/context completion semantics before disarming.
- Zfix `NativeRx<Net>` in `ZfixNet.hh` holds an input stream pointer and posted
  ingress/budget machinery. Narrowly read `process`, `resumeRx_`, `fixResume`,
  `resume_` in ZfixNet/Client/Server/Link to locate the actual resume path.
- No pause/rearm implementation has been selected or applied yet.

### Coalesced FIX frames still copy

- `zi/src/ZiRxStream.hh::extract` (~288) copies the smaller of frame/tail when
  one buffer contains multiple frames. Exact whole-buffer extraction is already
  zero-copy. Fragmented-frame extraction gathers into a final contiguous buffer.
- A safe coalesced-frame repair needs independent view descriptors for **both**
  ranges over retained hidden backing. Returning the mutable original descriptor
  as one frame plus an alias for another is unsafe: `ZiIOBuf::ensure()` can
  replace/free original backing while the alias still references it.
- Existing `ZutcpPQueue.hh::DataRx` / embedded `RxSliceAllocator` demonstrates
  retained-source and growth/free lifetime handling, but generic Zi shared views
  do not exist yet. Do not introduce duplicate transport state unnecessarily.
- Tests: both size orderings, retained first frame, subsequent tail extraction,
  alias growth, source reuse, cleanup, and final off-thread release.
- Fragmented frames need a contiguous `FrameView` under the current parser
  contract. Removing all fragmented-frame gathering requires an API/serializer
  design, not simply deleting a memcpy. Document and resolve this honestly.

### Tx: short frames align, arbitrary large frames do not

Reviewer `/root/stack_tx_review` traced ordinary small FIX Tx end to end:
Zfix TxFrame -> WireTx -> ZfixNet -> Ztcp -> ZiTx -> Zutcp TxBacking -> Zpkt UMEM
descriptor. Final registered payload passes without transport copying. Reserved
FIX envelope prefix is not compacted. CQ and cumulative TCP ACK are independent
leases and must remain so.

Remaining gap:

- `ZfixTxMsg.cc::TxFrame::grow` uses `ZiIOBuf::ensure`; plugin growth moves to
  heap/unregistered backing. `Zutcp::sendAdmitted` rejects unregistered backing
  and any whole original larger than dataMPS. Plain `WireGeometry.size=0` does
  not segment a complete large FIX frame.
- Removing the size check or splitting arbitrary offsets in one contiguous
  registered original is unsafe: per-packet header reserves overwrite earlier
  payload. Whole-original admission is an existing user contract.
- Arbitrary large-frame zero-copy needs serialization directly into packet-sized
  registered segments with per-segment headroom, preserving whole-FIX admission
  and completion. Early explicit rejection alone does not meet this expectation.
- A read-only follow-up traced the hard dependency: `Fmt::FrameWriter`/`Fmt::Sink`
  require one contiguous growable span; `TxBody::emit` copies body history into
  the final `TxFrame`; `WireTx` then passes one buffer, while Zutcp admits only
  an entire registered original at or below MPS. Supporting arbitrary large
  frames without a copy requires segmented framing plus grouped transport
  admission/completion/recovery. The current performance plan expressly
  forbids a segmentation redesign. This is an unresolved scope limitation,
  not an externally proven veth driver limitation or a reason to relax the
  native size check. A separate dependency proposal is required if large-frame
  zero-copy becomes mandatory.
- Do not delete legitimate FIX history/replay, WireQueue accounting, ZiTxQueue
  partial-write state, TCP recovery ranges, or the independent kernel/peer
  leases as “duplicate state”. Deferred `outputDone` is necessary because the
  caller advances its cursor after flush returns; making it inline is unsafe.

### Benchmark does not yet exercise the requested full stack

- `zutcp/bench/zutcpbench.cc` uses direct Zi with its own FIX codec, not the actual
  Zfix/Ztcp stack. `Cxn::offer` (~398) formats into a stack array then memcpy's
  into output. Fixing the staging copy is straightforward, but does not make this
  a full-stack benchmark.
- Existing `zfix/itest/tcp_test` (`transport_test.cc`) is a real plain TCP fixture,
  currently kernel localhost. `session_tcp_test` covers managed sequence/recovery.
  Extend a suitable plain fixture for the native plugin and opposite veth
  addresses/four combinations; do not run TLS.
- Before perf, verify real production-stack payload identity, refusal/retry,
  completion/ACK/CQ order, retained/replayed data, and teardown. Include frame
  sizes below/at/above MPS and allocation capacity to expose the large-frame gap.
- Read-only benchmark design recommends a new plain managed FIX binary under
  `zfix/bench`, built after Zfix, retaining the existing direct-Zi benchmark as
  a separate diagnostic. Reuse the private-veth runner's four selectors and
  CLI/result/sample schema, but instantiate `Zfix::Client`/`Server` with
  `Zfix::TCP` on both sides, and install the plugin before hub/allocator setup.
  The managed fixture must handle admission/Ready, Tx history and replay,
  application IDs, exact responses, Logout/close and owner/provider drain.
  This changes application work, so all four cases need a fresh baseline.
  The runner must classify mixed cases as comparison rows, freeze app-owner
  CPU placement, and extend analysis for control traffic, p99.9 and each
  connection. No implementation of this benchmark exists yet.

## Plan/review artifacts and build environments

- `zutcp_perf.md`: current plan, including Phase 0 and latest user constraints.
  Reconcile it with completed repairs/new findings before claiming final review.
- `review_context/zutcp-stack-audit/contract.md`: five-module audit contract.
- `review_context/zutcp-perf-brainstorm/`: hypothesis versions and review synthesis.
  Earlier seven fresh reviewers covered comprehension, design, measurement,
  scope, feasibility, and document completeness; later user changes added this
  actual architecture repair gate.
- Read-only stack reviewer conversations: `/root/stack_rx_review`,
  `/root/stack_tx_review`, `/root/stack_wake_review` (all finished).
- Separate optimized PG source tree:
  `/home/ubuntu/rebuild-evidence/zutcp-oq7-reader-pg-clean/pg/source`.
- Separate plain release source tree:
  `/home/ubuntu/rebuild-evidence/zutcp-oq7-reader-final/release/source`.
  Both are stale relative to current repairs. Do not use their historical results
  to claim current behavior or performance.

Next agent should run the two focused correctness tests first, then continue the
outstanding Phase 0 repairs. Do not proceed to comparative performance testing
until the architecture gate is genuinely satisfied and limitations are explicit.

## 2026-11-14 continuation: optimized Clang alignment checks

The preceding handoff text describes an earlier point in this work. The current
tree is configured by `./z.config -L -p` with `clang++ -O3 -g -DNDEBUG -pg` and
no ASan/LSan flags (`config.status --config` captured in this evidence folder).
The necessary library closure was rebuilt in dependency order; no GCC/MinGW/ARM
builds or TLS tests were run. Ztls/Zdbus libraries were linked only because
Zfix hard-links them. Build and test logs are under
`review_context/zutcp-stack-audit/`.

- `Zi::RxStream::extractShared` is an opt-in shared split for coalesced frames.
  `Zi::RxSlice` keeps the original buffer alive, uses a stable heap allocator,
  and detaches on growth. The ordinary extraction policy is retained. Zfix
  plain native links opt in through `Zfix::RxFramer`; TLS retains ordinary
  framing. Refusal, repeated splits, pointer identity, growth, and off-thread
  source return are covered by new Zi/Zfix tests.
- Plain Zfix links set a finite Ztcp ingress cap from FIX read-ahead/frame
  limits. Ztcp keeps a physical receive armed below its high watermark, parks
  at the bound, and resumes after app-owner consumption. A publish/recheck
  handshake handles concurrent drain versus park. Its focused loop test holds
  100 requests, checks parking and bounded queued bytes, then resumes and
  receives all replies. Connection replacement disables stale rearming.
- The optimized checks after these changes passed: Zi RxStream (19 test
  scopes), Ztcp loop (3 scopes), focused Zfix link/framer/managed (36 cases),
  six plain Zfix integration programs (130 cases), XDP packet test (2 cases),
  Zutcp application fixture (4 cases), and five native Zutcp drivers (108
  cases). The latter ran through private veth/namespace fixtures. An earlier
  optimized pass covered the other Zpkt, Zutcp, Zi and Zfix focused tests;
  rerun any that need fresh source identity before final acceptance.

These are correctness checks, not throughput or latency parity. The veth
AF_XDP mode reports `copy`; generic Tx still requires AF_XDP progress kicks.
Arbitrary FIX frames larger than one native MPS remain outside the permitted
segmentation design and cannot be claimed as application-to-veth zero-copy.
A managed Zfix benchmark now exists in `zfix/bench/zfixbench.cc`, with typed
FIX request/response sessions, separate configurable app-owner CPU placement,
paced bursts, and an independent capture checker at `zfix/bench/check-wire.py`.
Its target-only optimized Clang build and `--selftest` pass. All four private
veth backend selectors passed small functional `exact=1` smoke cases. Captured
kernel and native bridge cases each passed the managed checker with 14 FIX
frames and 12 business messages per direction. Evidence is in
`review_context/zutcp-stack-audit/benchmark-smoke/`. The existing fixture does
not automatically invoke the managed checker. A follow-up fixture change now
records per-role app-owner CPU placement and classifies mixed backend rows as
comparisons for non-check runs. A four-selector `check` pilot with disjoint
physical/app CPUs passed exact managed exchange on direct veth. Both mixed
backend captures passed the managed checker, with zero capture drops. These
additional artifacts are under `review_context/zutcp-stack-audit/`.
The managed corpus differs from the direct-Zi corpus, so their rates are not a
same-application comparison. No accepted four-way comparative performance
result exists yet.

### Managed FIX profiling pilot (diagnostic only)

The first same-application four-selector IPv4 ping-pong run used 10,000 measured
orders after 1,000 warmup messages, one connection, pipeline 1, 4,096 native
frames, and disjoint physical/app-owner CPU assignments on the eight available
CPUs. It used this `-pg` build and no capture; it is a directional diagnosis,
not an acceptance repetition. In selector order kernel, native-client,
native-server, native, the observed request rates were about 15.9k, 11.9k,
10.4k, 9.5k/s, with medians about 61, 81, 92, 103 us. All roles reported
`exact=1`. Artifacts are in `managed-pg-pingpong-1/`.

Increasing scheduler spin from 1,000 to 1,000,000 did not produce the desired
no-switch active interval. The native/native pilot became markedly slower and
reported many involuntary switches. Two endpoints each run physical and
separate app-owner threads on an eight-CPU host, so this placement is not a
valid zero-switch acceptance setup. A co-located owner mode is being tested as
an architectural diagnostic. The `-pg` instrumentation and single short run
also preclude a parity conclusion; fresh uninstrumented repetitions are needed.

A co-located-owner diagnostic (`BENCH_APP_COLOCATE=1`) uses only the physical
Rx/Tx owner threads for managed application work. It passed four small veth
functional cases and a 10,000-message four-selector profiling pilot. It still
did not meet zero context switches. A separate `strace -f -c` check of 1,100
native/native messages (including warmup) recorded about 2,220 AF_XDP
`sendto` calls and 18,000–20,000 futex calls per endpoint, whereas generic
veth AF_XDP mode remained `copy`. These counts include startup and shutdown;
they are diagnostic evidence of active-path work, not isolated sustained-only
counts. Artifacts are in `managed-pg-coloc-spin1m/`,
`managed-syscall-trace/`, and `managed-syscall-trace-nowake/`.

`Zutcp::Stack::sendPacket()` was changed to enqueue its first CQ poll without
waking the Tx owner already executing that function. Focused native stack/app
checks pass; the full native suite passed 108 cases and independent Linux-peer
interop passed 36 cases after the edit. Single `-pg` timing rows
before/after varied in both directions, so this change has no measured speedup
claim. The avoidable same-owner wake at this call site is removed by
construction; aggregate futex counts remain high due other scheduler work.

### 2026-11-14 later profiling and build switch

`perf record` on a managed native endpoint with this `-pg` build attributed
about 75% of CPU samples to libc `__mcount_internal`. This makes the previous
`-pg` timing and hotspot rank unsuitable as a performance baseline. The tree
was reconfigured to Clang `-O3 -g -DNDEBUG`, without `-pg` or sanitizers;
`review_context/zutcp-stack-audit/config-plain-release.txt` is the flag
readback. Only the required library closure is being rebuilt, with eight jobs
at most and no unrelated module/test builds. Fresh plain-release results will
replace the profiled pilot for bottleneck decisions.

Two deferred callbacks in `Zutcp::Connection` now use a Tx-owner queue post
without waking that already-running owner: full-buffer `txDequeued()` credit
return and reentrant `sendMx()` continuation. Their generation guards and
after-turn ordering remain. The controlled `ZutcpDataTest` scheduler now queues
this post explicitly; its 81 scopes passed. Live native app/Mx tests passed
76 cases, and the full native suite passed 108 cases. In matching small
`strace -f -c` diagnostics, native futex calls fell from 20,108/20,330 to
19,363/19,367 for client/server across 1,100 requests. Three short four-way
`-pg` comparison groups were noisy and do not establish a throughput or latency
win. Their artifacts are labeled `managed-pg-txpost-*`.

A proposed extra XDP kick guard was measured and reverted: sendto count stayed
about one call per submitted packet. The restored Zpkt source and library match
the prior verified behavior. Kernel generic copy-mode Tx still needs the
AF_XDP progress kick.

### 2026-11-14 uninstrumented Clang release pilot

The necessary library closure was target-cleaned and rebuilt under Clang
`-march=x86-64-v2 -O3 -g -DNDEBUG`, without `-pg`, ASan or LSan, following
`REBUILD.md` with the user's five-module scope and optimized-build override.
The source library order was `zu zm zt ze zf zi zpkt zutcp ztcp zdbus ztls
zfix`; Zdbus and Ztls libraries are only Zfix link dependencies. No unrelated
module or TLS test was rebuilt. Build logs are `build-*-plain-release.log` and
configuration readback is `config-plain-release.txt`. `libZutcp` has no
dynamic `mcount` symbol. The independent kernel-peer suite passed 36 cases.

The managed FIX corpus now uses typed representative fields for the direct
order/execution, market-data snapshot and incremental-update records. The
`zfixbench` target-only optimized build and selftest pass; the capture checker
passed three 10-message kernel-veth corpora with exact content, counts,
checksums and zero capture drops. The managed session is the common
application used in all four backend rows.

Plain-release IPv4 direct-veth pilots used 1,000 warmup and 10,000 measured
messages per connection, co-located application owners, 1,000 spin count,
no capture, and all four selectors. Every role reported `exact=1`. The
ping-pong rate for kernel/native-client/native-server/native was respectively
about 23.5/22.6/21.8/42.1k requests/s for orders, 23.1/22.9/22.9/45.8k
for market data, and 23.5/23.2/22.7/41.9k for updates. These are single
short pilots, not acceptance evidence.

Loaded pilots show a large gap. For order pipeline, the same selector order
gave 149.1/85.4/84.6/70.4k requests/s, with p99 336/498/412/524 us.
Order sustained gave 151.9/85.1/85.5/79.1k with p99 1137/1750/1716/1845
us. Market-data and update rows show similar loaded gaps; burst rows near the
60k offered rate have comparable throughput but higher native p99. All raw
rows are in `managed-release-pingpong-pilot/` and
`managed-release-loaded-pilot/`. This fails the target in its current state.

An uninstrumented 400,000-request native/native order-sustained `perf` sample
found roughly 11-13% of endpoint CPU samples in
`Zpkt::InstanceData::replenish`, 6-7% in `receiveQueue`, and substantial
`ZmScheduler` work. Reports and raw samples are in
`managed-release-perf-native/` and `managed-release-perf-{client,server}-report.txt`.
An experiment skipping empty-pass replenishment and short-circuiting a full
fill queue passed focused XDP tests but did not improve the paired loaded
pilot; it was reverted and the plain-release Zpkt library rebuilt. Evidence
is `managed-release-replenish-pilot/` and the corresponding build/test logs.
The current source and library retain the established receive loop.

Final work remains: diagnose and reduce the loaded native gap without losing
correctness, verify release correctness after final changes, and run the
frozen 96-row, repeated, interleaved acceptance campaign with scaling and
latency statistics. The generic veth AF_XDP copy mode and required Tx kicks
remain explicit limits on the strict zero-syscall/driver-zero-copy claim.

An experimental `BENCH_RX_QUANTUM` override enabled a four-selector order
pilot at 32. It did not
close the loaded gap: pipeline kernel/native-client/native-server/native rates
were 111.6/79.1/76.5/61.4k requests/s; sustained rates were
149.1/75.9/81.9/77.9k. The larger quantum was not adopted as the default.
The override was reverted. Artifacts are in `managed-release-quantum32-pilot/`.

The restored plain-release library passed the five native driver corpus: 30
cases in the general fixture, six in the repository IP fixture, and 72 in the
repository Mx fixture (108 total). An initial attempt that supplied fixture
flags without the IP/Mx setup scripts failed; its log was retained and the
correct fixtures passed. Release logs are `run-zutcp-plain-release-native.log`,
`run-zutcp-plain-release-ip-correct.log`, and
`run-zutcp-plain-release-mx-correct.log`.

Another measured experiment batched XDP Rx descriptor retirement, preserving
unread descriptors across a wake. A focused wraparound/partial-commit ring
test and privileged packet/wake tests passed, but the loaded four-selector
pilot was flat or slower. It was reverted and the XDP library rebuilt;
`managed-release-batchrx-pilot/` and `build-zpkt-restore-after-batchrx-release.log`
retain the evidence. The current source and release library have the original
single-descriptor Rx-ring loop.

An experimental scheduler `ll(true)` setting was applied equally to all four
selectors. Its order pipeline pilot reduced the kernel rate to 113.4k/s and
native/native failed exact delivery after 12,115 received messages. It did
not satisfy the no-context-switch target: the failing client still reported
3,976 voluntary switches. The setting was reverted; the benchmark again uses
its original `ll(false)` configuration. The failed diagnostic run is retained
under `managed-release-schedll-pilot/`.

### 2026-11-14 mixed-path release profiling and syscall counts

An additional uninstrumented release `perf record` run covered kernel/kernel,
native/client, and native/server with the same 400,000-request managed order
workload; `managed-release-perf-mixed/` contains per-role samples. In each
mixed row, the native endpoint accumulated about 34-38 billion sampled cycles,
versus about 14-19 billion for its kernel peer. Native endpoint sample share
was roughly 24-26% Zpkt, 19-20% Zutcp, 15% Zm scheduler, and 19-21% kernel.
Samples include idle spinning and are not a per-packet instruction accounting.
The comparable kernel roles spent roughly half their samples in the kernel,
with no Zpkt/Zutcp cost. This suggests the generic-copy XDP transport and
owner scheduling together are large enough to explain the loaded rate gap;
removing one small helper call cannot plausibly close it.

A separate low-overhead `perf stat` run over all four sustained order selectors
recorded process-wide syscall and context-switch events, with exact delivery
in every row (`managed-release-stat-fourway/`). Over 400,000 measured plus
4,000 warmup requests per role, each kernel endpoint entered `sendto` about
404,008 times; each native endpoint did so about 808,000 times. Native/native
client and server respectively recorded 808,415/808,319 `sendto` entries,
258,934/292,562 futex entries, and 94,573/104,077 context switches. The
counts include startup and teardown but are dominated by the sustained work.
The generic AF_XDP copy path on veth requires Tx progress kicks; this measured
path leaves substantial room to reduce syscalls and context switches.

The current optimized build's privileged XDP packet test again reports
`AF_XDP mode=copy` on veth (`run-zpkt-mode-current.log`, two cases passed).
The local Linux `xsk.c` implements generic Tx progress in
`xsk_generic_xmit()` reached through the AF_XDP sendmsg/poll paths. This is
consistent with the measured `sendto` entries; a syscall can process a batch,
so the measurement is not a one-syscall-per-packet lower bound. Upstream Linux
v7.0 `veth.c` advertises XDP basic/redirect/transmit features but not
`NETDEV_XDP_ACT_XSK`; its `ndo_bpf` rejects `XDP_SETUP_XSK_POOL`. In
`xsk_buff_pool.c`, zero-copy setup requires that feature and command, then
falls back to copy mode unless zero-copy is forced. Sources:
`https://raw.githubusercontent.com/torvalds/linux/v7.0/drivers/net/veth.c`,
`https://raw.githubusercontent.com/torvalds/linux/v7.0/net/xdp/xsk_buff_pool.c`,
and `https://raw.githubusercontent.com/torvalds/linux/v7.0/net/xdp/xsk.c`.
`veth` is a virtual Ethernet pair, not the `lo` loopback device. The required
veth fixture on this host reports copy mode. Eliminating all progress calls
in Zutcp/Zpkt without another progress mechanism would stall generic Tx;
batching can still reduce their frequency. This kernel/driver limit does not
block further throughput, latency, handoff, copy or syscall tuning. Driver
AF_XDP zero-copy requires a supporting interface and is a separate validation
target. Throughput and latency parity remain unproven; the loaded pilots fail.

### 2026-11-14 deferred generic Tx kick candidate

The user clarified that driver zero-copy and syscall-less sustained Rx/Tx are
goals to maximize, not gates that block performance tuning. The goal status
was resumed. The same veth path remains the fair kernel/native comparison.

A focused `perf record` of native `sendto` call stacks attributed 26,460 of
26,474 client calls to `Zpkt::Instance::send()` and none to CQ service over a
short 12,000-message order run. The candidate defers the XDP kick for
Zutcp-owned submissions only. Ordinary `Zpkt::Instance::send()` remains
immediate; `sendDeferred()` requires prompt Tx-owner `pollTx()` service.
`Zutcp::Stack` coalesces an immediate same-owner service post independent of
the CQ retry timer and flushes a pending deferred batch before close.

In the first four-selector 400,000-request sustained order comparison, every
role delivered exactly. Native/client `sendto` entries fell from 808,249 to
124,509; native/server fell from 808,291 to 122,314. Native/native client and
server fell from 808,415/808,319 to 208,714/126,176. Kernel controls remained
at 404,008 per endpoint. Native/native rate rose from 72.3k to 79.8k/s and
p99 fell from 1969 to 1834 us; native-client rate rose from 85.6k to 91.9k/s
and p99 fell from 1669 to 1575 us. Native-server was roughly flat/slightly
lower. These are single diagnostic comparisons, not acceptance. Raw counters
and application results are in `managed-release-stat-fourway/` and
`managed-deferkick-stat-fourway/`.

One full native run of the first candidate failed the IPv4 TFO response-loss
fixture because its netem rule saw no matching packet; other general cases
passed. A fresh isolated run and four further isolated TFO repetitions passed.
This possible timing flake remains a correctness risk. The public XDP API was
then refined to keep the original two-argument `send()` symbol and use the
named `sendDeferred()` method. The required optimized Clang libraries and
affected test/benchmark targets rebuilt. The full native suite for this final
API form is running; low-load latency and independent-peer checks are pending.

The full native suite for unconditional deferral subsequently passed 108
cases, but its 10,000-message ping-pong pilot regressed native/native from
about 42-46k to 29-30k requests/s and raised p99. That policy was rejected.
A threshold of four outstanding data packets restored low-load results but
barely reduced sustained `sendto` calls and lowered loaded native/native
throughput; it was also rejected. These results are in
`managed-named-defer-pingpong-pilot/`,
`managed-selective-defer-pingpong-pilot/`, and
`managed-selective-defer-stat-fourway/`.

The current candidate defers only a data submission while a Tx-owner CQ
service callback is **already queued**. The first packet and every control
packet kick immediately; the queued callback polls CQ and kicks any remaining
published descriptors. This removes the extra callback from ping-pong and
does not depend on a guessed outstanding threshold. The first all-workload
IPv4 ping-pong pilot has exact delivery and near-baseline rates, with
individual tail metrics still noisy. In one 400,000-request sustained order
comparison, native/client `sendto` fell from 808,249 to 483,266 and
native/server from 808,291 to 483,109. Native/native client/server fell from
808,415/808,319 to 523,215/506,667, while its rate rose from 72.3k to
78.3k/s and p99 fell from 1969 to 1927 us. Kernel controls remained at
404,008 `sendto` per role. Raw results are in
`managed-queuedkick-pingpong-pilot/` and
`managed-queuedkick-stat-fourway/`. This is a single diagnostic group, not
an acceptance claim. The current candidate passed all 108 native cases (30
general, six IP, 72 Mx) and all 36 independent Linux peer cases. Logs are
`test-native-queuedkick-{general,ip,mx}.log` and
`test-zutcp-interop-queuedkick-release.log`.

### 2026-11-14 queued control packet pilot

An extension shares that already queued Tx service callback with control
packets as well as data packets; the first submission still kicks immediately.
The optimized Clang Zutcp library and `zfixbench` target were rebuilt without
sanitizers or `-pg`. An unrelated stale ASan object caused an attempted broad
`zfix/bench` make to fail; the scoped `zfixbench` target linked successfully.
All three 10,000-message native/native ping-pong pilots delivered exactly.
The four-selector runs remained near earlier ping-pong rates, with mixed tail
changes across workloads. The single 400,000-request native/native sustained
order run delivered exactly and improved from 78.3k to 84.7k requests/s, with
p99 1927 to 1845 us. Client/server `sendto` entries fell from 523,215/506,667
to 122,327/128,444. These are diagnostic single runs, not acceptance.
Raw results are in `managed-allqueuedkick-{pingpong-pilot,fourway-pingpong,stat-native}/`.
The candidate passed all 108 native cases and all 36 independent Linux peer
cases (`test-native-allqueuedkick-release.log` and
`test-zutcp-interop-allqueuedkick-release.log`).

A subsequent XDP FILL-ring publication experiment batched the existing
64-frame replenish pass into one commit. Focused ring, instance, packet and
wake checks passed, and all four loaded order selectors delivered exactly.
It did not consistently improve performance: under the same control-packet
policy, the native/native loaded row fell from 84.1k to 80.2k requests/s and
p99 rose from 1765 to 1823 us. The experiment was reverted and the optimized
XDP library rebuilt. Evidence is `managed-fillbatch-*` and
`managed-allqueuedkick-stat-fourway/`.

Five native/native order ping-pong repeats each with and without FILL batching
both showed two isolated approximately 200 ms maximum-latency stalls. This
outlier predates and is independent of the FILL change. The control-packet
deferral policy is being compared with data-only deferral to locate it.

### 2026-11-14 deferred ACK input race

Direct-veth native/native order ping-pong repeats showed 200 ms maxima under
both data-only and control-packet deferral policies. The data-only policy was
restored. Bridge captures showed the server send a pure ACK then a data packet
with the same ACK. The client sent no response to the first data copy, and the
server retransmitted it about 200 ms later. Veth counters were zero-drop, and
temporary `XDP_STATISTICS` instrumentation reported zero `rx_dropped`,
`rx_ring_full`, `rx_fill_ring_empty_descs`, and invalid descriptors in every
captured run. Temporary Rx sequence tracing showed the original data copy did
reach the userspace receive loop. The diagnostic instrumentation was removed
and Zpkt rebuilt.

The transport cause was `deferAcceptedACK()`: while a pure ACK with a future
ACK number awaited Tx-owner validation, `m_rxTFOPending` silently discarded a
following data packet. A gated branch trace logged this exact discard in the
200 ms runs. Zutcp now retains up to eight such datagrams in an Rx-owned FIFO,
replays them in arrival order after ACK or handshake validation, and releases
them on reset. Overflow requests an ACK so TCP can recover. Focused tests cover
ACK-then-data replay, the eight-packet bound, and reset/generation cleanup.
Ten direct-veth native/native order repeats after the fix delivered exactly,
with no 200 ms maximum; the largest maximum was about 1 ms. The prior data-only
build had three 200 ms maxima in ten repeats. A single four-selector loaded
order diagnostic group delivered exactly, with native/native 77.7k requests/s
versus 78.3k for the pre-fix queued-kick group; mixed rows varied. The complete
108-case native and 36-case Linux peer suites passed. A further ten-run bridge
capture after the fix had no 200 ms maximum; its largest maximum was 3.6 ms.
The control-packet batching policy is being retested on this repaired path.
Evidence lives in
`managed-dataonly-*`, `managed-deferredackqueue-*`, and the corresponding build
and test logs under `review_context/zutcp-stack-audit/`.

### 2026-11-14 final queued Tx policy selection

After the deferred-ACK input race repair, one binary alternated data-only and
control-sharing Tx policies in ten paired IPv4 order ping-pong groups and five
paired sustained order groups. Both policies had exact delivery and no 200 ms
stall in the ping-pong groups. Their normalized ping-pong rates were similar;
control sharing had lower native/kernel p99 in seven of ten groups. In the
400,000-request sustained groups, control sharing improved native/kernel rate
and normalized p99 in all five pairs. Median normalized native/native rate
rose from 0.598 to 0.634, while normalized p99 fell from 1.578 to 1.390.
Median client `sendto` entries fell from 520,620 to 127,141. These are
diagnostic policy comparisons, not full workload acceptance. Raw results are
`managed-abpolicy-pingpong/` and `managed-abpolicy-loaded/`. The diagnostic
runtime switch was removed; the selected policy shares an already queued Tx
service callback with both data and control submissions while the first
submission kicks immediately.

### 2026-11-14 cumulative ACK hold and timer evaluation

Zutcp now keeps one mutable cumulative ACK frontier. For ordinary accepted
in-order data it holds a pure ACK for a configurable timeout, trying data/FIN
first so app Tx carries the latest ACK and window. Duplicate, reordered,
refused, FIN/SYN, ECN control, and reopened-window paths request immediate
ACKs. A later receive that advances the frontier during an urgent owner
handoff is reposted after that handoff. Accepted ACK-bearing output clears the
pending state while retaining the timer epoch. The default is 25 ms, configurable with
`HubParams::ackHoldTimeout` or `StackConfig::ackHoldTimeout`; zero disables
holding. `zfixbench` reads `BENCH_ACK_HOLD_US` once at startup. To avoid a
stretched ACK on sustained one-way traffic, a new cumulative frontier at
least two locally advertised MSS beyond the last accepted ACK is sent promptly;
the Tx flush still tries app data first.

The first 50 us attempt did not reduce pure ACKs because application window
growth requested an immediate ACK before response data was queued. The receive
path now publishes accepted bytes before app delivery and folds ordinary window growth into the pending
ACK. A 10,000-measured-request bridge capture with the 25 ms default had
11,002 data packets and 1/2 pure ACKs to client/server; a matched disabled
run had 11,002 data and about 11,003 pure ACKs per direction. Both delivered
exactly. The ping-pong rate and median latency were worse in these single
runs (18.97k/s and 52.1 us with hold, versus 26.18k/s and 36.2 us with zero),
so packet reduction is not claimed as a latency win. The 108 native and 36
Linux-peer cases passed before the final two-MSS guard; the focused ACK timer,
coalescing-race, and byte-bound tests pass after it. Raw evidence is
`managed-ackhold25ms-*`, `test-zutcp-ackhold25ms-*`, and the corresponding
build logs in `review_context/zutcp-stack-audit/`.

`ZmScheduler` has one intrusive red-black timer tree and embedded timer nodes;
ACK updates with the same first deadline do not reinsert a node. A piggybacked
ACK originally inserted once and canceled once. In a 100,000-request native profile,
scheduler timer add, cancel, and timer-thread symbols comprised about 2.3% of
sampled user cycles, while three XDP receive symbols comprised about 50%.
The matched 10,000-request syscall trace counted native/kernel `sendto`
22,063/22,040, `recvfrom` 14/44,010, futex 90,968/46,813, and context switches
70,211/68,652. A separate total-syscall trace counted native/kernel
181,442/310,489, with context switches 69,747/68,510. These whole-fixture
counts include both endpoints and the harness. Native futex samples include
roughly 22,000 timer-thread waits and 22,000 scheduler semaphore posts,
consistent with one ACK-timer wake cycle per data packet. The tree itself is
not a compelling replacement target.

The receive-path hold timer was subsequently retained across accepted ACKs and
reused for later cumulative ACKs until its deadline expired. In a matched
10,000-request bridge trace, native whole-fixture syscalls fell from 181,442
to 136,666, futex entries from 90,968 to 46,999, and context switches from
69,747 to 47,428. `sendto` stayed near 22,065. A bridge capture still showed
11,002 data packets and only two pure ACKs per direction. Five matched
direct-veth ping-pong groups with application threads colocated on I/O CPUs
had median native 25 ms hold rate of 24.1k/s and p50 of 40.5 us, versus
kernel 22.7k/s and 42.8 us. Native with holding disabled reached 42.3k/s
and 22.1 us. These results motivate further investigation of the held-ACK
data path. Evidence is `syscalls-ackepoch-native.csv`,
`managed-ackepoch-capture/`, and `ackepoch-direct-*`.

The receive Tx handoff was then changed to defer timer setup until the final
ACK request, after synchronous application delivery can enqueue a response
that carries the ACK. The focused data test passed. Three exact direct-veth
10,000-request groups with the same colocated CPU setting delivered
24.4–24.8k/s and p50 39.4–39.5 us. This is a small improvement; it does not
explain the much faster disabled-hold path. Evidence is `acklazy-direct-*`.

Matched bridge captures with 5,000 measured and 100 warmup ping-pong requests
had 5,102 data packets in each direction for both kernel and native, one SYN
and one FIN each, and no RST or zero-window packets. With ACK hold enabled,
native had 1/2 pure ACKs toward client/server versus kernel 2/3. In the
four-connection pipeline-8 capture with 5,000 measured requests per connection,
both backends had 20,408 data packets, four SYNs and four FINs in each direction,
no RST or zero-window packets; native pure ACKs were 256/227 toward
client/server versus kernel 164/183. Thus no excess non-ACK control packets
were observed in these rows. Evidence is `acklazy-bridge-kernel/`,
`acklazy-bridge-25000/`, and `acklazy-pipeline-bridge-control/`.

Spin sensitivity located a separate low-load delay. A diagnostic 10,000-request
direct-veth native/native run at scheduler/XDP spin 1,000 entered `epoll_wait`
22,413 times, with 47,205 context switches, 22,048 `sendto` entries and
22.6k requests/s. At spin 20,000, `epoll_wait` fell to three and context
switches to 1,671, while `sendto` remained 22,048; rate rose to 58.1k/s.
Uninstrumented four-selector groups at spin 20,000 put native/native ping-pong
at 57.5k/s versus kernel 23.1k/s, but the four-connection pipeline-8 row was
still 116.4k/s versus kernel 145.5k/s, with native p50 274 us versus kernel
218 us. A flat loaded native profile sampled 3,466 user cycles and placed
9.8% in XDP replenishment, 5.7% in XDP receiveQueue, and 3.1% in XDP rx;
these are sampled fractions across both endpoints and include active spinning.
The large spin setting is diagnostic; CPU cost and broader workloads remain
unresolved. Evidence is `acklazy-stat-*`, `acklazy-four-plain-spin-*`,
`acklazy-pipeline-spin-*`, and `perf-acklazy-loaded-flat.data`.

After the two-MSS guard, the focused `ZutcpDataTest` and all 36 independent
Linux-peer cases passed. A full native rerun passed 107/108 cases; the lone
mapped IPv6 lost-window checker expected a third persist probe, while its
capture showed a valid replacement opening advertisement just before that
probe deadline. Two isolated reruns of that exact fixture passed. A subsequent
72-case Mx rerun hit a different intermittent admission timing assertion in
case 4. The complete 108-case run immediately before the two-MSS guard had
passed; the final 108-case gate is therefore not claimed green. Logs are
`test-zutcp-ackhold25ms-bytebound-*` and
`isolated-lost-window-v6-bytebound-*`.

### 2026-11-14 dedicated sender reassessment

The subsequent user direction requires a dedicated Zpkt Tx sender configured by
`Params::txThread`, passed through `Zutcp::StackParams`. This supersedes the
plan's earlier no-new-worker restriction. The worker reads mapped rings and
calls sendto; the Tx owner still publishes descriptors and retires completions.
The old sendDeferred policy has been removed. Latest optimized unit checks:
Zutcp 243 tests and Zpkt nine tests passed; privileged packet and veth loop checks
passed. A short raw Zi FIX-corpus benchmark (zutcpbench, not managed zfixbench)
measured native/native at 110k/105k requests/s for IPv4/IPv6 versus kernel
217k/217k, four connections/pipeline eight. These two-selector diagnostics do
not establish plan acceptance or the managed FIX result.

Sender exit now posts a Tx-owner continuation, but kernel retirement still
uses queue retries, and join after txExited can wait for callback/thread epilogue.
Full deterministic shutdown remains unresolved. Review found a duplicate
continuation when initial stopTx observes sender exit before the queued callback;
senderStopped now ignores callbacks unless m_senderStopping is set. Notification
rearming now uses ZmAtomic::xch(0), ordering the clear before ring inspection.

Runtime /proc inspection proved the default sender inherits the pinned Rx CPU
(client CPU0/server CPU2). Empty ZmThreadParams::cpuset does not reset inherited
affinity. Managed zfixbench now accepts BENCH_CLIENT_XDP_TX_CPU and
BENCH_SERVER_XDP_TX_CPU once at initialization, validates allowed CPUs, passes
explicit placement through StackParams, and reports scheduler/sender counts.
Separate-core comparison consumes extra native CPU cores and must be labeled.
Evidence/specification is review_context/zutcp-stack-audit/txthread-current/.
An accidentally overlapping initial timing/trace series is retained but excluded
from comparative evidence. Serial affinity comparisons are pending.

Another reviewed candidate is to measure sendto progress with the shared consumer
cursor: current occupancy comparison can report no progress while the producer
refills descriptors. No production change for that candidate has been made yet.

### 2026-11-15 sender affinity diagnostic results

The repaired current binary completed three serial four-selector groups each
for order ping-pong and four-connection pipeline eight, both with inherited
sender affinity and with explicit client CPU4/server CPU5. All 48 client runs
reported exact delivery. Common scheduler/XDP spin was 20000 and application
owners were colocated with I/O owners. The alternating replay and all raw data
are under txthread-current/affinity-*; affinity-summary.csv records medians and
worst maxima. These short development groups are not statistical acceptance.

Median native/native ping-pong rate rose from 2.57k to 27.13k requests/s; p50
fell from 361us to 36.2us. The separate-core kernel controls had 23.11k/s and
42.5us. Mixed client/server plugin rates were 24.78k/26.00k with separate
sender cores, versus 4.59k/4.51k with inherited affinity. This confirms the
inherited Rx affinity is a major low-load problem at this spin setting.

Pipeline remains below parity. Separate-core median kernel rate was 142.68k/s,
versus native-client 114.16k, native-server 111.77k and native/native 92.96k.
Corresponding p50 values were 221, 279, 285 and 342us. Native/native inherited
placement had 62.89k/s and 505us. Extra cores are explicitly part of this
configuration; the result does not demonstrate equal-core superiority.
No production affinity default has been silently changed. A serial perf-stat
four-selector group with explicit sender CPUs follows these plain runs.

The subsequent serial perf-stat group completed all four selectors exactly,
400000 measured requests plus 4000 warmup per endpoint, pipeline32. Native/native
client/server sendto counts were 117812/110635 versus kernel 404008/404008;
futex counts were 621551/503434 versus 170718/164016; context switches were
184040/177621 versus 65770/68743. These whole-process diagnostic counts include
setup and teardown. Native-client and native-server endpoints used 74048 and
78515 sendto calls respectively. Reduced kick frequency has not removed the
notification/scheduling cost: attribution of native futex/park activity and
consumer-cursor progress detection are the next supported investigation.
The privileged packet check and focused Runtime/Ring tests passed after the
notification/duplicate-continuation fixes. These checks do not deterministically
exercise the identified race interleavings. Full correctness/IPv6 and acceptance
coverage remain outstanding. Source/diff/build hashes and build logs are retained.

### 2026-11-15 sender progress and scheduler spin investigation

Zpkt now compares the mapped consumer cursor before/after sendto, replacing
occupancy as its progress test. Concurrent publication can keep occupancy flat
while kernel consumption advances; the former condition prematurely returned
the sender to its semaphore. The new mapped-ring regression verifies equal
occupancy with advancing consumption across uint32 wrap, and producer-only
publication with no consumption. Ring and privileged packet tests passed.
Three four-selector groups each for pingpong and pipeline (same explicit sender
CPU4/5 and spin20000 settings as above) all delivered exactly, 24 runs. Native
pingpong median remained 27.09k/s versus kernel22.85k; pipeline native91.07k
versus kernel139.61k. This corrects progress detection; no speedup is claimed.
Evidence: review_context/zutcp-stack-audit/sender-progress/.

A prior-candidate client futex call-chain trace attributes approximately41% of
recorded events to sem_post from Zpkt send and41% to sem_wait in serveTx. It
lost367 samples/19 chunks and strongly perturbed execution, so these shares
are diagnostic rather than precise production frequency estimates.
The scheduler does spin on ZmRing: work()->ring.shift()->Blocker::wait() polls
for the configured20000 iterations before FUTEX_WAIT. However ll(false) marks
Waiting BEFORE spinning, so a producer calls FUTEX_WAKE even when the reader
is still spinning. This is not a syscall-free spin/park handshake. ll(true)
bypasses that blocker path; previous ll(true) evidence includes a delivery
failure and does not justify enabling it globally. No foundation edits made.
The independent XDP sender has no spin phase; it calls ZmSemaphore::wait after
each drain loop. Suppressing posts while actively draining requires a carefully
ordered rearm/park handshake that also preserves CQ-backpressure retries.

Consumer-cursor candidate serial perf-stat group completed all four selectors exactly; counts are in sender-progress/stat-summary.txt. Active/parked notification remains the next candidate; no such state-machine edit has been made yet.

### 2026-11-15 application-assigned scheduler sender

User explicitly replaced the semaphore/pthread sender with an app-assigned
scheduler sid. No scheduler allocation API was added. Params::txThread is now
ZmSchedTParams defaulting isolated(true); apps configure their slot before start
and pass the scheduler and txSid. Zpkt coalesces run callbacks, bounds drain work,
and queues a FIFO barrier before socket retirement. No manual worker thread,
semaphore or thread join remains in Zpkt. Native socket retirement still uses
the preexisting kernel-release retries; this is separate from scheduler teardown.

Both benchmark endpoints now have exactly nThreads3: Rx1, Tx2, XDP3, application
callbacks on Rx/Tx. Sender CPU4/5 remains explicit in diagnostics. Kernel uses
the same slot configuration. With no general worker, cold route setup dispatches
on the explicit sender sid; pending route tasks drain before the stop barrier.
Standalone XDP callers and Zutcp application/test callers were updated to explicit
slots. The four XDP unit binaries pass10 tests; privileged packet and wake tests
pass. Managed benchmark and affected libraries build optimized Clang/no sanitizers.
Fresh three-slot four-selector diagnostics are under scheduler-sender/.

All24 plain three-slot diagnostic runs delivered exactly; config lines verify
scheduler_threads=3 and xdp_tx_sid=3. Median order pingpong rates kernel/native-
client/native-server/native were23.30/23.88/27.36/26.34k requests/s. Pipeline
rates were141.19/116.90/121.89/92.24k; corresponding p50 were225.5/270.8/258.4/
345.0us. Native-client pingpong p99.9 median was358us versus kernel73us, so
low-load tail parity is not established either. summary.txt retains per-selector
p50/p99/p99.9 medians; raw samples/maxima remain in each run.

The serial400000-request perf-stat group delivered exactly in all four selectors.
Native/native client/server context switches fell to58046/42373, versus kernel
67624/69252. However sendto rose to405226/395572 (kernel404008 each), and futex
entries were547465/784637 (kernel158817/168107). The previous standalone sender
consumer-cursor diagnostic had98137/95054 sendto and125867/134698 context switches.
Scheduler dispatch reduces blocking switches but provides less kick batching;
ring wake syscalls remain substantial. These are separate diagnostic observations,
not paired acceptance or active-interval-only counts. Next tuning should examine
coalescing scheduler dispatch while the sender callback is active and actual
ZmRing wake paths, preserving prompt service and bounded turns.

Zutcp unit rebuild/test and migrated pool/direct benchmark builds are running
in exec session98353; do not assume completion until its result is observed.

### 2026-11-15 retained epoll Tx sender

User requested poll with timeout/customeventfd wakeFn using ZiEventLoop as the
reference, then explicitly directed epoll with the Tx socket added once atopen
and retained. Latest implementation is level-triggered epoll with socket0
EPOLLOUT and eventfd EPOLLIN, both registered once. Tx timeout is configurable
ZuTime txTimeout, default25ms; int tmo_p is initialized via millisecs(). This
passes through StackParams to ZpktParams. App-assigned slots remain1/2/3.
The sender is a resident loop using scheduler wake/continuation ordering.

The initial countereventfd design incorrectly coalesced tokens while enqueueing
multiple continuations. It was corrected to EFD_SEMAPHORE, one write per wake
and one read per yielded loop. Tx producer kicks remain coalesced bytxQueued.
The old wake test captured the last-created eventfd; addingTxeventfd exposed
that fixtureassumption and caused a gatedwait tohang. That task-owned test was
terminated, logretained; fixture now identifies the first(Rx)eventfd percreate.
Latest privileged packet/wake tests pass, and all8 IPv4/IPv6 four-selector smoke
runs deliveredexactly. The pending-only poll intermediate was superseded before
comparative timing; do not claim it as testedperformance.

The scheduler-sender unitrun completed:23 Zutcp binaries/243 tests passed before
this latest txTimeout ABI change. Newlibraries, migratedpacket/waketests and
managedzfixbench have rebuilt optimizedClang. Other directcallers/unitfixtures
usingParams still need rebuilding against txTimeout before running them.
Current timingandstat experiment is execsession91349, outputunder
review_context/zutcp-stack-audit/epoll-sender/. Completionnotyetrecorded.

Kernel sourcecheck confirms epoll and poll both reach AF_XDP xsk_poll; its
copy-mode path callsxsk_generic_xmit. Earlier limitation concernedZiEventLoop's
EPOLLET semantics, not anAF_XDP banonepoll. Level-triggeredepoll rechecksofready
items invokevfs_poll. Sources: Linuxv7.0 fs/eventpoll.c and net/xdp/xsk.c.

### Current epoll result and next action (2026-11-15)

The retained level-triggered epoll implementation completed all 24 plain
comparison runs, all eight IPv4/IPv6 smoke runs, and the four-selector syscall
diagnostic with exact delivery. Three-group median native/native order ping-pong
was 40.74k requests/s (p50 23.85us, p99 39.44us), versus kernel 21.30k
(p50 45.68us, p99 63.96us). Pipeline remains failing: native/native 79.05k/s
and p50 401us versus kernel 137.83k/s and p50 225us. Mixed pipeline rates were
115.58k native-client and 115.49k native-server. These are development diagnostics,
not acceptance, and the baseline source has changed from the earlier sender.

In the 400000-request diagnostic, native/native endpoints made only 14 sendto
calls each (including cold setup), but 6.86M/6.89M epoll_wait calls. Kernel
endpoints made 404008 sendto and about 712k/711k epoll_wait calls. Native context
switches were 68817/35212 versus kernel 67909/70436. A writable AF_XDP socket
keeps the retained level-triggered interest ready, so the timeout does not impose
an idle delay. Next investigate avoiding empty-ring kernel readiness checks
while retaining the once-opened epoll registration, per the user's instruction.
Do not change to EPOLLET, repeatedly register/rearm the FD, or resurrect a private
sender thread/semaphore. The scheduler owns sid3; Rx/Tx remain sid1/2 and
nThreads remains3 at each benchmark endpoint.

Current source uses ZuTime::millisecs() once to establish tmo_p; txTimeout defaults
to25ms and passes through StackParams. The wake eventfd uses EFD_SEMAPHORE to
preserve one wake token per queued loop continuation, matching ZiEventLoop's
one-byte pipe wake semantics. Packet and wake tests passed after this correction.
New unit and native-test rebuilds are now running sequentially in exec session
86819 (XDP units, Zutcp units, pair utility, client/server examples, five native
drivers). Verify that handle before editing compiled inputs or starting another
build. Run the native fixture after compilation; its result is still outstanding.


### Retained epoll idle handoff (2026-11-15)

The outstanding optimized Clang build completed. XDP units passed 10 cases and
Zutcp units passed 243 cases. The broader native fixture completed 108 cases,
with five failures: IPv6 option-matrix exchange (one) and IP carriage (four).
The multiplexer, pool and stack drivers passed. Details are retained in
`review_context/zutcp-stack-audit/epoll-sender/native-tests.log`; investigation
is in progress, so this is not a full correctness pass.

The next candidate retains the once-opened Tx socket and eventfd registrations,
but calls epoll only while Tx descriptors remain published. Empty-ring service
returns to the scheduler. Each custom wake publishes one EFD_SEMAPHORE token
before queueing its continuation; each continuation consumes one token on entry.
Wake readability yields without consuming the next continuation's token. There
is no initial service callback, extra continuation counter or private spin loop.
Shutdown retains the existing producer-quiescence and FIFO barrier ordering.

Only Zpkt implementation and its packet test required recompilation. The new
idle handoff regression, packet/CQ/lease tests, wake tests and 10 XDP unit cases
pass. Source hashes and logs are in
`review_context/zutcp-stack-audit/epoll-idle/`. Performance measurements for this
idle candidate are still outstanding; earlier epoll performance numbers refer
to the continuously resident version.


### Retained epoll active service: verified candidate (2026-11-15)

Current code retains the AF_XDP Tx socket and eventfd in level-triggered epoll
from open through close. The assigned sender slot drains published descriptors,
keeps its active service latch set across concurrent producer writes, and returns
an empty ring to the scheduler. An exchange/recheck closes the idle publication
race. Each wake publishes one EFD_SEMAPHORE token before queueing its continuation;
entry consumes that token, while wake readiness yields without consuming the
successor's token. There is no sender startup callback or private spin loop.
Default timeout remains 25ms, converted once with ZuTime::millisecs().

Two correctness repairs accompanied this candidate. Stack completion service now
queues one bounded CQ continuation while submissions remain pending, replacing
the 1ms timer that exhausted the unchanged four-slot IP test pool. Initial
scheduling checks m_txPollQueued to prevent duplicate chains; failed-backend and
stop gates terminate continuation service. The standalone example client now
signals main from disconnected(), after the inherited nativeFinished handler
has drained the endpoint. An intermediate override incorrectly bypassed that
inherited close handler; its failed/cancelled diagnostic is superseded by the
repaired run. No Connection protocol change or buffer-pool increase was made.

Final correctness: 10 XDP unit cases, 243 Zutcp unit cases, packet/wake checks,
108 native cases across all five drivers, and 36 independent Linux-peer cases
passed. Authoritative logs are epoll-active/{xdp-unit,unit,packet-wake,
native-repaired,interop-private}.log. Earlier native-final.log is a cancelled
failed intermediate example candidate. Earlier interop.log lacked the outer
private namespace and failed its observer isolation check; interop-private.log
is the corrected, passing launch. Build uses optimized Clang -O3 -g -DNDEBUG,
no ASan/LSan, only changed modules/actual consumers, at most eight compiler jobs.

All 24 plain four-selector comparison runs and all four separate perf-stat cases
delivered exactly. Three-group development medians (requests/s; p50 us):

| Backend | Ping-pong | Pipeline (4 connections, depth 8) |
| --- | ---: | ---: |
| kernel | 23769.7; 41.173 | 147612.2; 213.868 |
| native-client | 25111.0; 39.079 | 117818.1; 269.552 |
| native-server | 26870.7; 35.587 | 114778.6; 277.036 |
| native | 26056.4; 37.831 | 90670.5; 346.841 |

The separate 400000-request diagnostic now includes all syscalls plus read/write,
so eventfd notification costs are counted. Native/native endpoints total 4,910,667
syscalls versus kernel 7,074,254 (30.6% fewer), and 119,470 context switches versus
137,845 (13.3% fewer). Native epoll_wait counts are 379,712/388,812, sendto counts
14/14, futex counts 877,415/1,307,158. Kernel epoll_wait counts are
717,162/712,563, sendto 404,008/404,008, futex 179,083/189,898. All are whole-process
counts including setup/shutdown, not isolated steady-state syscall guarantees.
Native epoll_ctl counts are five per endpoint, including other epoll ownership;
the sender itself still registers its two FDs only once at open.

Artifacts, exact commands, hashes and all latency quantiles are in
review_context/zutcp-stack-audit/epoll-active/ (summary.txt, spec.txt,
run-benchmarks.sh, stat-zfixbench.sh). These are development diagnostics, not the
full workload/holdout acceptance matrix. Pipeline throughput/latency parity is
still unmet. Remaining native futex and notification costs warrant attribution
before further tuning; no foundation scheduler rewrite has been made.

Nagle verification requested by the user: a separate short kernel benchmark
under strace shows successful setsockopt(TCP_NODELAY, [1]) on both the client
socket and server accepted socket. Traces are under epoll-active/nodelay/
4-kernel/{client,server}/socket-options.trace. Timing rows above were untraced.

### Scheduler spin and symmetric affinity investigation (2026-11-15)

Added startup-only BENCH_LL=0/1 controls to both existing benchmarks (default0),
and explicit third-slot CPU pinning to zutcpbench. No hot-path getenv or
foundation-library edit. All16 short IPv4/IPv6/four-selector LL1 smoke runs and
all48 LL0/LL1 plain comparison runs delivered exactly. Extended LL1 native-server
runs stalled both with perf-stat and without instrumentation. Live debugger
capture proves the kernel client's Tx worker was spinning inside an empty
ZmRing::shift while its scheduler overflow queue held249 callbacks; native
server queues were empty. This is not a transport credit or Nagle stall.

ZmScheduler::work checks overflow before entering ring.shift; continuous-spin
shift never returns to revisit a late overflow publication. A minimal candidate
uses tryShift only for ll(true), preserving ll(false) blocking behavior. The
reviewable patch is scheduler-ll/scheduler-fix.patch; it is NOT applied. An
explicit scope decision is pending because zutcp_perf.md keeps other foundational
libraries unchanged. LL1 is not accepted for sustained operation. Full live
stacks and link/queue state are in scheduler-ll/live-{client,server}-*.txt.
The separate futex trace recorded every event despite an intended sampling
period and lost samples under substantial overhead; it proves call paths only,
not unbiased cost percentages. Compressed raw captures and caveats are retained.

The machine exposes8 logical CPUs on4 physical cores, sibling pairs0/4,1/5,2/6,
3/7. Previous client0/1/4,server2/3/5 placed the server sender on the client's
Tx physical core. Fresh symmetric client0/1/4,server2/3/6 LL0 runs all completed
exactly (24 cases, three groups). Native pipeline median rose91645.7 to107941.8
requests/s, p50 fell346.828 to293.624us. Fresh kernel143412.6 requests/s still
leads; mixed native-client112812.9/native-server109588.3 also trail. Native-server
pingpong regressed7.43%; placement is not a universal win. Use symmetric placement
for subsequent matched groups. Evidence: scheduler-ll/balanced/summary.{txt,csv}.

### Coalesced sender notification candidate (2026-11-15, in progress)

Zpkt now counts queued sender continuations in memory, decrements on every entry,
and yields while a successor is pending. Normal eventfd replaces semaphore mode.
The sender publishes parking and rechecks pending/exit before epoll; wake writes
only interrupt a published wait attempt. Eventfd reads drain coalesced pulses;
pending count, not readability, determines yielding, including stale pulses.
Active latch, empty-ring release/recheck, retained LT registrations and FIFO
shutdown remain. Expected saving: eliminate unconditional idle activation
write/read pair at the cost of two atomic count operations.

Optimized Clang rebuild of zpkt/src, itest and test completed without warnings.
XDP units10 cases and packet/wake/lease checks pass, including eight callbacks
queued during a gated epoll entry and drained in order without another wake.
A deterministic delayed-write regression is being added. Matched three-group
four-selector plain runs and separate whole-process perfstat are live; no
performance conclusion yet. Commands/specification/build/test logs are under
review_context/zutcp-stack-audit/epoll-coalesced/. An initial unprivileged runner
attempt failed before any fixture ran; its empty output directory was removed,
then the authorized sudo launch started. Production rollback snapshot retained
as Zpkt.before.cc. Current goal remains incomplete.

Coalesced sender results: all24 plain timing cases and all4 long perfstat cases
completed exactly. Three-run development medians (requests/s,p50us):

| Backend | Ping-pong | Pipeline4 connections/depth8 |
| --- | ---: | ---: |
| kernel | 23269.6;41.691 | 143946.0;221.097 |
| native-client | 24800.8;39.555 | 118193.4;268.111 |
| native-server | 25194.9;38.584 | 115273.2;276.356 |
| native | 26334.5;37.364 | 111373.0;285.781 |

A separate before/after syscall comparison rebuilt the saved previous sender,
ran all4 selectors at the SAME symmetric CPU placement, then restored and rebuilt
the candidate. Source identity is checked. For native/native, whole-process
syscalls fell4583147 to4265727 (6.93%); read calls785791 to445860 (43.26% fewer),
write1185460 to1125437 (5.06% fewer). Futex rose4.20%, epoll_wait rose0.82%, and
context switches74884 to75320 were essentially unchanged. Kernel total calls
changed0.10%. These single instrumented diagnostic runs include startup/warmup/
teardown; they do not prove zero-call steady state or statistically bounded rate
improvement. Full counts: epoll-coalesced/counter-comparison.txt.

The deterministic delayed-write regression passed: the notifier's continuation
returned before its actual eventfd write, leaving real stale readiness; two later
packet submissions still completed. XDP unit10, Zutcp unit243, native integration
108 cases pass. The independent-peer suite is still running at this entry.
A separate rapid same-interface repeat stopped on iteration13: first12 packet/
lease runs passed; iteration13 passed packet/wake checks but lease-test setup
failed bind with EBUSY. The same bind failure predates this candidate (see
previous epoll-active/native-repaired.log). Preserve packet-repeat.log as failed
stress evidence; do not label rapid-reopen coverage fully passing or conceal
this remaining lifecycle limitation. No shutdown retry mechanism was added.

Keep the sender candidate for the demonstrated syscall reduction and passing
primary correctness coverage; broad performance parity remains unmet. Next
source-supported hypothesis is redundant peer-activity plus TCP-echo Rx-to-Tx
publication in receiveSegment(). A small unapplied proposal is retained as
next-handoff.patch. The independent sent-frontier/ACK Tx-to-Rx publications are
another candidate but require separate ordering/FIN checks. Scheduler scope
question remains pending; no ZmScheduler source change or LL1 adoption.

Final verification for this candidate: independent Linux-peer36 cases PASS
(epoll-coalesced/interop.log). All owned build/benchmark/test sessions finished.
Source matches Zpkt.candidate.cc; scoped diff check passes. Closed artifact hashes
are in epoll-coalesced/manifest.sha256. Goal stays active: full workload/holdout
parity has not been achieved, and the rapid-reopen setup failure remains recorded.

### Receive epilogue handoff merge (2026-11-15, in progress)

The next candidate combines receiveSegment's adjacent notePeerPkt and
publishTCPEcho posts into publishTCPEcho(true). Peer activity still runs on Tx
before localWindow_, with its original disconnection-only guard. Echo publication
retains its separate generation/disconnection guard. Earlier pre-application
publication, ACK processing, path accounting, ownership and timers are unchanged.
One run/wake per packet reaching the epilogue is eliminated; no packet batching
or deferred data service is introduced.

Production change reviewed independently. A new actual-pure-ACK regression holds
Tx callbacks to check the dispatch reduction plus idle/heartbeat bases/deadlines
and echoed window state, including stale-generation and disconnected cases.
The first fixture wrongly expected2callbacks and failed all3 new cases while
all original tests passed. GDB proved the omitted leading recordPathRx callback:
the correct post-merge sequence is path accounting, ACK processing, combined
epilogue (three callbacks versus oldfour). The corrected fixture drains firsttwo
before checking epilogue. Failed logs and debugger evidence remain under
review_context/zutcp-stack-audit/rx-handoff/.

Optimized source build completed without warnings. Corrected units and actual
consumers are rebuilding under one GNU make jobserver(-j8). No compiled inputs
are being edited while that build is active. Benchmark specification/replay and
narrow candidate diff are in rx-handoff/{spec.txt,run.sh,candidate.patch}.
No performance conclusion for this candidate yet; scheduler scope question still
pending and LL remains0. Fixed an existing README sentence that incorrectly said
the direct benchmark leaves sid3 unpinned; source already supports explicit pinning.

Receive-merge validation exposed a shutdown defect: all246 units and all28
benchmark/stat cases completed, but the108-case native run failed3pair-driver
profiles (IPv4option5-3, IPv6option1-1, IPv4ECN15-15). Other four drivers passed.
The chained Linux-peer run was not started after nativefailure. Captures show
complete clientresponse then missing finalcumulativeACK, serverretransmission and
kernelRST after clientdetach. Raw failurefixtures are copied into
rx-handoff/failed-{v4-5-3,v6-1-1,v4-ecn-15-15}; do not replace them with reruns.

Source audit found a concrete race independent of ACK-value mutation: graceful
connection completion follows finalACK acceptance into the Txring, while
Stack::stopTx polls CQ once (with a stale synchronous-flush comment), ignores
its result, then stopSender sets txExit before queued sender service. Its FIFO
barrier drains callbacks, not necessarily accepted descriptors. Socketretirement
can safely cancel a kernellease yet discard the unsent finalACK. Normal CQ
service currently stops as soon as Stack entersStopping. Both independent
reviewers found this mismatch; deterministic gated-sender regression is being
prepared before changing production. Proposed repair reuses the existing bounded
CQ continuation until allaccepted submissionscomplete, then stops the sender.
No timer/retrycount or privateworker is proposed. Performance work is paused for
this correctness repair; CPUprofile has been prepared but NOT run.

Receive-merge descriptive medians: native/native pipeline119171req/s p50266.657us
versus freshkernel149591req/s p50211.595us; previousnative111373/freshkernel143946.
Mixedpipeline120547(native-client),115126(native-server) changedlittle. Native
whole-process syscalls3795567 vs4265727(-11.02%); futex1878611 vs1884471(-0.31%),
contextswitches78452 vs75320(+4.16%). Native-client totalcalls rose1.96%, native-server
fell0.19%; kernel fell0.40%. These results do not establish acceptance while the
shutdown defect remains. Candidate/source/test commands remain in rx-handoff.

### Accepted-Tx drain before sender shutdown (2026-11-15, in progress)

A gated Stack regression now PROVES the shutdown race: the old library reports
frame admission and completed stop, but the exact64-byte peer frame is absent.
The same compiled test (including a2s exact-match receive deadline) fails using
the saved prioroptimized libZutcp via diagnostic LD_PRELOAD; the loader log and
hash match rx-handoff/source-hashes.txt. It passes with the repaired library.
Evidence: tx-drain/regression-before-identical.tap, loader-before.log,
regression-after.log. An initial test compile failed from a duplicate local name;
it was corrected before runtime proof. The earlier regression-before.log used a
less robust first-read wait; the identical-test proof supersedes that ambiguity.

Repair: stopTx, after existing admission/owner barriers, arms Tx-only
m_txDraining if a healthy backend still has accepted submissions. It retains
exactly one existing pollTx continuation. reconcileTx permits this quiescent CQ
service; pollTx clears the drain state and resumes stopTx only once pending reaches
zero (or backendfailure requires cancellation). The sender's FIFO stop barrier
and kernelretirement then follow. No repeatedstopTx polling, newtimer, retrycount,
newworker, completioncallback orpoolgrowth. Independent review confirms queued
poll work cannot duplicate the chain and merely entering Stopping does not close
early. Failed-backend/startup cancellation remains supported.

The repaired source and gated regression build/pass; actual dependents and all
units are rebuilding with one -j8 jobserver. No compiled-input edits during build.
Next: full native/Linux-peer checks and a fresh matched benchmarkgroup. The saved
beforelibrary is diagnostic-only; normal runs use current libZutcp. Broader
performancegoal is stillactive and the separate scheduler scopequestionpending.


### Accepted-Tx drain validation and profile closure (2026-11-15)

The deterministic accepted-frame shutdown regression and all246 unit cases pass.
The repaired native108-case run passed107; its only failure was the IPv6 lost
window capture checker, not C++ byte delivery or drain. The earlier three pair
profiles now pass. That checker incorrectly required three persist probes in
both directions. In the retained capture, one side's third probe receives the
opening ACK, then its DATA piggybacks the reopened window before the other
side's third probe. This is valid duplex recovery; both directions deliver the
exact2048 bytes and both initial opening advertisements were dropped.

The repaired checker preserves early1s/2s probes,4s recovery backoff, exact bytes,
observed qdisc drops and bounded reopening. If one direction has only two probes,
it requires the peer's third probe plus its opening reply and matching DATA
piggyback. Both the original three-probe capture and the duplex capture replay
successfully. Five deliberately corrupted cases are rejected: missing third
probe, wrong backoff, missing opening reply, missing piggyback match, and absent
opening loss. Fresh IPv4 and IPv6 lost-window fixtures pass. Thus coverage passes
across the full run and targeted reruns; this is NOT a claim of one clean108-case
run. Original failure and initial manual-launch error logs remain retained.
Independent Linux-peer36 cases pass. Evidence is under
review_context/zutcp-stack-audit/tx-drain/; checker.patch records the checker-only
repair separately from the accepted-Tx production repair.

All24 plain timing cases and4 separate perf-stat cases completed with exact
client/server delivery. Three-group descriptive medians (requests/s, p50us):

| Combination | Ping-pong | Pipeline |
| --- | --- | --- |
| kernel |23625,41.497 |146217,216.899 |
| native-client |25243,38.832 |120460,263.438 |
| native-server |25684,38.050 |119255,266.516 |
| native |27223,36.084 |118511,268.356 |

Native pipeline is about19% below kernel; broad throughput/latency parity is
unmet. Whole-process native calls4049231 versus kernel7091225 (~43% fewer), and
context switches89680 versus140708 (~36% fewer). Each native endpoint records
14 sendto calls and5 epoll_ctl calls. These counts include startup, warmup and
shutdown and vary across runs; they do not establish syscall-free active service
or attribute all changes to the Rx merge or shutdown repair. Full p99/p99.9 and
per-endpoint counts remain in summary.txt and raw outputs.

A separate native/native CPU profile completed exact delivery with zero lost
samples on both endpoints (each report displays approximately2K samples).
User-only199Hz/DWARF sampling shows scheduler dispatch under plugin receive echo
and accepted Tx publication; the latter has2.11%/3.20% inclusive client/server
weight. Zpkt receive/replenish also remain visible. profile-analysis.txt records
compact rankings and limitations: whole-process/instrumented, no kernel/sleep
accounting, inclusive overlap, unresolved symbols and limited sample count.
The next supported candidate merges the two successful-DATA Tx-to-Rx publications;
it still requires guard/lifetime tests and measured benefit. The profile does
not prove that this or other in-scope savings will close the full parity gap.

The known rapid-reopen EBUSY setup limitation remains recorded. LL0 remains in
use; the separate ZmScheduler LL1 scope question is pending and no foundation
change is authorized by this closure. Failed artifacts are preserved, source
identities include the checker, and manifest.sha256 hashes the closed experiment.
The performance goal remains active; the full workload/holdout matrix is unmet.

### Accepted DATA publication merge (2026-11-15, in progress)

Profile-supported candidate combines successful DATA's sent ACK/SACK/FIN and
accepted-byte frontier publications into one Rx callback. Timestamp/SYN and Tx
recovery/timer bookkeeping keep their original positions; byte frontier retains
its Rx-generation-only guard, while ACK state retains shared-generation and
disconnection guards. Frontier publication precedes finishMxRx and the callback
has no member access after completion. Control/empty DATA and TFO SYN behavior
remain distinct. No packet waiting, new queue, pool growth or owner reference.

Independent source review found no blocking defect. Seven focused tests exercise
actual DATA/FIN acceptance/refusal, the one-publication count, guard differences,
monotonic state, DSACK serial retirement and FIN completion observing the frontier
before inline disconnect. Source is frozen while optimized Clang O3/g/NDEBUG
source/dependents rebuild using one jobserver capped at8. No sanitizer builds.
Evidence/spec/replay: review_context/zutcp-stack-audit/tx-handoff/. Planned
validation is all units, native108, independent Linux-peer36 and matched24plain
plus4stat cases. No performance conclusion yet.

Accepted-DATA merge rejected after measurement. The optimized build was warning
free; all253 units, native108 in one run and independent Linux-peer36 passed.
All24 plain and4 stat cases delivered exact bytes. Native pipeline median was
111501req/s versus its prior118511, with fresh kernel147837 versus prior146217.
Native p99/p99.9 rose to364.349/438.644us; candidate group2 had5.440ms p99.9 and
9.353ms maximum. All runs are retained. Mixed rates changed by less than2%;
whole-process native calls fell only0.39% while context switches rose30.23%.
These short groups do not prove a causal slowdown, but do not meet the declared
measured-benefit gate. Removing a source dispatch alone is insufficient.

Restored exactly ZutcpConnection.hh, ZutcpDataTest.cc and ZutcpTimerTest.cc from
pre-candidate snapshots; independent Rx epilogue and accepted-CQ drain repairs
remain. Candidate sources, seven new tests, diffs, logs and rejection decision
remain in tx-handoff. An initial restoration retained old source mtimes, so make
skipped recompilation; this was detected from build logs and253-test count before
any restored benchmark. That attempt is retained under restored/stale-mtime-attempt.
The restored inputs were touched after make exited and a real source/dependent
rebuild started, with no compiled-input edits while running. Fresh controls will
verify the restored baseline.

The next independent supported hypothesis is bounded FILL publication in Zpkt
replenish, visible at2.63%/5.34% client/server self samples in the prior profile.
A read-only proposal is next-fill-batch.md: stage already-available slots using
existing direct-slot accounting and publish each bounded batch immediately;
check quota before loading the shared FILL consumer. No implementation yet.

Restoration complete: real optimized source/dependent rebuild is warning-free,
all246 original units pass, and all24 plain plus4 stat comparison cases complete
with exact delivery at BOTH endpoints. SHA256 of libZutcp, libZpkt and zfixbench
all match the prior tx-drain baseline byte for byte, as do relevant sources and
the corrected checker. Existing baseline correctness evidence therefore applies
to this restored closure; no unrelated suites were rebuilt or repeated.

Restored development medians (requests/s, p50us):

| Combination | Ping-pong | Pipeline |
| --- | --- | --- |
| kernel |23718,41.304 |146259,214.749 |
| native-client |25344,38.775 |122553,259.067 |
| native-server |25225,38.802 |117844,269.792 |
| native |27558,35.637 |118012,269.822 |

Restored native pipeline p99/p99.9 are312.964/341.246us; full per-run tails and
whole-process stats are retained in tx-handoff/restored. Throughput returns near
the prior118511 baseline after candidate111501. This supports rejection but is
not a formal causal estimate or acceptance campaign. Native remains about19.3%
below kernel throughput, and all three plugin pipeline cases remain below their
reference. Candidate and restoration evidence is closed; no jobs remain live.

Next supported work is the unapplied bounded FILL publication proposal and its
production-path partial-refill regression (next-fill-batch.md and next-fill-test.md).
Retain LL0 and the pending foundation-scope question. Rapid-reopen EBUSY limitation
and full workload/holdout acceptance remain unresolved. Goal remains active.

### Bounded FILL publication experiment (2026-11-15, rejected)

The profile placed Zpkt::InstanceData::replenish at 2.63%/5.34% client/server
self samples. The candidate checked quota before reading the shared FILL consumer
and staged already-available slots in existing rxActive/rxSlots bookkeeping. It
published at most 64 entries per commit, including short batches immediately.
Initial provisioning still filled the entire quota; both runtime refill sites,
wake ordering, pool sizes and ownership stayed unchanged. Independent source
review found no accounting, lifetime or wake blocker.

A new production-path test observed actual mapped FILL producer cursors: 129
initial slots per queue, eight retained frames, cross-thread returns of three
then five frames, exact immediate publication, retained bytes, descriptor-array
wrap over 65 rounds, and complete drain. Review corrected failed-create probe
access and partial-send cleanup before testing. The first build exposed a missing
direct ZpktBPF.hh include; adding it corrected the fixture. Failed build evidence
is retained.

Validation passed: 10 Zpkt units, 246 Zutcp units, eight raw integration cases,
three additional single-queue wake/refill cases, 108 native cases and 36 Linux-peer
cases. All 24 plain and four stat runs completed with exact delivery. Native
pipeline throughput was 112,751 requests/s with p50 282.208us, versus the preceding
restored baseline's 118,012 and 269.822us. The fresh kernel control was 150,504 and
208.433us. Mixed rates of 123,612/122,167 did not compensate for the native loss.
These short groups do not prove a causal slowdown, but fail the measured-benefit
gate. The candidate and its test/README additions were reverted.

The restored optimized build and original units pass. libZpkt, libZutcp and
zfixbench match the accepted baseline byte for byte. No extra benchmark repetition
was needed for those identical binaries. All candidate files, failures, results
and a closed manifest are under review_context/zutcp-stack-audit/fill-batch/.

### Direct sender dispatch experiment (2026-11-15, in progress)

Zpkt kick previously queued an empty scheduler callback solely to invoke wakeTx,
which then queued the counted serveTx callback. It now calls wakeTx directly.
The existing scheduler push wakes blocked ZmRing readers intrinsically, while
wakeTx_ interrupts epoll. Arbitrary scheduler run jobs retain their following
counted service continuation and FIFO ordering. This uses the existing scheduler
slot and wake protocol; it adds no worker, semaphore or foundation change.
Documentation describes both dispatch paths. Independent review found no lost-wake
or shutdown-ordering defect.

The optimized build, 10 Zpkt units, 246 Zutcp units and seven raw integration cases
pass. The native run passed 107/108 cases, failing only the final IPv6 lost-window
packet checker; all C++ transfer and drain assertions passed. The capture shows
peer third probe at .290336, opening reply at .290410, piggybacked DATA/window at
.290455, racing local third probe at .290511 and local DATA at .290523. Both third
probes obey four-second backoff. The checker incorrectly chose the local probe
merely because it existed, although the peer had already reopened traffic.

The narrow checker repair selects the existing peer-probe causal chain when the
opening precedes the local third probe. Every observed local third still receives
its backoff check. Three real captures pass and six corrupted cases fail at their
intended assertions. Fresh IPv4/IPv6 window cases and all 36 Linux-peer cases pass.
This is full-run coverage plus repaired targeted checks, not one clean 108-case
run. The original capture, checker diff, chronology and positive/negative replays
are preserved under direct-tx-dispatch/.

All 24 plain and four stat first-variant runs completed exactly. Native pipeline
throughput was 118,008 requests/s, essentially unchanged from 118,012; the fresh
kernel control was 146,577 versus 146,259. Mixed rates were 124,121/127,050 versus
122,553/117,844. Native whole-process futex calls fell from 1,834,288 to 1,047,127
(-42.91%), but total calls rose from 3,396,787 to 3,542,506 (+4.29%) as read/write
traffic increased. Context switches were 74,664 versus 74,529 (-0.18%). Do not
claim an overall syscall improvement from this first variant. Counts include
startup, warmup and shutdown; these are development observations, not acceptance.

A source-supported redundant wake remains possible: serveTx can consume its
pending count and enter epoll before its publisher reaches wakeTx_. The refinement
skips eventfd when pending and exit are both zero. The exit override preserves the
wake needed for the uncounted shutdown barrier. Count-before-publication, the
parking recheck and generic-run successors remain unchanged. Independent review
covers concurrent publication, idle readers, arbitrary jobs and shutdown. Late
writes after the guard remain possible and still use the existing stale-pulse
handling. The refinement is running the same validation and comparison contract
under direct-tx-dispatch/quiet-wake/.

A separate, unapplied proposal moves diagnostic-only path byte accumulation to
its Rx owner, preserving public diagnostic signatures with a cold atomic read on
Tx. Caller impacts, reset/filter semantics, observable diagnostic timing changes
and required tests are recorded in next-rx-path-diag.md. No such source change
has been made. Full workload/holdout parity remains unmet; the goal stays active.


### Quiet-wake refinement results (2026-11-15)

The direct-dispatch refinement passes10 Zpkt units,246 Zutcp units,seven raw
integration cases,all108 native cases in one clean run,and36 Linux-peer cases.
All24 plain andfour perf-stat runs completed with exact delivery at both ends.
The three separate diagnostic profile selectors also completed exactly.
Evidence and replay are in direct-tx-dispatch/quiet-wake/; results.txt contains
the full descriptive median table and count accounting.

Keep this candidate for substantial syscall reduction with roughly flat relative
pipeline throughput. Native pipeline is116828 requests/s versus accepted restored
baseline118012 (-1.00%); the kernel control is145198 versus146259 (-0.73%). The
native/kernel rate ratio changes -0.28% relative. Current native throughput still
trails kernel by19.54%, and p50 is272.061us versus219.067us. Mixed pipeline rates
121568/120561 also remain below kernel. Three short groups do not establish
non-inferiority, tail acceptance or full workload/holdout parity.

Whole-process native/native counts, both endpoints summed:

| Counter | Accepted restored baseline | First direct variant | Quiet-wake |
| --- | ---: | ---: | ---: |
| All syscalls |3396787 |3542506 |2346637 |
| Futex |1834288 |1047127 |1139870 |
| Context switches |74664 |74529 |83226 |
| Read |139021 |516168 |666 |
| Write |602978 |1171537 |400090 |
| epoll_wait |813642 |800515 |798961 |

Against the accepted baseline, total calls fall30.92% and futex37.86%, while
context switches rise11.47%. Against the first direct variant, total calls fall
33.76%. The current kernel reference has7073540 calls and138146 contexts; native
has66.83% fewer calls and39.76% fewer contexts. Counts include setup,warmup,
reporting and teardown. In particular, the client writes400000 RTT CSV rows after
timed completion (zfixbench.cc:604-611); its400047 writes must not be labeled
transport/eventfd traffic. The server records43 writes. Aggregate counts support
the redundant-wake mechanism but do not identify every FD or establish a
syscall-free active interval. Each native endpoint still records14 sendto and
five epoll_ctl calls.

Four native endpoint CPU profiles cover both mixed selectors and both sides of
native/native. All report zero lost samples, with displayed counts1K/1K/2K/2K.
User-only199Hz/DWARF sampling still exposes plugin-initiated owner publications,
receive/replenish and Tx work; profile-analysis.txt records compact rankings,
whole-process/instrumented limitations and inclusive overlap. recordPathRx
publication paths are below1% in each profile; removing that diagnostic post is
a bounded hypothesis, not evidence that it closes the full gap. Earlier rejected
Tx-publication/FILL candidates remain rejected. No foundation change follows from
scheduler samples.

Rapid-reopen EBUSY remains a separately recorded setup limitation despite this
passing run. LL0 remains configured, the scheduler scope question is pending,
and the performance goal remains active. No full parity claim is made.

### Sender SMT placement diagnostic (2026-11-15, complete)

The retained quiet-wake binaries ran 48 uninstrumented cases: three paired
comparison groups, four backend combinations, ping-pong and pipeline, with 50,000
measured requests per connection. Mode and backend orders reverse in group two.
All cases delivered exactly at both endpoints. No compilation or profiling ran
concurrently. The host reports four physical cores and eight logical CPUs, with
siblings 0/4, 1/5, 2/6 and 3/7.

Client Rx/Tx stayed on 0/1 and server Rx/Tx on 2/3 in every case. Only XDP sender
placement changed: 4/6 share Rx cores; 5/7 share Tx cores. The three-thread limit
and the kernel's active Rx/Tx placement stayed unchanged. Direct veth, LL0,
spin20,000 and ACK hold25ms were fixed. No production default was changed.

| Sender shares | Native ping-pong req/s, p50us | Native pipeline req/s, p50us | Kernel pipeline req/s |
| --- | --- | --- | --- |
| Rx core |26,812;36.692 |115,606;273.243 |144,730 |
| Tx core |47,122;20.460 |100,411;316.984 |147,682 |

Sharing Tx reduces low-load native p50 by44.24%, but loses13.14% native pipeline
throughput. Both mixed pipeline cases also fall from about120–121k to105k.
Mixed native-server ping-pong p99.9 rises from61.988 to70.278us, so even the
low-load benefit is not universal across tails. Keep the existing Rx-sharing placement for the current pipeline campaign; retain the
low-load advantage separately. Neither a workload-specific win nor a trade of
throughput for latency meets the full objective. Raw per-run tails, settings,
source/binary hashes and the frozen replay are under sender-smt/.

The next proposed source change remains removal of the per-packet diagnostic-only
Rx-to-Tx handoff, with explicit Rx ownership and unchanged public diagnostic
signatures. It is not implemented. All owned builds, tests, profiles and benchmark
sessions are complete. Full parity and the broader holdout matrix remain unmet.

The SMT analysis also checked every one of the6,000,000 recorded RTT rows against
the reported sample count and maximum. No sample exceeded10ms or100ms in this
limited exposure. The largest was7.011ms in native-server with the sender sharing
Rx; this remains unattributed and must not be erased by median reporting.
Per-run counts above1/10/100ms and worst maxima are in sender-smt/rows.json and
summary.txt. The script explicitly distinguishes median per-run maxima from the
worst observed maximum. These correlated samples do not establish rare-stall
absence or satisfy the final tail/holdout acceptance requirement.

### Rx path diagnostic publication candidate (2026-11-15, in validation)

The next candidate removes the standalone Rx-to-Tx path byte accounting
callback. Rx accumulates a plain uint64_t counter, as required for approximate
diagnostics by docs/AUDIT.md; Tx reads it only in the existing path snapshot.
No atomic RMW, lock, periodic flush or replacement callback is added. Public
snapshot signatures and Tx-inline callbacks remain unchanged. Rx resets the
counter at link/path initialization; Tx-only resets cannot overwrite it.

The snapshot can combine old Tx fields and a new Rx total during setup; bytes
seen before disconnect remain counted rather than being discarded by a delayed
Tx callback. These diagnostic timing changes are documented in zutcp/README.md.
Four focused unit cases cover byte totals, peer filtering, dispatch counts,
reset boundaries and disconnect admission. The candidate is under optimized
Clang build and validation; it is not yet accepted. Evidence will be retained
under review_context/zutcp-stack-audit/rx-path-diag/.

### Rx path diagnostic candidate rejected (2026-11-15)

The candidate passed250 unit cases,108 native integration cases and36
Linux-peer cases. All24 initial plain andfour perf-stat runs completed with
exact delivery at both ends. Whole-process native calls fell2.64% and context
switches9.81% compared with the earlier quiet-wake stat run; setup/report/drain
remain included, notably400000 client CSV writes after timed completion.
The initial throughput/latency result was mixed, prompting a fixed paired
recheck before any acceptance decision.

The paired campaign used10 groups, both variants, both workload shapes and
allfour backends:160 cases and8million verified RTT samples. Each variant
used the same executable and its own frozen library snapshot; only libZutcp
differed. Loader resolution and before/after hashes were checked. Run order
alternated; no compilation, tracing or profiling ran during measurement.
All cases delivered exactly at both endpoints; none were excluded.

Revert the candidate because latency has priority. Native ping-pong p50
increased2.86% (paired geometric ratio1.02855, pointwise95% bootstrap interval
1.01846–1.03951); normalizing by each variant's kernel control gives1.02997
[1.01811,1.04353]. Both mixed cases also show worse ping-pong p50. Native
ping throughput ratio is0.95832 [0.93821,0.97469]. Kernel ping remained
approximately flat. The pipeline improvement is inconclusive: native's
kernel-normalized rate ratio is1.00610 [0.97488,1.04806]. Absolute native
medians are117269 ->118431 requests/s, while kernel controls are145058
->148205. These are development pointwise intervals, not simultaneous
acceptance bounds or final holdout evidence.

All tails remain recorded. Candidate native ping has8 samples above1ms versus
baseline3; mixed-client has5 versus0, mixed-server1 versus0. The worst
candidate sample is3.577ms (mixed-client); baseline is2.296ms (native ping).
Pipeline tails are also retained. No sample exceeded10ms or100ms in this
limited exposure; this neither proves rare-stall absence nor resolves the
earlier7.011ms sample. No cause of the latency regression is claimed.

Production header, DataTest and README are restored to exact before-images;
the restored libZutcp hash matches the accepted quiet-wake baseline. Consumer
rebuild completed without warnings and all246 restored unit cases pass. Candidate patch, binaries, raw
results, tails, replay and decision are retained under
review_context/zutcp-stack-audit/rx-path-diag/. The next echo/ACK-intent merge
and non-progress ACK-frontier gate are read-only proposals, not implemented.
Full performance parity remains unmet; the goal remains active.

### Receive echo / ACK-intent candidate (2026-11-15, preparing validation)

The next candidate merges the adjacent final receive echo and admitted ACK
request into one Tx continuation. Earlier echo publications before application
output remain unchanged. Coalesced held requests retain their echo-only path;
urgent requests can still upgrade a pending hold. Peer activity, distinct
echo/shared-generation and ACK/Rx-generation guards, timer policy and the
Rx completion/reissue round trip remain unchanged. Server SYN and pure ACK
branches retain their prior behavior. No diagnostic counter ownership,
Tx-to-Rx accepted-DATA publication or scheduler foundation change is included.

Production changes are frozen for independent review while focused tests are
being prepared. No claim of speedup is made. The retained baseline library
and identical benchmark executable are already snapshotted for a paired
comparison if preliminary results warrant it. Evidence and frozen replay live
under review_context/zutcp-stack-audit/echo-ack-merge/.

### Echo / ACK merge rejected; epoll attribution resolved (2026-11-15)

The merge passed 255 unit cases, 108 native integration cases and 36 Linux-peer
cases. All 24 preliminary plain runs, four stat runs and 160 paired runs
completed with exact delivery at both endpoints. The paired analysis checked
all eight million RTT samples; no run was excluded.

Revert the merge because the fixed ten-group comparison shows no reliable
performance gain. Native ping-pong p50 has a candidate/baseline geometric ratio
of 0.99698, with a pointwise 95% bootstrap interval [0.99045, 1.00373]. Native
pipeline throughput, normalized by each variant's kernel control, has a ratio
of 0.98748 [0.91318, 1.04979]. Both mixed pipeline intervals also cross 1.
Native pipeline medians are 118058 -> 118839 requests/s, while corresponding
kernel controls are 146362 -> 147415. The candidate still trails kernel and
these development results do not establish non-inferiority or full acceptance.
The slower candidate native pipeline group 5 (89208 requests/s) remains in the
analysis without an attributed cause or exclusion.

The preliminary single stat run had fewer native calls and context switches,
but this unreplicated cost comparison does not establish a performance gain.
All tail results remain retained. Candidate native combinations have 32 paired
samples above 1ms versus baseline 99; worst native samples are 1.393ms and
2.443ms respectively. No paired sample exceeds 10ms or 100ms, which does not
resolve the earlier 7.011ms event or prove rare-stall absence.

The exact production before-images are restored, consumers rebuilt without
warnings, and all 246 original unit cases pass. The retained library and
executable match the baseline snapshot. Rejected source, binaries, full
results, replay and decision are under
`review_context/zutcp-stack-audit/echo-ack-merge/`.

A separate process-scoped trace of the accepted baseline identifies the epoll
callers. With four connections and 44000 application messages per endpoint
including warmup, the client recorded 44042 `epoll_wait` calls from `zpktTx`
and two from Rx; the server recorded 44070 from `zpktTx` and one from Rx.
Thus 88112 of 88115 recorded calls came from dedicated Tx service. Thread
names, CPU affinity, epoll FD, maxevents and timeout distinguish the paths.
Both endpoints delivered exactly and decoding reported no lost events.
These are instrumented whole-process counts, not active-only or packet counts;
the trace's timings are excluded from performance comparisons.

Source and trace agree that Rx already drains its mapped ring before idle
epoll. The next service investigation belongs on Tx: determine whether a
natural bounded producer batch can notify kernel service at its end while
preserving prompt single-packet delivery, acceptance, ownership and drain.
No batching change or new API is implemented. Full workload/scaling/offered-load
and holdout parity remain unmet; the goal stays active.

Source review found `flushTCP()` is bounded to 64 originals plus ACK fallback,
but normal admission appends one original and immediately flushes. Its capacity
therefore does not prove useful batching. Zpkt exposes no notification-only
batch scope; both `send_()` and `pollTx()` can kick. Before changing an API,
measure accepted submissions per existing flush/retransmit turn. The required
ownership, standalone-control and drain invariants are recorded in
`echo-ack-merge/next-tx-service.md`. No such change has been made.

### Natural Tx batch probe and ACK frontier candidate (2026-11-15)

The frozen baseline completed all eight diagnostic cases and 16 endpoints
exactly. The observer reconciled 173553 completed flush scopes: 113187 empty,
60366 with one accepted submission, and none with multiple submissions.
Another 20 submissions were outside the measured scopes. No retransmit scope
was observed. Native endpoints were positive and kernel controls empty; no
overflow, unmatched return or final observer error was reported. Uprobes may
alter batching, so this diagnoses these workloads only. It does not support
adding a notification batch API on the present evidence. Replay, failed launch
attempts and final observations are retained under
`review_context/zutcp-stack-audit/tx-batch-observe/`.

The next candidate gates only processAckTx's final Rx frontier publication on
byteProgress. SACK/RACK, ECN, window, timer, recovery, flush and completion
processing remain unchanged. Accepted DATA already publishes txNext, and
progressing ACK work publishes txAckd. Five tests cover duplicate/SACK/window
work, advancing ACKs, bounded continuations, newer ACK interleaving and reset.
All 251 unit cases pass on the optimized Clang build. Integration and fresh
performance comparisons are pending; the candidate is not yet accepted.

A separate completed-ACK probe on the frozen baseline found non-progress work
in 4.649% of client and 6.722% of server all-native pipeline completions; it was
almost absent in ping-pong. These include setup/warmup/drain and instrumented
timing, so they establish an opportunity rather than an uninstrumented rate or
a predicted speedup. All six probe cases delivered exactly. Evidence and the
frozen development protocol are under
`review_context/zutcp-stack-audit/ack-frontier-gate/`. Full parity remains unmet.

The initial candidate integration gate failed one of108 cases: IPv4
`tail-matrix`, option profile3-3. Its packet observer rejected a tail
retransmission later than the150ms limit, then stopped forwarding the withheld
packet; the client subsequently timed out. Full output/captures are preserved
in `ack-frontier-gate/failed-native-v4-tail/`. The remaining107 cases passed.
The validation script stopped before Linux interop or performance tests. A
fixed five-group replay of IPv4/IPv6 and both option profiles is running on
unchanged candidate binaries; no cause or exclusion is asserted yet.

All20 focused unchanged-candidate tail replays passed, with probe delays
0.358–3.781ms. This does not erase the initial failure. Its capture shows a
transient SACK hole50052..51216 despite original50052 being observed before
51216, followed by a retransmission and DSACK. The hole begins at the first
request whose accompanying ACK advances40746 to41910. This supports, but does
not alone prove, deferred ACK-validation reordering as the initial cause.

Source review identifies a deterministic independently reproducible ordering
path: an incoming DATA packet waits for authoritative ACK validation; an
earlier accepted-send frontier callback catches Rx up; the next DATA packet
then passes the mirror check and bypasses the still-pending packet. No
processAckTx call is needed, so this path also exists in the retained baseline.
A regression is being added before choosing the smallest repair. Performance
measurements remain stopped; no speedup or candidate acceptance is claimed.

The controlled-owner regression failed its no-overtaking/no-SACK assertion.
A separate post-drain test assertion used the stream-consume API incorrectly;
it is being corrected independently. The reproduction uses accepted-send
publication only and establishes the ordering defect without processAckTx.
The ACK-frontier experiment has been withdrawn before performance measurement;
its patch/binary/evidence remain retained. A separate six-line production repair
on the accepted baseline queues qualified non-RST packets while validation is
pending, using the existing eight-slot storage. Overflow/retransmission tests
and optimized rebuild are next; the repair is not yet validated. Evidence is
under `review_context/zutcp-stack-audit/deferred-ack-order/`.

The isolated ordering repair now builds without warnings using optimized
Clang and passes249 unit cases, including ordered replay, caught-up-frontier
queue saturation/retransmission, and immediate valid RST. Valgrind on the
DataTest executable reports zero errors, zero definite/indirect/possible lost
bytes, and32416 still-reachable bytes. The full native108 and Linux-peer36
suites are running next; no benchmark result is yet available for this repair.

The ordering repair passed all108 native integration cases, including both
tail-loss profiles/families, and all36 Linux-peer cases. This supplements
249 passing units and zero Valgrind errors/lost allocations. The build has no
warnings. Four-backend development benchmarks now run under the frozen
protocol; baseline/candidate snapshots use the identical executable and
library closure except Zutcp. Full performance parity is still unproven.

The ordering repair completed all24 preliminary plain cases and4 stat cases
with exact delivery at both endpoints. Every plain RTT sample was checked.
Native ping-pong median p50 is35.661us versus kernel41.452us; native pipeline
median rate is115970 versus kernel148652requests/s, with p50274.779 versus
212.324us. This remains a pipeline throughput/median-latency gap. The worst
preliminary sample is2.364ms in native-client ping-pong (five samples>1ms);
none exceeds10/100ms. It is retained without attribution or exclusion.
Whole-process stat costs include setup, warmup, reporting and teardown.
A fixed ten-group paired baseline/repair comparison is now running; no
performance-gain conclusion is drawn from these preliminary medians.

### Ingress-order repair retained after paired development comparison (2026-11-15)

Retain the six-line pending-validation guard and three regressions for the
reproduced local DATA overtaking/false-SACK defect. It adds no state or queue
capacity. All249 units, native108, Linux-peer36 and DataTest Valgrind pass.
All24 preliminary plain,4 stat and160 paired cases delivered exactly. All
eight million paired RTTs were checked; no runs were excluded; snapshot hashes
and library paths match before/after.

This does not establish pipeline throughput improvement or kernel parity.
Native pipeline median rate changes117787 to119039requests/s, with paired
kernel147872 to147205. Kernel-normalized candidate/baseline throughput ratio
is1.00741, pointwise95% bootstrap interval[0.95684,1.05497]. Candidate native
p50 is268.002us versus kernel216.066us. Native pipelinep99.9 improves in this
comparison (normalized ratio0.71196,[0.43555,0.98370]), but latency gains are
not established for all cases. Mixed native-server pingpong rawp50 is slightly
worse; its kernel-normalized interval crosses1. No broad non-inferiority claim.

Baseline native pipeline groups4/7 retain32 samples each above10ms, maxima
12.080/10.525ms. Candidate native pipeline maximum is1.437ms; candidate
native-client pipeline group1 reaches5.350ms. None is excluded or attributed
from RTT magnitude. Their uninstrumented CSVs cannot establish the mechanism.
These results do not prove the repair caused the tail improvement or resolve
all rare-stall risks. Decision, allrows/tails, source/build/replay and immutable
raw evidence are under `review_context/zutcp-stack-audit/deferred-ack-order/`.

Next investigate empty CQ polling/sender activation amplification before more
production tuning; the bounded coverage-aware proposal is under
`review_context/zutcp-stack-audit/cq-service-observe/`. Natural flush batching
was absent in the measured workloads. Full96-row/scaling/offered-load and
independentholdout parity remain unmet; the goal stays active.

### CQ/service amplification diagnostic (2026-11-15)

The retained ingress-order build completed8 instrumented cases and16 exact
endpoints, including8 empty kernel controls. Exact-ELF coverage includes all
four reconcileTx implementations (three inlined); function entry/return,
retirement, wake/service and residual-depth checks all reconcile. Every
accepted descriptor retired, with no refusals or reported observer loss/error.

Pipeline native endpoints executed0.249–0.297 queuedCQ checks per accepted
descriptor, retiring3.37–4.03 descriptors per nonempty check. Empty checks
were0.00008–0.00058 per descriptor. Every reconciliation observed came from
the queuedCQ path; none from periodic-send or backing-writability retries.
Wake activations were0.80–0.92 and dedicatedTx epoll entries0.84–0.94 per
accepted descriptor. Ping-pong was near oneCQ check/descriptor, with at most
0.013 empty checks/descriptor. No polling-amplification patch is supported by
these instrumented counts.

Producer/wake probes may give the kernel more time beforeCQ checks, so a
negative conclusion about uninstrumented work would be too strong. One bounded
corroboration is prepared with only a common-return instruction probe on
Instance::pollTx, removing all producer/sender/syscall instrumentation. Its
denominator is observed retired descriptors. Both variants retain timing
limitations and are not performance acceptance. Evidence is under
`review_context/zutcp-stack-audit/cq-service-observe/`.

The single-return corroboration also completed8cases/16exactendpoints.
PipelineCQ checks remain0.249–0.262 per retired descriptor, retiring3.83–4.03
descriptors/nonempty check with0.00049–0.00125emptychecks/descriptor. This
supports ending the pipeline CQ-amplification branch without a production edit.
Pingpong is probe-sensitive: light observation sees abouttwoCQvisits, including
oneemptyvisit, perdescriptor, versus roughlyone in the heavier probe. Neither
run establishes uninstrumented counts; return-probe delay can mask further
empty checks. All observations and limitations are retained.

The next substantial supported hypothesis is the shared ring wake protocol:
Waiting is published before configured spinning, so active readers can cause
producer futex wakes. The LL1 overflow repair remains separately unvalidated
and unapplied; retained live queue state includes249callbacks. Historical LL1
results didnot establish pipeline improvement/parity. A bounded, reviewable
scope proposal is `cq-service-observe/scheduler-proposal.md`; the existing
plan excludes foundation changes. No scheduler/ring source edit or LL1 adoption
has been made. Full performance acceptance remains unmet.

### Broader current-build discovery pilot (2026-11-15)

While the explicit scheduler/ring scope decision is pending, ran the existing
96-case matrix on the retained build: threeFIXcorpora,fourshapes,IPv4/IPv6,
allfourbackends. One fixed-order discovery repetition with10000measured
requests/connection, standardshape warmup/pipeline/burst settings, directveth,
LL0/spin20000/ACK25ms and unchanged3sid symmetric placement. All192endpoints
delivered exactly; all3.12millionRTTs, per-connection sequences/counts/quantiles,
actualplugin/applicationCPU readbacks and configuredsettings were verified.
This is not the ten-group simultaneous-confidence/holdout acceptance and does
not cover16connection scaling or scheduled-offer loaded latency.

Pingpong p50/p99 are lower in every native-containing pilotrow, but p99.9 does
not uniformly match kernel. Loaded throughput and p50 remain worse across
corpora and families. Native pipeline/kernel throughput ratios span0.721–0.829;
sustained0.782–0.819. Burstthroughput is similar under the fixed burstshape,
but tail/medianlatency is not uniformly better. All individualrows are retained
in `broad-pilot-current/rows.tsv` and per-connection details in rows.json.

Two largest observed tails are IPv6 order/native/pipeline9.448ms (96samples
above1ms) and IPv6 marketdata/native/burst5.176ms (402samplesabove1ms). No
sample exceeds10ms in thispilot; that is not rare-stall absence. Both events
remain unattributed and retained. A narrowly instrumented followup counts
successor deferred-ACK queue enqueue/full/retention-refusal outcomes in those
two rows across allfourbackends, to assess whether the existing bounded queue
creates pressure. No capacityincrease or productionedit follows without evidence.

The targeted deferred-successor diagnostic completed8cases/16exactendpoints.
Onlytwo successful successor enqueues occurred, in marketdata-burst's native
client. No queue-full or retention-refusal drops, unknownbranch outcomes or
observererrors were observed; kernelcontrols were empty. The prior9.448ms and
5.176ms events didnot recur (instrumentedmaxima<0.75ms). This doesnot attribute
or discard the originals, or cover everyRx admission path. No queuegrowth or
ownershipredesign is justified. Evidence is under `deferred-ack-pressure/`.

### 16-connection retained-build discovery (2026-11-15)

Completed all96cases/192endpoints across threecorpora,fourper-connection
shapes,bothfamilies,allfourbackends with16connections each. All15.36million
RTTs and everyconnection's progress/counts/quantiles verified. Settings, full
offloads/channels/kerneloptions,MTU/namespaceidentity,3slots and actualappCPUs
match controls;15frozenclosurefiles unchanged. Noexclusions,builds ortraces.
Onefixed-orderpilot is not simultaneous-confidence/holdoutacceptance.

All16-stream pingpongnative-containingrows have higherp50 and lowerthroughput
than kernel. Native/native throughput ratios span0.744–0.903(pingpong),
0.616–0.980(pipeline),0.633–0.878(sustained),0.756–0.849(burst). Fullrows and
perconnectiondata are under scaling16-current. Fournative/native rows have
>10ms samples: order/pipeline/IPv6 max18.346ms(128samples),order/sustained/IPv4
14.347ms(512),updates/sustained/IPv4 12.272ms(122),updates/sustained/IPv6
10.184ms(40). Matchedkernel rows have none; originals retained/unattributed.
No>100ms sample in thisfiniteexposure is not rare-stallabsence.

The existingfeedback/burstmeasurement resets lateoffer scheduling and lacks
scheduled/admitted/completed timestamps and exactusefulFIXframebyte rates.
A common benchmark-only extension is now being implemented from the explicit
proposal in scheduled-offer/design.md; these oldrows remain correctly labeled.
No scheduler/ring edits; the separatefoundation scopequestion remains pending.

The bounded16connection successor-pressure followup completed8cases/16exact
endpoints. Native servers queued3successors(orderpipelineIPv6) and5(order
sustainedIPv4); othernative endpointszero. No capfull/retentionrefusal/unknown
outcomes, allkernelcontrols empty, allobserver summariesvalid. Original18.346/
14.347ms tailsdidnotrecur; instrumentednative maxima1.516/5.632ms. No queue
growth or ownershipchange justified. Originaltails remain unresolved; artifact
`deferred-pressure16/decision.md` closes this finite diagnostic branch.

### Shared scheduled-offer measurement and benchmark failure drain (2026-11-15)

Implemented common fixed-rate offers with immutable sharedmonotonic origin,
explicitpendingcap, scheduled/admitted/completed records, partialfailureCSV and
exactvalidatedFIXframebyte counts. Legacy feedback semantics preserved; shared
bytecounterwork requires a fresh baseline. Source/patch/build identities and
full decision are in scheduled-offer/decision.md and validated/.

The first new overloadgrid found benchmark teardown finalizedHub before terminal
FIX callbacks drained; a queuedLink destructor later accessed the destroyedHub.
Kernel-client/native-server hit wrapper150s timeout. Reset-only was rejected and
neverrun. Retained repair waits explicit terminalcallbacks with Mx alive; server
uses actualacceptedcount after listenerbarrier. No retries/foundationchanges.

Final warning-free optimizedbenchmark d85e26f024604174ad09636e7b03aa81ea16f1485b48b6781af4715891faed1c
passes48scheduledcases(120000RTTs),12legacy(48000),6independentwirebytecases(7200),
all4expectedoverloads, fullpipeline/no-response overflowtimer, partialaccepted
server, refusedclient and listenerfailure. Everyrequired terminaldrain completes;
old timeout retained. Sixinvalidconfigs and parsercorruption checks also pass.
Valgrind --fair-sched=yes passes6endpoints with0errors/0definite/indirect/possible
lost. DefaultValgrind native run timedout and remains incomplete leak evidence;
its live snapshot and forcedtermination reports are retained without exclusion.

No productiontransport/foundationlibrary changed. Generatorheadroom calibration,
equaloffered-load grid, repeatedconfidence/holdout and performanceparity remain
unmet; this is measurement correctness progress, not performance acceptance.

### Unloaded generator calibration and equal offered-load pilot (2026-11-15)

Added a shared benchmark-only calibration mode using the same immutable offer
schedule, timestamp storage, clock conversion and three-slot ZiMultiplex. Only
zfixbench was rebuilt with optimized Clang; transport/foundation DSOs are unchanged.
The new executable is ba59381fdd4fac3b30d98b9dbb7c539e7f3378ff099e2c05330bc4a66be487d8.
Boundary/invalid-config checks, eight normal four-backend IPv4/IPv6 smoke cases
and a fair-scheduled Valgrind calibration pass. See generator-calibration/decision.md.

All 81 frozen unloaded cases completed 9,936,000 offers across 1/4/16 connections,
24–240k aggregate offers/s and three repetitions. Maximum sampled pending count
188 versus cap4096; maximum final-record overhang 316,063 ns. This demonstrates
finite unloaded generation above the pilot's 192k maximum, not in-run generator
headroom. Generator lateness reached 9.861 ms, with 1,846 samples above 1 ms;
none exceeded 10 ms in this finite exposure. No causal attribution or exclusion.

The full 192-case equal offered-load discovery pilot completed and independently
verified every planned record: 41,472,000 records, including all partial failures,
and 21,714,596 completed measured replies. All settings, per-connection progress,
raw schedules/quantiles, exact useful FIX bytes, CPU readbacks and terminal drain
were checked. There were 118 complete cases and 74 pending-cap overflows, no other
failures or outer timeouts, and no exclusions. Complete/overload totals: kernel
33/15, native-client29/19, native-server30/18, native26/22.

At 96k aggregate requests/s, kernel completed all six corpus/family rows while
native/native completed five (order/IPv6 overflowed). At 120k: kernel six,
native-client five, native-server six, native/native three. At 144k: kernel three,
every native-containing combination zero. At 168k/192k all combinations overflow.
Finite completion does not prove sustainability: one kernel 144k row completed
at only 137.8k/s with 55 ms loaded median. No author latency SLA was inserted.

At 24k native/native loaded p50/p99/p99.9 are lower across all six rows; above
that rate tail comparisons are inconsistent. Native order/IPv6 at 120k completed
with a 122.054 ms maximum composed of 120.919 ms admission delay and 1.135 ms
service delay. Keep this offered-backlog evidence separate from earlier unpaced
service stalls. Full rows, useful byte rates, raw failed offers and interpretation
are in offered-load-current/decision.md and results.json.

This is one discovery group per row, not repeated confidence or holdout acceptance.
Loaded 1/16-connection scaling, rare-stall gates and full parity remain unmet.
The next bounded diagnostic measures redundant TLP timer updates in plugin code;
no foundation edits or performance claim follows from a source-only hypothesis.

### TLP timer frequency diagnostic (2026-11-15)

Completed and independently verified eight corrected instrumented cases, sixteen
endpoints and 200,000 measured replies. All kernel controls are empty; native
observer counts reconcile with no residual state or runtime helper errors. At
24k aggregate offers/s, unchanged and still-armed TLP updates are only
0.0184–0.3167% of selections across four native endpoints (0.000250–0.006114 per
accepted DATA). Feedback ping-pong has one out of 3,004 at every native endpoint.
The joint table distinguishes two unchanged-but-unarmed selections from actual
redundant updates. These observations include setup/warmup/drain and are affected
by probes; timings are not performance evidence.

End this bounded branch without a production timer edit. A read-only correctness
review identified a conditional guard and the queued-expiry regressions it would
need, but the observed frequency does not justify it as a gap-closing candidate.
All connection-timer insertion self samples were only 0.66–1.29% in older profiles;
this is not a measured exact savings bound. Evidence and failed observer/setup
attempts are retained in tlp-reschedule-observe/decision.md.

A single current-closure profile refresh is being prepared to address the age of
existing CPU profiles. No foundation change is authorized by this diagnostic;
the separate scheduler/ring scope question remains pending. Full parity remains
unmet, and no supported plugin-local change currently explains enough removable
work to close the loaded gap.

### Current-closure CPU profile refresh (2026-11-15)

Completed the three frozen selectors and four native endpoint profiles, with
exact delivery/drain at all six endpoints. Independent verification reconstructs
all 1.2 million RTTs, per-connection sequences/quantiles, useful byte accounting,
settings and CPUs. All 14 frozen ELFs match loader and actual MMAP identities;
reported and independently decoded samples agree, with zero LOST records.

Whole-process samples number 1658/1659/2450/2382 (mixed client/server, native
client/server). Ring-wait self shares are17.37/17.66/29.80/26.83%; crucially,
83–100% of those samples are on the dedicated zpktTx sender, none on Rx. Do not
call this entire bucket removable throughput-critical work. Rx FILL replenish
and receiveQueue remain visible, as do Rx/Tx scheduler publications. The new
profiles do not justify reopening rejected batching/publication/counter edits
or establish a new material plugin-local parity path. Unresolved addresses are
1.93–2.83%; whole-process user-only199Hz sampling includes startup/report/drain
and omits kernel CPU/sleeping time. No instrumented timing is an acceptance result.

The analyzer initially expected ioRx/ioTx names; actual :1/:2 names follow the
scheduler constructor before ZiMultiplex's fallback. Retained metadata-only
correction resolves all slots on their requested CPUs without rerunning traffic.
Header-only perf warnings are explained by the installed Ubuntu printing path's
zero feature-size initialization. Independent raw attribute/ID/record decoding
confirms event and sample interpretation; exact source/tool evidence is retained.
No production/library change or perf rebuild was made.

Decision/evidence: current-profile-refresh/decision.md, compact.json and
header-diagnostic/README.md. This closes the bounded refresh. Full parity,
required repeated/holdout/scaling/rare-stall gates remain unmet. There is no
currently supported in-scope change with demonstrated savings sufficient for
the loaded gap; this does not prove parity impossible. The concrete separate
scheduler/ring proposal remains pending its scope decision and has no measured
speedup claim. Do not substitute indefinite minor edits or repeat discovery
runs for that decision or for the original acceptance target.

### Persistent-topology rollback rehearsal (2026-11-15)

A requirement audit found that the plan's rollback rehearsal remained unexecuted
and could proceed within the existing scope. Reused the frozen optimized binary
without any build or library/benchmark/shared-fixture changes. Each IPv4/IPv6
fixture retained the same namespaces, interface identities, addresses, routes and
static neighbors while native/native finished and fresh kernel/kernel started.
FIFO barriers establish both native normal exits before kernel startup and kernel
server readiness before its client. Live XDP IDs were observed through netlink
notifications and absent before kernel startup; no external detach/reset command.

All eight endpoint phases delivered exactly, with four complete terminal drains
and empty errors. Independently verified 160,000 measured replies, all connection
sequences/quantiles, per-phase useful bytes and backend/CPU identities. The first
verifier incorrectly required identical wire-byte totals across distinct runtime
SendingTime values; its failure and source-based correction are retained. No
workload rerun or output modification followed. Cross-phase byte equality is not
an application contract; each phase's exact accounting remains checked.

Documented Returning to kernel TCP in zutcp/README.md. Normal process exit plus
source-verified stop/retirement gates and release-active pool assertions supplement
post-exit snapshots; the snapshots alone cannot distinguish explicit release from
OS reclamation. The rehearsal does not prove in-process switching, concurrent
foreign-XDP replacement, every fault path, or absence of retirement observation
retries. Rerun on a final candidate if later changes affect lifecycle.

Evidence: rollback-rehearsal/decision.md, lifecycle-review.md and results.json.
This is a completed in-scope operational deliverable, not performance acceptance.
The separate foundation scope question does not prevent remaining independent
coverage; the explicitly planned bounded64/128-connection discovery is next.


### High-connection discovery and first-fault attribution (2026-11-15)

The frozen64/128-connection,IPv4/IPv6,all-four-backend discovery is complete:
16attempted,9complete,7failed,0invalid,0unrun. The unchanged optimized Clang
closure ran order traffic with pipeline32,2000measured+256warmup per connection,
reserve4096,three slots,LL0,spin20000 and ACK25ms. No retries or pool growth.
Raw-CSV revalidation verified1,408,000 measured replies in the complete cases;
all32endpoints reported stopped==expected, including all14failed endpoints.
All fixtures exited normally; failed cases retained exit1/exact0 and partial
progress, with no outer timeout or failed-prefix timing promoted to success.

All four kernel cases completed. At64connections all IPv4 cases completed;
IPv6/native-server failed with server tx-fault and client session failure.
At128connections every native-containing case failed in both families.
Native-client first faults were receive on the client and session on the
server; these per-process logs do not establish global
chronological order. Native-server first faults were server tx-fault/client
session. All-native128 recorded Tx faults on both endpoints for IPv4 and client
tx-fault/server session for IPv6. Five failures occurred during warmup; the two
all-native128rows made partial measured progress before failing. The full
endpoint IDs,sequences and drains are linked in scaling-high-current/failures.md.

A separate high-scale-fault-observe reproduction of IPv4/native-server128
confirmed application Tx-provider exhaustion: the cold allocation-null probe
recorded count=1024,used=1024,active=1,tx=1,head=0, then tx-fault on the same
TID1884343. The first printed server failure was id113,sequence0. This ties
that diagnostic failure to a full active application Tx pool; reserve4096 does
not describe the individual provider's1024slots. It does not prove a common
cause for all7discovery failures. The receive-failure cause remains under
investigation. No production change or timing acceptance follows from the trace.

Evidence: scaling-high-current/decision.md,results.json,failure-revalidation.json
and the raw linked endpoint outputs; separate active diagnostic evidence is in
high-scale-fault-observe. The discovery manifest was closed after checking for
live writers. Single short feedback observations do not satisfy confidence,
holdout,sustained-capacity,rare-stall or full performance acceptance. The failures
are retained repair evidence, not grounds to exclude workload rows or grow pools.


### FIX held-queue ordering repair and scaling replay (2026-11-15)

The unchanged-closure receive probe classified the original native-client128
first fault as body validation, not missing context or PossDup rejection:
FIX sequence2 carried business ID9 where1 was expected. A separately declared
kernel-server capture reproduced the shape and located it before native-client
reception. All128 TCP flows had valid packet/FIX checksums, contiguous captured
payload, no conflicting/repeated bytes and no partial final FIX frames; capture
reported0drops. Requests were ordered, but three response streams rotated IDs
4,1,2,3;3,1,2;2,1 under increasing FIX sequences. This did not justify changing
native receive backing. Evidence: high-scale-fault-observe/receive/wire-findings.md.

Source cause: application Busy/Held callbacks queued bodies on Tx, but
Link::queued always posted its queue-presence update. A Ready handoff and newer
submission already queued ahead of that update could bypass older bodies.
The first attempted unit fixture incorrectly assumed job counts after admission;
it failed with both implementations and is explicitly invalid as repair evidence.
The corrected test brackets the actual public Ready handoff and proves both
selection and published body/FIX-sequence order fail under the original header.
The retained fix updates queue presence directly when already on Tx, otherwise
posts as before. Publication remains scheduled and bounded. No new storage/API.

Built optimized Clang Zfix src/test and the explicit zfixbench target. Full Zfix
unit/schema target passes:30programs,396top-level TAP tests plus compile checks.
The first bench default target attempted unrelated codec link targets using old
sanitizer objects and failed; retained bench-build.log documents this. No such
consumer/dependency was rebuilt. The required explicit benchmark target builds
cleanly, and all14frozenELFs pass sanitizer-symbol/loader identity checks.
Only zfixbench changed; the13DSOs remain identical to the prior closure.
New benchmark SHA256:dfae5e56389824999f99fa02d29f4af9ece23fcc350fac0dac36c8fb495835a5.

The identical16-row64/128/IPv4/IPv6/four-backend development replay completed:
10complete,6failed,0invalid,0unrun;1,920,000 measured replies independently
verified in complete cases. Both formerly receive-failing native-client128rows
now complete, and no receive-validation first fault occurred. Six runs still
report Tx faults/session fallout; each needs retained failure treatment, not a
successful-prefix latency claim. All32endpoints fully drain. The independently
confirmed active1024-slot provider exhaustion remains the next repair; the
six new generic Tx logs alone do not prove every exact initiating error code.

Loaded performance remains below target. In the successful128-connection rows,
native-client achieves84.5k/s IPv4 and83.2k/s IPv6, versus146.3k/s and146.2k/s
kernel; p99 is49.4ms/51.3ms versus30.1ms/29.0ms. These short feedback discovery
observations are descriptive, without confidence/holdout or capacity acceptance.
Evidence: queue-order-repair/regression.md,decision.md,manifest.json,
scaling/results.json and retained raw outputs. Existing full performance goals
remain active; no scheduler/foundation rewrite or weakened acceptance follows.


### Application Tx allocation pressure repair (2026-11-15)

Implemented a caller-owned Zi asynchronous allocation request with exact reserved
backing and a cancellation acknowledgment that drains earlier grant callbacks.
Zutcp queues producers FIFO on mx Tx and services actual caller returns plus
nonzero kernel CQ batches; failed allocation does not schedule retries. A shared
Waiting/Posted gate claims notification lifetime before accessing Stack and
holds shutdown until the queued task drains. Zfix treats temporary native
allocation pressure before encoding, preserving body/sequence/original-time
state and resuming through writable_, including initial Logon. Stop, epoch and
replacement cancel/discard stale requests and grants. No pools grew; no new
Zpkt completion callback or scheduler/foundation rewrite was introduced.

Optimized Clang necessary closure rebuild passes without warnings, using one
eight-job jobserver, -O3 -DNDEBUG and no ASan/LSan. Two intermediate build
failures are retained: Zi typeinfo export visibility, then ownership/alignment
in the new managed test fixture; both repaired. Zi 152, Ztcp 7, Zpkt 10,
Zutcp 249 and Zfix 401 top-level TAP tests pass, plus FIX compile checks and
both native provider integration cases. The actual one-slot pool regression
covers FIFO reservations, separate app/mx Tx slots, no-traffic return, cancellation
and both kernel/caller lease orders. Targeted ZiIOBufTest/ZfixWireTest Valgrind
runs report zero errors and zero lost/possibly-lost bytes (reachable framework
caches retained). All checks terminated before timing.

Frozen benchmark SHA256:
5ba54ba884cf8e3e51464c5484fa4faf92ed70f8c64c6bdded61547980a39aef.
Only libZi, libZutcp, libZfix and the benchmark differ from queue-order-repair's
fourteen-ELF closure. Same fixed 16 scaling rows, settings, pools and backend
order: 16 complete, 0 failed, 0 invalid, 0 unrun; 3,072,000 measured replies
independently verified; all32 endpoint drains complete. The prior replay had
10 complete and6 failed. There are no incomplete prefixes promoted to success.

This removes the reproduced fatal pressure behavior from these discovery rows,
but does not achieve performance parity. At128 connections native-containing
cases deliver77.8–83.6k replies/s versus138.3–144.3k/s kernel. IPv6 all-native
p99 is85.34ms versus28.85ms kernel. These single development feedback runs have
no confidence/holdout/sustainable-capacity acceptance claim. The next supported
step is high-scale cost attribution on the corrected closure, including actual
allocation-wait service and protocol/owner dispatch. Prior four-connection
profiles cannot establish the new high-scale pressure cost. Full original
performance goals and final TCP/lifecycle acceptance remain active.

Evidence: review_context/zutcp-stack-audit/tx-allocation-pressure/decision.md,
manifest.json, scaling/results.json, scaling/drain-check.json and raw linked
outputs. The CQ loop grants at most64 per blocked provider per pass; total work
scales with configured blocked-provider count, not a claimed global fixed budget.

Closed allocation-pressure evidence: 684 files; manifest SHA256
3762327171bfdc2ae38e4a5355052b4338df04de6f0403820c5117613dc7bbb6. All file hashes, final loader identities and 17 source
identities verified after workloads and observers terminated.
