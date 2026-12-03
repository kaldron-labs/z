# Zutcp execution status

## Publication complete — 2026-11-14

The author's current endpoint is complete. Commit `fec7a2c4f5b2d8fe70e7e116340f995a9b7fed05` was pushed to
`origin/work`; `git ls-remote` verified that exact remote head. The tracked
worktree/index is clean. Stop implementation work here: performance tuning is
a separate future plan, as the author directed. Physical Ethernet acceptance
remains unverified; this is not a full physical Phase 8 certification.

Audit covered all 183 C++ files across Zi, Zpkt and Zutcp roles. Current validation:
Zi145 unit cases plus38 integration cases and residue helpers; Zpkt9 unit and7
privileged cases; Zutcp236 unit and108 native cases with zero skips;36 independent
Linux-peer cases. Optimized -O3 -DNDEBUG -pg closure has no sanitizer symbols,
15 short functional FIX rows passed, nine independent capture analyses passed,
and30 role profiling files were retained. No dependent libraries were rebuilt.
Only current source/docs/build inputs were committed; private plans, captures,
logs, build products and scratch reports remain outside the published commit.
Final evidence: review_context/zutcp-execution/phase8-current/guidelines-audit/.
Older active-work/no-commit/process instructions below are historical.


## Latest author steering — audit and publication

The author requested documentation, commit and push of Zutcp and Zpkt after
functional verification, then a stop before a separate performance-tuning plan.
The subsequent audit request explicitly adds **Zi** to the docs/AUDIT.md audit
and repair scope. This supersedes the earlier Zi source freeze only for these
authorized repairs. Zu/Zm/Zt/Ze/Zf remain frozen (486 baseline files unchanged;
32 authorized Zi deltas at the pre-sync checkpoint, zero unexpected deltas).
No potential dependent libraries are to be rebuilt for this work. Ztls/Ztcp are
optional consumers, not Zutcp dependencies.

Current audit repairs are applied in the actual workspace: typed I/O/formatting,
ZiFile, async value-owned logging, concrete NHeaps, declaration/naming/layout
repairs, and Zi's event-driven local Tx sync join with a saved-context guard.
Root is performing scoped validation; no commit/push has happened yet. Current
ASan configuration was regenerated with z.config -c and exact config comparison
passed. Separate optimized/profiling closures need refreshing after the audit;
all pre-audit timing/profile source hashes remain historical observations.
Physical Ethernet acceptance remains unverified; do not claim full physical
Phase 8 acceptance or a performance advantage from veth fixtures.

Latest evidence: review_context/zutcp-execution/phase8-current/guidelines-audit/.
All older live-process, no-commit-request and Zi-frozen statements below are
historical and superseded by this steering where they conflict.


Updated 2026-11-14, workspace `/home/ubuntu/src/z`. Goal active: use subagents,
read status/plan and resume `zutcp_plan.md`. Full eight-phase goal is incomplete.
No commit/PR requested. Full system/network/sudo authorization persists; do not
prompt interactively for actions already authorized.

## Controlling scope

Read current `zutcp_plan.md` and relevant repository guidance before changes.
Keep **zu/zm/zt/ze/zf/zi frozen**, including APIs/tests/docs/build inputs. Required
rebuilds and existing tests are allowed. Mandatory baseline: 518 files in
`review_context/zutcp-execution/zm-revert-current/frozen-core-source-sha256.json`.
Latest verification matched all files. Historical 19-file baselines are obsolete.

Zm scheduler extension is reverted; `git diff --exit-code -- zm` is empty.
Use existing `Zm::now()` and mx `add()`; no replacement clock/wait subsystem.
Frozen Zi baseline includes requested inline atomic-reference `rxUp()/txUp()`
accessors replacing down helpers. They are mutable shared/contended atomics,
not thread-owned state; prefer Rx/Tx owner when convenient. Do not revert them.

Live path: mx Rx/Tx -> Zutcp/Stack -> Zpkt -> NIC. No kernel UDP fallback.
Zpkt stays thin, Zi-free, preallocated/lock-free, raw alloc/free/send/Rx/wake;
no adapter/worker/Tx-completion callback extension. Zutcp supplies providers to
mx and never calls mx allocator factory internally. Direct Connection/mx plugin
pointers remain; backing retirement is independent of Zi metadata/owner lifetime.
Transport closure stays Zi/Zpkt plus explicitly authorized OpenSSL libcrypto via
CRYPTO_LIBS for HMAC-SHA256. No Ztls/SSL dependency.

Reuse Clang/debug/ASan/ZDEBUG, `ASAN_OPTIONS=detect_leaks=1:abort_on_error=1`.
No clean or build-type change. Regenerate Makefiles with z.config -c retaining
the current configuration, as authorized. Follow dependency order/reuse/freeze; max eight total compiler jobs. **Never edit compiled inputs while
any compiler is live.** Preserve unrelated worktree/test residue. Archive this
work's closed logs with byte/hash verification before deleting exact originals;
never archive/delete live logs. Hard tabs past column8 and98-column C++ limit.

## Current position — 2026-11-14

Phases 1–7 are complete; Phase 8 is active and incomplete. Standard TCP wire
conversion is implemented. Intermediate codecs, CID/peer-PN wire state and the
extra64-byte reserve are removed. Whole-original backing/send policy remains.

Prior functional checkpoint:23 unit programs /236 cases,9 native/Zpkt programs /
117 cases,36 Linux interoperability cases and8 selected optional Ztcp/Ztls
profiles /16 endpoint TAP cases passed. See unit-finack-green, native-finack,
kernel-36-closed and selected-apps under phase8-current. Those optional consumers
were checked only after TCP acceptance; they are never Zutcp dependencies.

The required concurrent FIX matrix then exposed a Core Reader wakeup bug. All
request bytes had arrived and were ACKed, but159 bytes remained in an armed
Reader without a pending Rx turn. Closed GDB snapshots distinguish it from loss
or an idle recovery timer. The reviewed fix schedules another bounded async Rx
turn with existing generation/disconnect/abort guards. Existing partial-read unit
coverage now requires self-resume instead of supplying a manual notification.

Current repaired-source evidence:

* 23 programs /236 unit cases pass ASan/LSan. Scoped source/test/util/example/
interop/five-native/bench builds are warning-free and all freshness guards pass.
One release-only unused assertion capture was removed without behavioral change;
units passed again afterward. Closed logs/source hashes: reader-final-builds.
* 12 repeated four-connection bursts and96/96 FIX functional profiles pass.
Independent complete-bridge capture analysis passes312 TCP flows and24,960 FIX
records in each direction, exact fields/checksums/streams/FIN ACKs/drains.
All72 concurrent profiles show overlapping DATA; all24 burst profiles show gaps.
Evidence: bench-reader-matrix, bench-reader-burst-repeats, reader-builds.
* All36 Linux cases pass with all36 capture sets collected and hash-verified in
kernel-reader. No source/capture supplement was needed for this renewed run.
* Full native acceptance is open. native-reader-real passed116/117, failing only
late postclose host RST checking in IPv4 reorder. The reviewed reorder-only repair
adds actual source captures and pernamespace kernel reset counters; both exact
FIN ACKs, old-DATA source copies and unique CLOSED-trigger chains are required.
Other profiles remain strict noRST. Forty classifier vectors and both focused
families pass; the next full run passed both reorder cases.
* That next full run (native-reader-final) passed116/117; IPv4 sack-holes lost44
packets in tcpdump, while exact application bytes passed. The failed observation
is retained, not accepted. Capture repair keeps the8MiB buffer and uses snaplen2048
with verified private MTU1500, caplen==wire and frame<=1514 checks, plus complete
zero-drop footers before protocol validation. Focused IPv4/IPv6 sack-holes now pass
exact81600-byte request coverage/DSACK with no capture drops or truncation.

Current TCP gates are green: native-reader-capture passes9 programs /117 cases,
all124 capture sets collected with no supplement; kernel-reader-final passes all
36 cases with36 captures. Both inventories are byte/hash verified. Selected
optional adapters then passed8 profiles /16 endpoint TAP cases in
selected-apps-reader; only the two test executables were rebuilt. Existing Ztcp,
Ztls and Zdbus library targets were make-q0 and reused.

The FIX benchmark and independent analyzer are installed/registered. Optional
loss/reorder fixture helpers are now applied and peer-reviewed;3 positive and24
negative evidence vectors pass. They forward an unchanged observed SYNACK before
faulting actual first-request originals; no synthetic peer/application data.
All4 live recovery profiles pass in fix-recovery-check: matched kernel/native
IPv4 order loss and both mixed roles on IPv6 update reordering, complete FIX/FIN
proof and unchanged real SYNACK gate. Configuration regeneration used the
exact authorized z.config-c command and retained config.status --config bytewise;
bench build was a no-op. No optional consumer or unrelated module was rebuilt.

Clean isolated Clang release and -pg closures are built. Release:
/home/ubuntu/rebuild-evidence/zutcp-oq7-reader-final/release (warning-free).
Final pg: /home/ubuntu/rebuild-evidence/zutcp-oq7-reader-pg-clean/pg. Clang's false
shared-link -pg warning needed explicit libtool -Wc forwarding of
-Qunused-arguments;8 libraries and benchmark were relinked warning-free with no
object recompilation. Final binary/library hashes match the pre-relink records.
Actual LibZutcp has mcount instrumentation. Root task-local perf probe passes.
Ordinary gprof cannot prove shared-DSO/worker attribution; supplemental perf will
accompany per-role -pg evidence. No real release/profile measurements yet.

The initial larger release matrix stopped after9/48 profiles at four-native
order sustained, pipeline32,10,000 messages plus512 warmup. It failed promptly,
not by timeout. Failure-only benchmark diagnostics identify native producer
allocation exhaustion. Full zero-drop bridge captures have valid contiguous FIX
prefixes and ACK progress. Server snapshot: output pool4096/4096 ready, Tx owner
outstanding4313, control free0. Enlarging to16384 also fills and fails; it is not
an accepted fix. GDB proves CQ.prod8115-cons3846=4269, exactly txHeld/outstanding:
all those completions are already ready, but userspace CQ service is behind.
The64-completion poll continuation competes with producer jobs in the Tx FIFO.
No callback API, new scheduler, clock, worker or Zpkt change is authorized by this.

Before-change observations are retained: release-before12 successful rows and
pg-before12 successful rows (3 FIX corpora, pingpong/pipeline, both backends,
IPv4);24 per-role gmon/gprof reports generated. Main-text histograms are sparse
and multithreaded call counts are not reliable; DSO attribution requires perf.
All4 perf-before role profiles completed with0 lost samples and archived worker
reports. Main-text gprof histograms are sparse; no exact worker call-count claim
is supported. Perf exposes native Rx service and Tx scheduler/dispatch costs in
actual DSOs; the ready-CQ snapshot proves the separate CQ service deficit.

A narrow Stack::sendPacket repair is applied: at a fixed64-pending boundary on
Tx, reconcile a bounded ready CQ batch before unchanged credit admission. Existing
queued/timer polling remains for idle service. No callback API, producer waiter,
clock, worker, new user control, lower-module change or larger reserve is added.
Pre-change source/ELFs are in cq-service-before. This is a proposed fix under
verification, not accepted TCP completion for the new source.

Three-mode scoped Zutcp src/bench build is LIVE (root handle26963), sequential
max8 compiler jobs, logs /tmp/zutcp-phase8-cq-*-build.log. Do not edit compiled
inputs while live. Other lower libraries are reused unchanged. After build,
rerun the original4096-reserve long sustained repro, inspect pressure/drains,
then compare the12 before rows and renew functional gates as warranted. Existing
unit236/native117/Linux36/selected8 checkpoints precede this CQ repair. Preserve
all failure artifacts and source/build boundaries; no unrelated dependent build.

Physical Ethernet acceptance remains unproven: no usable owned physical peer has
been identified. Veth and the control ENA interface are not physical-peer proof.
The full plan and goal remain active; do not mark Phase8 complete.

Historical acceptance checkpoints follow; their broad dependent/root build
commands and old phase positions are not current execution instructions.

Current acceptance checkpoints under `review_context/zutcp-execution/`:

* `resume-validation-current`: root default `make -j8` PASS after scheduler
  rollback/accessor change, no compiler warnings/errors; frozen518 match.
  Root session80778 and all old baseline handles are terminal. Do not restart.
* `close-repair-current/results.json`: source/dependent builds PASS; ASan/LSan
  units23programs/199cases; focused3programs/39cases; full11programs/71cases PASS.
  Mapped FIN drains admitted DATA, preserves armed reverse reader, retires owners
  after both FIN directions/final ACK acceptance, and publishes bounded history.
  Explicit local close abandons only a completed reader's in-order bytes while
  preserving pending reassembly. This fixes TLS close_notify deadlock proven by
  packet+gdb evidence. Four completed-reader and four actual final-ACK-loss cases
  cover both IP families/initiating roles. Initial loss fixture route collision
  fixed using bridge .20/.21 rather than outer .10/.11. Failed logs preserved.
* `fin-window-current/results.json`: source/dependent builds PASS; ASan/LSan
  units23programs/200cases; focused3programs/43cases; full11programs/75cases PASS.
  Exact-window original DATA excludes FIN; queued FIN waits for its own sequence
  credit and participates in zero-window persist. Four wire-driven live cases
  gate reopening through FIFO after actual zero-windowACK/persist, then require
  positive reopening before standaloneFIN. Full wire evidence for all4cases and
  all4cumulative finalACKloss cases archived with SHA256s. Frozen518/closure pass.

Earlier close successful fixture dirs were cleaned before raw archival; its TAP
verified runtime checks. Current FIN checkpoint retains cumulative raw close-loss
captures with unchanged close implementation. Artifact collectors completed.
All accepted logs/source snapshots/diffs/hashes are in their checkpoint dirs.

Closed ring: default4096, fixed inline slots, intrusive hash/FIFO over same record,
no per-close allocation/time eviction. IDs/order survive same-instance restart
and stopped resizing (newest records retained). Current intermediate CIDs/nextPN
are bounded evidence, not owner refs; remove them with envelope in Phase8.

## Whole-segment admission accepted; reset slice next

`segment-admission-current/results.json` accepted: source/dependent/top-level
builds PASS without diagnostics; ASan/LSan units23programs/202cases; focused
3programs/43cases; full11programs/75cases. All518 frozen hashes and closure match.
Direct short-ingress edge expansion is test-only; production header exactly
matches full75 pass. Eight cumulative wire sets archived with SHA256s.
Before/after tar, diff, source hashes and all stage logs are recorded.

Gate precedes duplicatePN/headerACK/window/envelopecontrols; DATA+headerFIN span
excludes envelope bytes. Rejected persist forces currentACK/window without PN
commit. Actual short ingress covers wrap/overlap/clipping, zero-window DATA/FIN
rejection before original Tx backing retirement, original Rx addresses and valid
empty-segment exactlyonce release. No current build/test/collector handle live.

## RST accepted; unpublished setup history applied

`native-rst-current/results.json` accepted: corrected source/dependent/top-level
builds PASS, ASan/LSan units23programs/203cases, focused3programs/47cases,
full11programs/79cases. Frozen518/closure checks pass. Twelve current rawwire
sets archived. Initialcompilefailures (protectedabort hook, plainIOBuf fixture)
and oldtimeoutpeerup expectation failures preserved; corrected fixtures retain
listener/snapshot, packetservice and originalbacking invariants.
Meaningful abrupt close/native reset/policyexpiry sendsnonreliablecontrolRST;
receivedwindow-qualifiedRST aborts beforeACK/control effects, no reflection;
gracefulcompletion sendsnoRST. Currentcarrier remainsCID/PN intermediate.

`unpublished-history-current/results.json` accepted: source/dependent/top-level
PASS; ASan/LSan203units, focused47, full79. Native owner-local tuple snapshots
publish before failcallback/destruction evenwithoutmx; validIP/port required,
callbacks/pluginflags remainmx-only. Active/passivetimeout v4/v6history checks pass.
Frozen518/closure pass,12wire sets archived. Initialauto-key compilefix preserved.
Allhistory builds/tests/collector handles terminal.

## Native half-close proof accepted; abort-entrypoint audit next

`native-half-close-current/results.json` accepted: module/top-levelPASS no
diagnostics; nativepair16PASS, full81PASS ASan/LSan. Unchangedlibrary/unit targets
no-op, accepted203unitresult retained. Frozen518/closure pass. Fourteencumulative
wire sets archived. Optional sample --wait-eof preservesCOUNT/defaultstreaming/
framing and provesnewpositiveecho DATA aftercompletepeerEOF in v4/v6. DraftTxflag
read inRx removedbeforeapplication. Allbuild/test/collector handles terminal.

The requirement audit (`native-half-close-current/phase4-requirement-audit.txt`)
finds furtherindependent gaps, not newrequirements: publicationreject/directnative
abort bypassRST; fatalinvaliddata onlysetsClosing/canceltimers withoutboundeddain;
directnative lifecycle lacksclosedring (HubretireLinkRoutes noop, ServerCID
 tombstones only; Connectionsretire covers onlymapped/internalnative owners).
FullStackstop gatespacketservicebeforeabort; preserveexistingquiesce behavior,
do not inventgracefulstop gate. RemainingISN/reuse/backingdecisions stillpending.

Subagents resume_audit/tls_failure prepare /tmp-only source+tests for meaningful
abort-entrypoints and fatalinput retirement. PreserveTCP TimeWait/Closed and
mxfinishingRSTsuppression, no peerreflection, owner-directed drain, nofrozenAPI
ornewcrypto/timerwork. No newabort repo edits yet. Parent will review beforeapply.
After that, directnative closedhistory/retirement remains separate actualscope.

Focused packet command:

```sh
sudo -n unshare --net bash review_context/zutcp-execution/privileged-fixture.sh \
  bash zutcp/itest/zutcpipfixture.sh bash zutcp/itest/zutcpmxfixture.sh \
  env ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 \
  bash -c 'cd zutcp/itest && prove -v zutcpmxtest zutcpstacktest zutcptlsapptest'
```

Full suite uses same fixture chain with `prove -v zutcppairtest zutcppooltest
zutcpstacktest zutcpiptest zutcpmxtest zutcpapptest zutcptlsapptest
../../zpkt/itest/zpktpackettest ../../zpkt/itest/zpktfiltertest
../../zpkt/itest/zpktlooptest ../../zpkt/itest/zpktwaketest` from zutcp/itest.
Capture completed regular fixture files before success cleanup; exclude FIFO.

## Remaining work and unresolved decisions

Continue Phase4 native abort/history gaps, SYN/ISN anchoring,
closed tuple reuse and pending native setup snapshots, then Phases5-8 per plan.
Local generation guards are not wire-incarnation protection; byte offsets remain
relative until anchoring. Do not mark Phase4/eight-phase goal complete now.

The author resolved positive-window handling on2026-11-13: send the whole original
packet (the1000byte example), without splitting backing, when a positive window
allows output; zero-window handling still stalls/persists. Implement this policy
with actual byte accounting and preserve the one-buffer/one-packet restriction.

The author resolved HMAC on2026-11-13: Zutcp may use OpenSSL libcrypto directly
for HMAC-SHA256 via existing configure.ac CRYPTO_LIBS/CRYPTO_CFLAGS. Regenerate
Makefiles with z.config -c, retaining current Clang/debug/ASan configuration.
Both previously pending author decisions are resolved; no interactive approval
is needed for their implementation. Lower-module freeze remains unchanged.

Independent Phase4 work can proceed. No new lower-layer/performance/clock gates.
Earlier detailed handover and all continuation records are preserved verbatim in
`segment-admission-current/status-before-consolidation.md` (see SHA256 alongside).

## Meaningful abort accepted; direct-native history building

`meaningful-abort-current/results.json`: source/dependent/root builds PASS without
diagnostics; ASan/LSan units23programs/206cases, focused3programs/53cases,
full11programs/87cases. All518 frozen hashes/closure match; 20 completed cumulative
wire sets retained (18 focused). All these handles and collectors are terminal.
Initial fixture compile failure (missing CRTP callbacks) is fixed and archived.
Closed logs were copied byte-for-byte and hashed before exact originals removed.

Native abort intent gates delayed endpoint readiness and ingress; public client
abort, server publication rejection and fatal DATA send RST before existing drain.
Repeated client abort coalesces retirement while preserving every completion and
reentrant connect ordering. Completed native FIN cleanup suppresses RST. Six live
cases prove NULL-factory rejection or actual retained-OOO/conflicting-FIN abort,
proper terminal callbacks, original pool release and fresh listener exchange.

## Direct native retirement/history accepted

`direct-native-history-current/results.json`: final source/dependent/root builds
PASS without diagnostics; ASan/LSan units23programs/209cases, repaired native
pair16cases, full11programs/91cases. All518 frozen hashes and closure match.
Twenty-four completed cumulative wire sets are retained. All build/test/collector
and independent debugger sessions are terminal. No compiler/test live now.

Native completion waits for empty reader, accepted peer-FIN ACK, local-FIN ACK
and no unacknowledged ranges; peer EOF permits new positive output. Common owner
drain publishes history once before callbacks, with actual server packet tuple
under wildcard binding. Private Connections publication is removed. Native
public graceful disconnect stores every completion in the existing Rx queue and
uses FIN recovery/close policies; repeated close does not force early retirement.

Four live cases destroy the active full owner before FIFO releases real finalACK
loss, then prove same-id/advanced-PN ring response. A second flow on the same
listener/Stacks retains unread reader and application wrappers until explicit
reader release; routes/timers/server ownership then retire independently.

Initial nativepair exactecho/disconnect hangs exposed cancellation of legacy
Close timer holding the completion; repaired FIN/Rxqueue branch has queued-owner
regression. First full run's four final cleanup failures were fixture witnesses
using push without wake: debugger proved all callback/dtor counts1, witnesses
finally ran at stop. Deferred run wakes currentowner and preserves after-delete
proof. A separate halfclose pcap dropped1kernelpacket; buffer8192KiB retains the
strict zero-drop gate. Failed logs/dirs, gdb evidence, before/after source tar/diff
and hashes are retained. Closed log originals removed only after verified copies.

## Shared admission accepted

`shared-admission-current/results.json`: source/dependent/root builds PASS without
diagnostics; ASan/LSan units23programs/213cases and full11programs/95cases PASS,
no skips. Focused IPv4 active/passive probes PASS. All518 frozen hashes and closure
match; 28 completed cumulative wire sets retained. All build/test/collector handles
are terminal, no compiler/test live. Initial live fixture compile failure needed
mutable continuation; fixed test-only and failed log retained. No later unit or
library input changes invalidate the 213-case pass.

One Stack Rx ledger owns move-only tokens across direct/mapped active/passive
route/setup, existing pending CID dedup and full transport ownership. Establishment
releases pending; common history plus role endpoint/Zi/owner barriers release total
before callbacks, independently of backing and internal C++ object fences.
Configured closing telemetry is a total subset. No per-Hub limit/second registry.

Review repairs cover denied-retry old-history alias (actual current Endpoint
attempt ownership), duplicate queued connects (old-generation claim) and mixed
remote tuples (capture validated IP+port, preserve later configuration). The
redundant endpointReady runtime reset is removed; native initialized setup failure
always drains, while invalid-call rejection preserves an old active transport.

Four live family/scope cases prove pending cap with native actual Initial plus
mapped denial while total remains free, shared total across native Hubs/mapped
creation, passive two-listener refusal before factory, continued I/O, FIN slot
release with app-held wrappers, fresh opening and unchanged old record after denied
wrapper reuse/abort. Existing mapped, native history, TLS, recovery/backing and
backend regressions remain passing. Existing Hub-before-Stack stop order remains;
no broader Stack-stop hook is added.

## Next independent Phase4 slices

Read-only designs archived in shared-admission-current:
`zutcp-native-lifecycle-repair-design.txt` establishes zero/default FIN versus
explicit Hub-stop/idle RST, literal disconnect(0) callback-overload issue and new
send admission after FIN intent. Native nonzero application-error wire semantics
remain unspecified and are outside the selected repair; do not invent a carrier.
`zutcp-conservative-tuple-design.txt` outlines retained-tuple-aware client port
selection without HMAC workaround, preserving old records when binding is refused
and keeping listeners independent. Neither next implementation is applied yet. Active scratch owners:

* native_history implements zero/default graceful close, explicit stop/idle abort,
  numeric-zero callback SFINAE and the demonstrated producer-admission gap. Parent
  approved widening the existing atomic queue count to64bits with a closed bit,
  preserving unsigned queue limits and using CAS admission, not another atomic.
  FIN must wait for all masked queued/pending reservations; already admitted work
  must not be discarded on m_fin. Off-Tx retained send must reserve at entry;
  stale-generation final reservation retirement must wake a waiting current FIN.
  Normal closed refusal is benign, queue-full retains existing error behavior.
  Controlled queued-order/backing tests and independent review are required.
* resume_audit implements conservative client tuple selection in separate scratch,
  with remote-aware cold bind and successful-bind-this-attempt history ownership.
  Fixed history conflicts/exhaustion must preserve existing records/FIFO and use
  per-attempt failure, never Stack.m_error. Wildcard listeners remain independent.
  Full SYN/ISN/passive incarnation classification stays incomplete; no HMAC fix.

Remaining lifecycle audit is archived as
`direct-native-history-current/zutcp-native-lifecycle-next-audit.txt`: numeric/default
server disconnect and opt-in idle expiry can bypass meaningful native close.
Native nonzero application-error mapping is not established; no speculative fix
is applied. Read-only SYN/ISN/reuse audit is in meaningful-abort-current/
`zutcp-phase4-next-audit.txt`. No temporary ISN, crypto or backing/segmentation
workaround is authorized. Remaining decisions and Phases5-8 above still apply;
full goal remains active.

## Conservative client tuple accepted

`conservative-tuple-current/results.json`: warning-free source/dependent/root
builds PASS, ASan/LSan units23programs/217cases and full11programs/97cases PASS,
no skips. Focused IPv4 actual bind/retry probe PASS. All518 frozen hashes and
closure match; 30 completed cumulative wire sets retained. Every build/test/
collector handle is terminal. No compiler or test live now.

Actual cold active binding uses existing endpoint index + remote-qualified closed
ring with bounded49152..65535 selection. Fixed retained conflict and full-range
exhaustion report per-attempt failure without touching global Stack error/history.
Endpoint successful-bind-this-attempt persists through unbind; client history
requires both current attempt and actual binding. Refused bind cannot overwrite
an old record; valid bound unpublished history stays covered. Listeners retain
prior semantics. This is client fallback only, not SYN/ISN/passive classification.

Four policy cases test bothfamilies selection/exhaustion, owner-preserving refusal,
unrelatedremote/wildcard, unchanged record/FIFO and eviction reopening. Two real
family cases reuse a retired wrapper on49152, require bind refusal/noInitial/no
factory/slot0 in failure callback, then preserve all evidence even afterabort.
Automatic49153 exchanges exact bytes with live service and app-held oldwrapper.
Restart now uses18192+turn, retaining firsthistory acrossstop/start.

## Native lifecycle accepted

`native-lifecycle-current/results.json`: warning-free source/dependent/root builds,
ASan/LSan units23programs/224cases and full11programs/101cases PASS, no skips.
Focused IPv4 zero/default close and Hubstop probes PASS. All34 cumulative wire sets
are archived; all518 frozen hashes and Zi/Zpkt closure match. All build/test/
collector handles are terminal. Closed logs are hash-verified in the checkpoint.

Native zero/default public disconnect sequences FIN and preserves independent Rx.
One existing atomic queuecount widened64 carries admission closedbit and count;
FIN waits all admitted handoffs. Lateoffers refuse benignly, oldgeneration FIN
cannot close replacement, laststalecredit wakes existingflush, latehandoff after
abruptdrain cancels without protocol revival. Pendingcancel and repeatedabort join
existing Rxcoalescer without losing completion. Hubstop/inputfailure/connectexpiry
use meaningfulRST/drain; configuredidle uses existingtimer and remains defaultoff.

Seven new controlled tests cover actualroles, credit/backing/owner races and idle.
Four live cases cover bothfamilies zero/defaultFIN, positive reverseDATA, late
span/retained refusal, lostDATA onHubstop, survivinglistener/freshflow and independent
registeredbacking through packetservicestop. No txComplete(false) promise added.
Initial modulefixture overload failure and missing peerFINcredit unitfailure are
preserved; fixes affect only fixture and retain production visibility/windowchecks.

Next independent work is the native nonzero numeric-close and Phase4 remainder
audit. SYN/ISN/passive incarnation classification and unresolved HMAC dependency
choice remain. Positive-window whole-packet policy is now authorized above. Frozen dependencies and existingclock persist. Direct OpenSSL HMAC-SHA256 is
authorized; keep wholepacket output without segmentation. Full eight-phase goal remains active.

## Native numeric error close accepted

`native-numeric-close-current/results.json`: source/default/root builds PASS without
warnings; ASan/LSan23programs/226unitcases and11programs/105packet cases PASS, no skips.
IPv4 client/server probes PASS;38wire sets retained, all518frozen hashes match.
Full64bit localerror/application classification survives native meaningfulRST,
role drain, repeatedclose/pendingabort and latecompletion. Four live role/family
cases prove actual lostDATA/unackedspan, oneRST/noFIN/noresponse, localerror/peer0,
once callbacks, slot/history retirement, bothlisteners alive and fresh exactI/O.
Initial fixture visibility failure is preserved and fixed only in test access.
All numeric build/test/collector handles terminal; no runtime tests currentlylive.

## Current validation: positive-window whole packet

Author-specified policy applied in3sourcefiles+DataTest; before/draft/design in
positive-window-current. One original registered packet sends with positivecredit,
charges all actualbytes, saturates remainingcredit and cannot spend stalepositive
advertisements repeatedly. Zero/windowpersist, strictRx clipping, independentFIN
credit and nonnative path stay unchanged. Three new controlled cases expected229
units: ASan/LSan23programs/229cases PASS after fixture-only nativepool association
fix; original failed unit/debug logs retained. Source20718/default49620/root22324
PASS warning-free. Live twofamily patch applied; runtime still pending. Rebuilt
library links authorized libcrypto.

User-authorized direct OpenSSL HMAC-SHA256/CRYPTO_LIBS wiring is applied in
zutcp/src/Makefile.am. `z.config -c -L -D -k` with existingQuickFIX and/usr/local
PASS; exactconfigargs/config.h unchanged,518frozen match. Evidence in
hmac-isn-current/regen-result.json. Primitive/Stacklifetime/wireanchors not yet
implemented; no generated-but-unused ISN acceptance claim. Both previous author
decisions are resolved. Existing Zmnow/mx timer policy and lowerfreeze persist.

Independent native sendError falsecallback and passive retainedtuple repairs have
reviewed scratch drafts, not applied. ISN primitive scratch work underway. Full
Phase4/eightphase goal remains active; Phases5-8 untouched.

## Current combined build

To avoid repeated header-dependent rebuilds, reviewed native sendError(false)
generation-safe roleabort, passive retainedtuple pre-reservation/pre-factory checks,
and OpenSSL ISN primitive+5tests are now applied. Artifacts in
native-error-passive-current and hmac-isn-current. Second user-requested z.config-c
regen58512 PASS with exactargs/config.h and all518frozen preserved. Source29943 PASS warning-free (direct HMAC/RAND_priv_bytes symbols andlibcrypto
closure verified); defaultmodule14225 active. No compiled-input edits until terminal. Expected24programs/238unitcases,
not validated. ISN Stacklifetime/SYN anchors still unimplemented and not claimed.
Positive-window2family livepatch applied; passive realfixture is scratch underway.
Full packet target at least107cases/40wire sets, higher if passive cases land.

Concurrent ztls changes are unrelated perauthor: ignore them, preserve that work.
Do not run rootmake if it would compile/rebuild concurrent ztls; use scoped Zutcp
builds and record this scope explicitly. Existing root22324 passed before this
instruction. Latest fully accepted remains226unit/full105;229windowunits alsoPASS.

## Current validation update

Combined source29943/defaultmodule14225 PASS warning-free, ASan/LSan24programs/
238unitcases PASS. OpenSSL ISN primitive's five deterministic/entropy-failure cases
pass; Stack/wire ISN integration remains scratch only. Positive v4 actualapp/wire
probe PASS after parser corrected FIN credit to absolute window edge (ACK800+
window400 legitimately permits FIN1000 before all DATA is ACKed). Initial parser
failure/captures retained. Bothfamily positive cases passed in initialfull107.

Initialfull107 had one failure: Stack fixture expected whole8 toblock onremaining4.
Updated fixture now requires whole8 send, TxNext16/limit12/remaining0, keeps exact
backing/zeroextraallocation/recovery checks. Protected txNext hoisted in fixture;
first compilefailure retained. Corrected actualStack probe PASS all57assertions.

Concurrentztls headers now reference format_error absent from its currentlibrary;
module retry link failed only zutcptlsapptest. Per user's ignoreztls instruction,
leave it untouched and exclude that target from currentbuild/runtime verification.
Scoped six Zutcp itest targets build PASS. Unit/library inputs unchanged since238.
No rootbuild now. Previousdefaultmodule14225 passed beforethis externalmismatch.

Scoped full10program suite40451 and40set collector72252 are active, logs
/tmp/zutcp-phase4-next-full-fixed.log and-full-fixed-collector.log. No compiler live.
Latest fully accepted remains226/full105; current238unit pluswindowprobe PASS,
combined packetcheckpoint pending. Passive actual2family fixture now active on
childtls_failure, ETA5-8min. StageB production/test scratchdrafts exist but unapplied:
/tmp/zutcp-isn-integration.patch and-tests.patch; contract/ownership/testdesign nearby.
All old/currentlowerfreeze, existingZmnow clock and userdecision corrections persist.

## Accepted current scoped checkpoint —2026-11-14

Positive-window-current/results.json:24programs/238unitcases and scoped10programs/
103packet cases PASS ASan/LSan, no skips. Forty completed wire sets retained in
wire-evidence-fixed; all518frozen hashes match. Existing0/abort/history/admission
regressions and bothpositivefamily cases pass. Corrected actualStack57assertions
PASS. All build/test/collector handles are terminal; no compiler/runtime test live.
Closed logs hashverified and exact/tmp originals removed. Initial failures preserved.

Native sendError(false) generation-safe role abort and five-case OpenSSL ISN
primitive acceptance share this gate; separate resultfiles make scope explicit.
Passive2historychecks implemented but focusedactualpassiveadmission stillpending.
ISN primitive is not Stack/SYN integrated; StageB remains isolatedscratch only.
No phasecompletion/eightphasecompletion claim. Fullgoal active, neither blocked
nor complete. Bothauthorwindow/HMAC decisions resolved; nonepending.

CurrentTLS exclusion isauthor-directed: changingztls headers/library mismatch
format_error preventszutcptlsapptest link. Scoped6Zutcp itest targets PASS; ignore
ztls and do notrootrebuild it. Earlierdefaultmodule14225 PASS beforemismatch;
newfixturebuild only unrelatedTLS link failed. Currentpacket count103 excludes
fourTLS cases, adds2positivewindow cases toold105 (105-4+2=103).

Continue now:
* Childtls_failure actively drafting /tmp/zutcp-passive-tuple-live.patch, +2families,
  markerpassive-tuple-evidence.json. ActualServer/Stack worker/Rx queue barriers,
  retainedfreshCIDbefore reserve/factory, route-completionrace, duplicates,
  unrelatedtuple, eviction andpendingstop; no productiontesthook/ISNbranch.
  Review/apply onlyafter allcompilers terminal; buildscopeditestexcludingTLS,
  targetedprobes thenappropriate scopedpacket gate.
* /tmp/zutcp-isn-integration.patch updated502lines6sourcefiles plus contract.txt,
  ownership.txt and -tests.patch/testdesign from childnative_history/resume_audit.
  Both remainactive onStageBscratch. DO NOT apply untilreview andpassivefocusedgate.
  Pure Initialcandidate qualification commits origins after existingprepareLong;
  validateactiveorigDCID beforeorigin mutation. ActualacceptedSYNflag gatesearly
  ACK-only, pendingInitialACK piggybacksSYNACK, nativeestablish requiresSYNACKevidence
  plusoldPNgate. PendingRST ACKlocalISN+1 beforeunknownpeer normalization triggers
  existingCli connectFailed_0(false), no reflectedRST; establishedreset unchanged.
  Local/peer knownflags permitISN0. FullgenRx/Txorigins, wireDATA/ACK/persist/RST/
  closedhistory conversion, internalwide offsets retained. Stacksecret/origin once
  before rawresourceallocation, sameinstance restartcontinuity, existingZmnowonly.
  New unknown supportedInitial SYNflags guard retainsunsupportedversioncontrol.
  Baseline syntheticfixtures explicitly seedUINT32_MAX origins(base0), no production
  compatibilitymode. Futureliveparsers/injectors must learn/normalizeactualorigins
  while preserving exactexisting wire/history gates.
* Actualsrc noStageBanchors yet. Sourceafter snapshots/results inpositive-window-
  current/native-error-passive-current/hmac-isn-current. Phases5-8 untouched.

## Passive validation active —2026-11-14

Reviewed514line three-itest passivefixture applied (original fullpatch preserved
in passive-tuple-current; /tmp fullpatchname later overwritten by child's42line
routewitness delta, so do not reuse that/tmp file as fullpatch). Scoped itest11898
PASS. Initial realv4probe passed retainedwire, liveCID routing, heldroute race,
duplicate, exactrefusal and unrelatedtuple checks, then exposed actualpreexisting
VersionNeg allocTx onRx assertion at Stack.allocPacket. Failedprobe/captures saved
in passive-tuple-current/probe-v4-initial andinitial-probe.log.

Small production repair applied: Server routecompletion posts unsupportedversion
reply ontoTx withboundedheader/address/path snapshot and sharedatomic Endpointgen
guard; sendVerNeg assertsTx. ExistingEndpoint/Server ownerdrain fences retainrawthis.
No droppedversionnegtest. Test-onlyroutewitness delta uses exact inlinebufferidentity
onRx, no ownerref, toexclude unrelatedACKs from dispatchproof. Both patches archived.
Sourcebuild33596 islive. It joins externalZtls eight-jobGNUmake FIFO server through
/tmp/zutcp-shared-build.py, borrowsone token for itsimplicit slot, returnsit in
finally; inherits-j8 flags and sharesglobalbudget. Sourcebuildslot nowacquired.
Externalbuildcompileszum (notZutcp), ignored asauthorinstructed; noZtls modifications.
No compiled-input edits until33596terminal. Then use samehelper forscopedmodule
SUBDIRS='src util test example', followedscopedsixitesttargets (noTLS), unit/probes.
Currentaccepted remains238unit/scoped103packet/40wire; passivegate not yetaccepted.

StageBsource511line6files andtests562line2files/5newcases receivedindependentreview;
actualsource notStageB. New pendingRST requires matchinglocalCID +localSYNACK and
existingpreestablishedfailurecallback; invalidorigDCID can'tpoisonorigin. Source
scratchcontract/ownership/testinstructions in/tmp andhmac-isn-current/stage-b-drafts.
Childtls_failure nowStageB live normalization scratch (~30–45min), coordinating
learnedSYNorigins +mappedretainedrawDATA baseproof andrelativefaultselectors;
AF_PACKET cannotobserve directAF_XDPveth, bridgedcaptures independentlyproveSYN+1.
No productiongetter/compatmode; rawfirstDATA expectedoffset derivesbase, neverhistory.

## Passive accepted and StageB validation started —2026-11-14

passive-tuple-current/results.json: source33596, scopedmodule46500, sixitest53047
PASS warning-free; units24programs/238cases andscopedpacket10programs/105cases PASS
ASan/LSan, no skips. Both focusedfamilyprobes PASS;42wire sets archived. All518
frozenfiles match. Realbefore-slot/factory guard, in-flight routehistoryrace,
pendingduplicate1token, unrelatedtuple, actualversioncontrol, FIFOevictionretry,
pendingstoponce/slot0 andsurvivinglistenerfreshIO allverified. VersionNegRxallocation
assertion/initialcapture/log preserved; Txhandoff+genfix passedbothfamilies.
Allpassive handles terminal, closedlogs hashverified/archive thenexact/tmp removed.

Reviewed StageB production511line6files +controlledtests562line2files applied8files;
artifacts/before in isn-integration-current. ActualStack nowowns ISNonce at
construction, chosenRx actualtuple, SYN/SYNACK/finalACK anchors validated and
postedfullgen toTx; shortheader normalizedonce, internalwide offsets retained;
persist/RST/closedhistory usewirefrontiers. PendingRSTACK exactCID+localSYNACK
routes existingoncefail/drain. Immutableorigins commit onlyafterbootstrap+params
validation, nativeReady requiresSYNACKevidence plusexistingPNgate, ACK-only cannot
precedeactualacceptedlocalSYN; SYNACK piggybackspendingcarrierACK. ISN0knownbits.
ExistingVersionNegTxownerfix remains. NoStageBcompletionclaim beforetests/live.
Source74626 PASS warning-free; scopedmodule build active (currenttoolhandle inturn).
Expected243unitcases24programs. No compiled-input edits untilmoduleterminal.
Oldrelativeitest NOT toberunagainstnewwire untilTLSchildnormalizationpatchready.
Childtls_failure StageBlive scratch (~15–20min lastestimate): parsedtuple+CID
incarnations, learnedrawTx/Rx bases fordirectmappedfixtures, bridgedSYNproof,
causalpre-DATA faultselector gate, exactmodulo32 tc ranges, nofixedISNs/compatmode.
Native_history/resume_audit standbyreviewedsource/tests; noactualedits byagents.

## ISN current build and restored TLS scope

User now saysztlsstable and explicitlyincludewhenplanneedsTLS-over-Zutcp. Verified
currentlibZtls exportsformat_error; restore normalmodule/root andfull11program
packet suite. Historicalscopedexclusions remainaccuratelyrecorded, notcurrentpolicy.

StageBfirstmodule39819 failedonlyfixturetypes:2genericshortcallbacks couldn'tdeduce
bracedZuBSpan, andClosedTupleKey neededexplicitZiSockAddr elements. Parentfixed
3callbacks toexplicitspan(includinglongoneconsistency), typedtuple; patch/failedlog
preserved. Fixedscopedmodule56349 PASS; first24program/243caseASan/LSanunit PASS.
Leadingwhitespace-only19line correction applied toStageBadditions; finalsource17731
PASS. Source/testsemanticsunchangedbywhitespace; nextunitrunwillcheckfinalobjects.

Reviewed finalISNlive patch1320lines5files applied: actuallearnedSYNbases, rawwire
andrelativeoffset fields, CIDpairing withrejectedfreshSYNisolation, mappedfirstrawTx
baseproof, nativepredataheaders, exactmodulo32faultselectors/mainonlyFIFO, injectors,
exampletestgate(defaultunchanged), actualSYN/SYNACKlossretxmarkers. Offlineparser
selftest PASS. SHAe389d02d...fullpatch preservedisn-integration-current, before-expanded
13files. Normalmoduleallbuild50099active, no compiledinputeditsuntilterminal.
No actualStageBwireacceptanceyet. Expected243unit/full11program109packet/44wire.
Then normalrootmake-j8consistency +focusedrepresentativeprobes followedfullsuite.
TLSauthorinstructions specifyprobe modes; readactualshell names beforeinvocation.

## ISN full-run findings — 2026-11-14

Final normal module build and 24-program/243-case ASan/LSan unit gate passed.
Focused live sequence-origin, zero-window, FIN, native-history, reset,
passive-tuple, partial-ACK and actual SYN/SYNACK-loss probes passed. Restored
full suite ran 11 programs/109 cases, including stable Ztls (TLS cases passed),
but failed Stack synthetic origins and four DATA-before-FIN recovery cases.
Collector retained 40/44 evidence sets. Exact closed logs and failed captures
are archived under isn-integration-current; no full acceptance claimed.

The Stack synthetic writer bypasses setup and needs explicit zero data bases.
Wire evidence shows lost cumulative final ACK can leave DATA first in recovery;
closed history currently replies only to FIN. Reviewed scratch fixes extend
reply eligibility to old DATA while ignoring pure ACK/RST, add deterministic
DATA then FIN replay and causal DATA-or-FIN parser evidence. Root make-j8
17280 remains live; no compiled source edits until terminal. Sequence-qualified
retained-tuple reuse remains separate unfinished Phase-4 work; conservative
refusal alone is not completion.

Author build-scope correction (2026-11-14): focus on completing Zutcp.
Do not rebuild beyond Ztls or rebuild unrelated downstream consumers. The owned
top-level make was stopped (not a source failure); its closed log is preserved
in isn-integration-current/closed-data-repair/root-build-stopped.log. No compiler
remained before applying the reviewed DATA-history and synthetic-origin fixes.
Build only Zutcp: source first, then its module/tests/examples using -j8.
Zutcp does not depend on Ztls. The optional TLS application fixture may link the
existing stable Ztls build; do not rebuild Ztls or its consumers. This overrides
the generic top-level build convention for this task.

Author test-scope correction (2026-11-14): Ztls-over-Zutcp is a Phase-8
acceptance test, after Zutcp implements complete TCP. Do not build or test it
in Phase 4. Zutcp does not depend on Ztls; Zutcp is an optional dependency of
Ztls. Use the six current non-TLS Zutcp itest programs plus existing Zpkt
packet checks (10 programs / 105 parent cases), and preserve the 44 wire-evidence
sets including the new SYN/SYNACK loss markers. Earlier restored-TLS runs are
historical evidence, not current gates. Do not fix or rebuild external TLS
dependencies for Phase 4. The in-flight normal-module build was already started;
subsequent module builds explicitly select src/test/example and six itest targets.

Closed-DATA repair applied (ZutcpMx.cc + mapped deterministic replay + parser);
source build passed. Normal-module build completed but included deferred TLS
fixture warnings due external picotls SONAME change. Do not pursue TLS dependencies
in Phase 4. Explicit non-TLS scoped default builds passed without warnings.
24 unit programs/243 cases and Stack test (57 assertions) passed ASan/LSan.
First focused fin-client-v4 runtime passed all12 assertions, but parser mistook
the newly injected pure-ACK negative control (SEQ0, padding00) for a ring response.
Independent packet-order reviews confirm genuine ring SEQ20/ACK20; change only
negative control padding to0000, preserving strict ring parsing and exact no-PN
charge assertion. Six-target itest build15409 live; no actual edits until terminal.

Second packet gate completed10programs/105cases in168seconds; only2 parser
failures (server final-ACK v4/v6). Actual runtime assertions passed. FIN-only
probe reused a carrierPN also used by DATA; parser incorrectly borrowed DATA
length. Python size now counts payload only with actual TCP DATA/PSH flag.
Offline actual failed v4/v6 captures and collision regression pass. Prior
collector archived44/44 after explicit offline parser revalidation; this does
not retroactively change failed prove status. Final untouched-production rerun
59447 +new44set collector60938 are live; no dependent/TLS builds or tests.
Sequence-reuse source/controlled/live scratch implementation proceeds under
the reviewed bounded design; no actual reuse source applied yet.

## Accepted native SYN/ISN and close recovery — 2026-11-14

`review_context/zutcp-execution/isn-integration-current/results.json` records
24 unit programs/243 cases and10 packet programs/105 cases PASS ASan/LSan,
no skips;44 completed wire-evidence sets archived/hash-verified. Zutcp source
and scoped test/example/six-itest builds pass without warnings. All518 frozen
core files match. No TLS or unrelated dependent build is part of this gate.
Actual SYN/SYNACK sequence origins, stable retransmissions, final ACK validation,
wire wrap, pending reset/failure, and retired DATA-before-FIN cumulative ACK
recovery are integrated and verified. Earlier failure logs/captures and narrow
fixture/parser corrections remain preserved. Phase4 stays active for the
explicit sequence-qualified retained-tuple reuse requirement; phases5–8 remain.

Apply the author's final "STOP ... potential Zutcp DEPENDENTS" scope to both
Ztcp and Ztls application adapter fixtures: defer them to Phase8. Subsequent
Phase4 builds explicitly select five transport itests (pair,pool,stack,ip,mx),
plus src/test/example. Cumulative packet runs select those five plus the four
existing Zpkt checks (9programs/101cases,44wire sets). The previous10/105 run
remains historical exact evidence; no further application-dependent fixture
build/test is needed before the final interoperability phase.

Sequence-qualified reuse production patch applied3files/255lines after parent
and independent lifecycle review. Source-onlybuild95310 passed warning-free.
Predicate requires complete peer FIN and both new ISNs strictly serial-after
old NEXT-1; exactcandidate survives existing PendingInitial map/route callback,
revalidation and private Core origincommit. Existing coldcontainers enforce one
pending/full owner per tuple, uncommitted failed reuse cannot replace old history.
Controlled3cases(+3=>246) and two existing passive live cases drafted/reviewing;
no actual test patch applied yet. Focused review raised factory-return rejection
with queued raw origin work; isolated one-compiler ASan reproducer is authorized
in/tmp before any further repository compiled-input edits. No unrelated rebuild.

All sequence-reuse source, controlled and live changes are now applied/reviewed.
Narrow sole-factory-reference rejection flaw was concretely reproduced as ASan
UAF with2 queued raw Tx tasks; bounded existing Tx->Rx reference handoff passed
the same reproducer. Internal discardUnadoptedRx now handles conflict and
reentrant stopped-server addLink failure; rvalue-reference adoption preserves
caller ownership on failure without extra normal-path reference. New controlled
case asserts destructor only after both owners, once, with no protocol output.
Exact source/tests/reproducer archived in sequence-reuse-current.
Final source build61308 PASS warning-free; test/example default all complete.
24 unit programs/247 cases PASS ASan/LSan in13seconds. Five transport-itest build
44771 still compiles zutcpmxtest; no edits to compiled inputs until terminal.
Next actual acceptance: both passive reuse live probes then9program/101case
transport/Zpkt suite with44 wire sets. No application-dependent build/test.

## Phase 4 exit accepted; Phase 5 active — 2026-11-14

Sequence-reuse checkpoint `review_context/zutcp-execution/sequence-reuse-current/`
contains results.json and phase4-exit-audit.md. Final24unit programs/247cases and
9transport/Zpkt programs/101cases PASS ASan/LSan, no skips;44 completed wire sets
archived. Both actual passive probes pass. Source/test/example/five-itest builds
pass warning-free;518 frozen core files match. Same-tuple eligible sequence reuse,
current-history route revalidation, tuple exclusivity, old DATA/FIN isolation and
uncommitted failure protection are implemented and verified. Rejected factory
raw-task lifetime was concretely reproduced and narrowly repaired/tested.

Phases1–4 are complete under their cumulative intermediate-wire milestones.
Phase5 now executes SACK/DSACK and reneging retention, scaling, timestamps/PAWS,
optional-extension fallback and timestamp-free/full-cycle ambiguity evidence.
RACK/TLP/ECN remain Phase6; TFO Phase7; final interoperable TCP and Ztcp/Ztls
application-dependent integration Phase8. No broader root/dependent rebuild.

## Phase5 option/SACK components — 2026-11-14

Options primitive25programs/254cases and actual option-wire geometry25/257
PASS ASan/LSan. Both native-zero-close probes PASS with empty defaultoffers;
controlled registered original views exercise0/12/36 option bytes, checksum,
transactional read/write and stable application addresses. No full Phase5 claim.

Advisory sender SACK/reneging+TSwitness helpers are applied with selective-loss
exclusive PNfence protecting fresh retransmissions; per-record epoch invalidates
advisory evidence inO1 while original bytes/leases remain until cumulativeACK.
RxSACK MRU/DSACK helper is also applied, current queue authoritative and pending
duplicate clears only after actual accepted versioned report. New-only utility
names/leading data placement followSTYLE. Source38203 PASS warning-free.
Scoped src/test/example +five native itest build PASS warning-free.
Unit25programs/266cases PASS ASan/LSan (+5Recovery,+4Rxhelper); closed logs hashed
and archived in rx-sack-current/results.json. Runtime option integration remains pending.

Parallel SCRATCH ONLY: native_history integrates Core SACKsender/Rx; tls_failure
implements WS/TS negotiation/PAWS/RTT; mss_budget implements DP5budget/bootstrap
floors and establishmentpublication. Parent owns merge/runtime verification.
No actual edits by children; no compiled-input edits while parentcompilerlive.
Sourcecontracts/drafts copied to options-current and /tmp. Phase5exitstillneeds
complete integrated negotiated/absent endpoint traffic and all adopted options.


## Phase5 WS/TS and MSS integration — 2026-11-14

Concrete WS/TS and MSS source patches merged with bounded option snapshots,
PAWS/echo and accepted-send RTT evidence, standard absent-MSS defaults, actual
option-byte charging and the Rx→Tx→Rx establishment budget checkpoint. Source
build PASS warning-free; scoped test/example/five native itest build50727 live.
z.config -c regenerated Makefiles retaining exact config.status arguments.
518 frozen core files still match. No root or application-dependent build.

Legacy variable-option fixture checks PASS: partial-ACK and fatal-input cases on
both IPv4/IPv6; evidence in option-fixture-current. A first fatal invocation used
the wrong working directory and failed before traffic; corrected run2 passes.
The native pair option matrix now has24 profiles across both IP families, each
using81,600 exact request/echo bytes; runtime verification is pending.
Core SACK runtime/priority integration and wire holes/DSACK/reneging remain open.
Phase5 is active; no Phase6 implementation or Phase8 dependent testing yet.


## Phase 5 exit — 2026-11-14

Accepted options-current/full-final/results.json: 287 controlled cases,109 scoped
transport/Zpkt cases,84 verified completed wire sets. Phase 6 now active.


## Phase 6 integration in progress — 2026-11-14

Current source checkpoints and premerge snapshot: phase6-current. All scope
remains Zutcp/dependencies only. RACK uses shared existing TxBacking full-ZuTime
accepted chronology and the byte index; TLP uses existing PTO purpose and a
reserved one-packet accepted quota; classic ECN uses TCP flags and no native
ACK_ECN counters; Pacer charges accepted DATA and uses an existing-owner timer.

Important framework semantic: direct `ZuTime x; x = {};` selects scalar zero
assignment. Use `x = ZuTime{}` for a sentinel-null deadline. New timer clears and
invalid-SRTT conversion were corrected after actual test failures. All frozen
core files remain untouched. Do not change ZuTime or lower-layer interfaces.

Current last unit log: /tmp/zutcp-phase6-second-unit.log (301 cases, six DataTest
failures). Current scoped build /tmp/zutcp-phase6-fourth-module.log PASS. Actual
ECN evidence: phase6-current/ecn-second-v4 and-v6. Tail evidence: tail-first-v4
PASS; tail-first-v6 currently running. Existing agents may use read-only gdb on
built controlled binaries; no child actual edits/compiler/network activity.
