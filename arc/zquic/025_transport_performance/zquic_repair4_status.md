# Zquic repair 4 handover

Prepared 2026-11-22 from `foo.md` (the prior implementation transcript),
[`zquic_repair4.md`](zquic_repair4.md) (the specification), and read-only checks of the current
worktree and saved evidence. This handover does not resume implementation,
builds, tests, container runs, or cleanup.

## Resume point

**The repair is incomplete. PA01–PA05 have substantial implementation and focused
passing coverage, but their integrated library gate has not passed. PA06 is
prepared but deliberately disabled. No repair-4 final QIR image or 176-cell
matrix has been validated.**

The immediate task is to diagnose the intermittent `ZquicStreamTest` disconnect
crash described below, then rerun the library verification gates. Do not enable
QIR merely because the focused migration tests pass.

The last action in `foo.md` was a successful native runtime cleanup regression
run after `zquic-build-9.log`: 16 test groups passed. There is no subsequent
successful complete library-suite or runtime Memcheck result in the evidence.

## Instructions that carry forward

- Read repository guidance relevant to the resumed work: `docs/GUIDELINES.md`,
  `docs/BUILD.md`, C++/style/ownership/audit guidance as applicable, and
  `zquic/GUIDELINES.md`. Read the current `REBUILD.md` before building.
- The user explicitly said in `foo.md`: **“do not rebuild `zxdp`, `zutcp`,
  `zfix` or any of their dependencies; continue with the current build
  configuration.”** This overrides the plan's permission to rebuild shared
  prerequisites. Reuse their existing artifacts; report a demonstrated stale
  prerequisite blocker instead of rebuilding them.
- Preserve the current configuration, existing Rx/Tx repairs, and unrelated
  changes. The tree contains extensive concurrent work, including removal of
  `zxdp` and addition of `zpkt`; do not restore or clean those changes.
- Keep the plan's source edit boundary. `ZquicStreamTest.cc` was the one reported
  expansion: the prior agent explained that its release-disabled diagnostic
  assertion needed a functional ACK-publication check. That change is present.
  Report another necessary expansion with its owning file and missing contract.
- Follow the plan's phase/dependency limits, scoped traversal, library-before-test
  order, object reuse, and one eight-job make jobserver. No unrestricted top-level
  build, clean, test, install, or configuration switch. Build only the authorized
  `zquic`/`zhttp` work against existing prerequisites; stop at `zhttp`.
- `REBUILD.md` required subagents during the previous implementation; file work
  was divided among `endpoints`, `paths`, and `qir` agents. Those transcript
  identities are historical, not live handles for the successor.
- Preserve `zhttp/interop/qir-run.py`, its strict checks, and peer implementations.
  Unsupported peer cases are coverage gaps; retain failed cells and distinguish
  unsupported results. Never substitute reconnection for same-connection migration.

## Implementation present in the worktree

These are implementation findings, not a claim that every acceptance criterion
has been independently audited or completed.

| Package | Present work | Remaining gate |
| --- | --- | --- |
| PA01 | `ServerAddrs`, normalization, immutable runtime bindings, bounded server endpoint slots, readiness/drain accounting, allocator sharing, per-slot identity and generation | Finish lifecycle/memory verification and full-suite pass |
| PA02 | Per-connection sequence-1 preferred CID/token, registration before transport-parameter publication, CID replacement ordering, Rx-published Tx CID-control validity snapshot | Verify final integrated state and retirement coverage |
| PA03 | Full local/remote path observation, preferred exception to ordinary migration policy, separate proof/fresh non-probing latches, candidate arbitration, probing-only output, owner handoffs, path recovery epochs | Full regression/memory gate; reconcile all plan requirements against actual fixtures |
| PA04 | Physical target carried through allocation/admission/output, source-correct connectionless replies, endpoint-specific credit and wait cancellation, immutable queued output | Final queue/lifecycle verification |
| PA05 | Shared listener retention, delayed setup callback handling, aggregate endpoint drains, runtime/generation fencing, concurrent-connection fixtures | Unresolved stream disconnect crash; rerun runtime Memcheck after cleanup fix |
| PA06 | Typed environment parser, numeric address validation, family discovery script and fake-`ip` fixtures, HQ server accessor, smoke setup, UDP 8443 exposure, draft documentation | Activation, C++ adapter build/tests, full zhttp/H2 checks, focused QIR and final matrix |

Primary implementation files are `zquic/src/Zquic.hh`, `Zquic_.hh`,
`ZquicLink.hh`, `ZquicSrvLink.hh`, `ZquicCliLink.hh`, `ZquicPath.hh`, and
`ZquicRecovery.hh`. The transport codec is reused. The current diff also extends
existing API, ACK, CID, handshake, loop, queue, recovery, runtime, socket, stream,
port and physical-queue integration fixtures; no new test program is needed.

Preserve these reviewed details: candidate probes use NotECT; old-path rejection,
ACK/loss, PMTU callbacks and bounded ACK continuations cannot change the new
controller; Tx does not read the Rx-owned CID table; replacement routes exist
before CID announcement; promotion cancels old-endpoint waits. Runtime tests
exercise unchanged client tuples, IPv4/IPv6, port-only/different-IP migration,
payload/FIN recovery, CID replacement and a full original endpoint gate.

Storage measurements are documented in `zquic/README.md`: 4096 datagrams per
physical queue, up to 16,384 across four; 96 KiB reservation table per endpoint,
288 KiB additional for three extra endpoints. Measured adapter/connection sizes
are 1216/1856 bytes, with 9216 additional object bytes for three pairs. Queue/gate
sizes are included in connection size, not additive. Providers remain shared;
builtin backing is growable, and finite-provider tests impose earlier limits.

## Evidence and verification ledger

Evidence directory: `/home/ubuntu/zquic-repair4-evidence-20261122/`.
Filenames below are relative to that directory. Preserve failed logs and cores.

| Check | Recorded result | Evidence / qualification |
| --- | --- | --- |
| Configuration | Clang release, `-march=x86-64-v2 -O3 -g -DNDEBUG`, shared libraries; no ASan instrumentation reported | `build-baseline.json`, `prereq-summary.json`; keep full configure arguments there |
| Prerequisites using existing binaries only | PASS: 165 programs, 2363 test groups across Zu, Zm, Zt, Ze, Zf, Zi, Ztcp, Zdbus, Ztls | `prereq-summary.json`, `prereq-*.log`; no prerequisite builds |
| Artifact freeze | Intermediate audit: 12 artifacts unchanged, none changed, old Zxdp library missing; configure args unchanged | `build-freeze-audit-intermediate.json`; initial baseline listed 13 artifacts. Do not repeat the earlier transcript's unqualified “13 unchanged” claim |
| Focused library tests | PASS: 13 programs, 133 test groups | `zquic-focused-3.log`; API, codec, handshake, CID, socket, runtime, loop, queue, recovery, congestion, RTT/loss, PMTUD, ACK publication. Predates later fixes |
| Physical queue integration | PASS: 1 program, 7 groups, including old queued output after endpoint change | `zquic-integration-1.log` |
| Full zquic suite | Latest saved full run FAIL: 25 programs, 275 groups; stream coalescing subtest 31 failed | `zquic-full-2.log`; earlier `zquic-full.log` also had timer failure |
| Coalescing/timer follow-up | PASS: 2 programs, 65 groups | `zquic-regressions-1.log`; not a replacement for a full rerun or crash diagnosis |
| Latest build | Success reported in transcript, library then module under shared jobserver | `zquic-build-9.log` |
| Runtime cleanup regression | PASS: 1 program, 16 groups | `zquic-runtime-cleanup-1.log`, after build 9 |
| Socket and queue integration Memcheck | Zero errors; zero definite, indirect or possible leaks | `memcheck-sock.log/.tap`, `memcheck-queue-integration.log/.tap`; reachable allocations remain |
| Runtime Memcheck | FAIL, SIGSEGV after Retry handshake timeout; 752 errors/81 contexts, definite/possible leaks reported | `memcheck-runtime.log/.tap`; cleanup fix landed afterward, no successful instrumented rerun recorded |
| Stream Memcheck | FAIL: 18 errors/2 contexts, no definite/indirect/possible leaks in that run | `memcheck-stream-origins.log/.tap`; system crypto findings remain; native crash is separate |
| QIR shell fixtures | Prior agent reported passing | `foo.md`; C++ adapter/full zhttp verification and actual QIR remain pending |

## Immediate blocker: intermittent stream disconnect crash

The prior agent initially described this as a registered-writer crash. Saved
evidence is more specific:

- Ordinary repetition passed 50 native runs and 10 GDB runs without a crash.
  Under CPU pressure with child affinity `[0, 1]` and three load processes,
  attempt 26 crashed with SIGSEGV. Successful repetition does not close the issue.
- Read `pressure-stream-core-status.log`, `pressure-stream-core-026.tap`,
  `pressure-stream-core-026-gdb.log`, `pressure-stream-core-026-work.log`, and
  `pressure-stream-core-026-work2.log`.
- Core: `cores/core.:2.564967`, executable
  `/home/ubuntu/src/z/zquic/test/.libs/ZquicStreamTest`. Preserve the matching
  executable/libraries or their identities before rebuilding if needed for GDB.
- Main thread was in `App::~App()` / `mxStorage.stop()` at the end of
  `testStreamTxRegisteredWriter` (source line 2087 at capture). A worker crashed
  invoking a disconnect callback through `Link::runDisconnectFns()` /
  `completeDisconnectRx()` (`ZquicLink.hh:4100` / `4091` at capture).
- GDB printed corrupt-looking `StreamCloseWork` state: refcount 181671141,
  stream-array length 3285598084, and an invalid callback object address. These
  are observations, not proof of the allocation/lifetime root cause.
- Inspect fixture lifetime, asynchronous disconnect completion and retained
  `StreamCloseWork` ownership. `App` reports synchronous Rx ownership while some
  real scheduler work remains; `testStreamTxRegisteredWriter` ends with
  `app.drainTx()`, and the fixture has a separate explicit `teardown()` helper.
  Do not assume this proves a fixture-only defect or change framework code to
  mask it without identifying the contract violation.

Separately, runtime Memcheck found finalization while failed-handshake callbacks
could still run (`sendCryptoFlights_()` reached a finalized scheduler). The
current `ZquicRuntimeTest.cc` adds `drainFailedHandshake()` and forced Retry
handshake-failure coverage: close/disconnect and drain owners before finalizing
apps, then check no late callbacks. Native coverage passes; Memcheck still
needs repeating on that corrected state.

## System crypto memory-check limitation

`memcheck-crypto-diagnosis.json` records system `libcrypto.so.3` from
`libssl3t64 3.5.5-1ubuntu3.7`, build ID
`96e3095eff34eb22a2bcd9edb0e8b230c5dea19c`. The existing packet-protection
fixture passes its seven functional groups but default AVX-enabled Memcheck
returns 99 with 9 errors/2 contexts, originating in system crypto assembly.

The unchanged executable with `OPENSSL_ia32cap=~0x1000000000000000` passes
Memcheck with zero errors and no definite/indirect/possible leaks. This isolates
an unresolved libcrypto AVX/Valgrind interaction; it is a diagnostic, **not a
default-path memory-check pass**. The prior source review did not demonstrate
application-origin uninitialized memory. Preserve both results; no suppressions,
crypto rebuilds or configuration changes were used. Do not conflate this with
the native stream crash or failed-handshake cleanup defect.

## QIR activation and remaining delivery work

`zhttp/interop/zhttpqirimpl.cc` currently returns false for
`ConnectionMigration` in both `caseSupported()` and `caseHQ()`. `loadEnv()`
parses its server addresses, then retains the unsupported-status activation
guard. `zhttpqirtest.cc` still asserts unsupported behavior. The library itself
already accepts explicit bindings in this development worktree; do not treat
the remaining adapter guard as a library feature flag or release-ready gate.

After the library gate passes, enable the two dispatch cases, adjust support
assertions/status expectations and documentation together, and verify the real
HQ server path. Preserve client-role `connectionmigration` usage status 2:
QIR intentionally runs `transfer` on the client. Defaults are original UDP 443
and preferred UDP 8443; entrypoint discovery and direct-execution behavior must
retain the exact PA06 contract. README configuration prose is already added,
but the support table still says unsupported; finish it with actual evidence.

Runner baseline is in `qir-baseline.json`:

- Runner: `/home/ubuntu/zquic-repair-artifacts-20261106/qir-runner`.
- Revision: `19016767e70789d70416442a1118ad82b5b5fc2e`.
- Original registration SHA-256:
  `d247b41bfea03530fc7515cb4e62750ff873caba2c5d382ca7bf552aa1af0d5e`.
- Cached ngtcp2, quiche, quic-go, MsQuic and simulator image IDs/digests are
  recorded there. Reconfirm availability and use immutable identities.

Resume in this order:

1. Resolve the stream disconnect crash with meaningful regression evidence;
   repeat corrected runtime Memcheck and retain the system crypto limitation.
2. Rebuild only necessary authorized outputs under the current configuration;
   rerun focused fixtures as affected, the complete zquic suite and physical
   integration checks. Reconcile remaining PA01–PA05 acceptance coverage.
3. Audit frozen artifact hashes/timestamps/configuration again. A missing old
   Zxdp artifact is not permission to rebuild it.
4. Activate PA06; build zhttp/QIR, run parser/script/smoke tests, full zhttp suite
   and existing H2 interoperability checks.
5. Package a distinct immutable image; record host/image hashes, configure
   arguments, runner revision and cached peer digests. Run focused migration in
   both roles, including a supporting reference client against our server.
6. Require packet/file evidence of one connection, advertised preferred address,
   changed CID, matching path proof, correct sources and complete contents.
   The existing `runtime-migration.pcap` is preliminary, not final QIR proof.
7. Run the full 176-cell matrix on that final image, retaining failed and
   unsupported cells separately. Earlier client success against ngtcp2 and
   older quiche/MsQuic outcomes do not validate this implementation.
8. Update the three planned public docs with actual coverage and limits;
   restore runner registration exactly, remove only owned test resources,
   clean verified residue and run `git diff --check`.

## Residue and handover precautions

The worktree currently has untracked `ZquicRuntimeTest.case1/` through
`ZquicRuntimeTest.case13/`, the RFC HTML reference, and unrelated `zpkt/` work.
Inspect ownership before removing anything. The saved core/evidence directory
must survive cleanup. Core-pattern originals were saved in
`native-core-pattern-original` and `pressure-core-pattern-original`; the current
host pattern reads the Apport pipe again. Recheck global settings after any new
debugging session. Container/network cleanup and runner-registration equality
still require a final audit; this handover made no changes to them.

All source changes remain in the shared dirty worktree. This handover writes
only `zquic_repair4_status.md`; it makes no commit and no repair-completion claim.

## 2026-11-22 continuation (active, incomplete)

The stream disconnect crash was traced to `testStreamTxRegisteredWriter`: the
rejected transmit started asynchronous link disconnect, but the fixture waited
only for protocol Tx before its owner destructed. `ZquicStreamTest.cc` now drains
physical I/O Tx and explicitly tears down both links. The corrected binary
passed 100 CPU-pressure runs, the complete stream test, and Valgrind with the
repository's reviewed `.valgrind/openssl.valgrind.supp`: zero unsuppressed errors
and zero definite/indirect/possible leaks. The unsuppressed OpenSSL conditional
findings remain preserved in earlier evidence; the reviewed suppression is
opt-in and leaves other checks active.

`ZquicRuntimeTest.cc` now covers preferred-server stop during validation and
while promotion awaits endpoint/CID commit, four shared listeners, concurrent
IPv4/IPv6 connections, delayed old commit after restart and fresh transfers.
The full native runtime test and Valgrind runtime test passed; Valgrind reported
zero unsuppressed errors and zero definite/indirect/possible leaks. The full
zquic test suite passed (25 programs, 278 groups) and physical integration
passed (1 program, 7 groups). `zhttp` QIR server connectionmigration is enabled,
its smoke fixture repaired, and all zhttp unit (27 programs, 278 groups) and
integration (13 programs, 124 groups) tests passed, including H2 interop's
seven checks. Evidence logs are under
`/home/ubuntu/zquic-repair4-evidence-20261122/resume-*`.

An image was staged from the current binaries/libraries in `image-stage`, with
`manifest.json` hashes, and built as `zhttp-qir:repair4-20261122`, immutable
image ID `sha256:78907feac7568edb6ed0421b42efbba96e70ec9f91e2e3d641d3a25b2582d653`.
Focused ngtcp2 connectionmigration passed in both roles; see
`qir-focused-ngtcp2-venv/report.md`. Focused quiche, quic-go and MsQuic server
roles were unsupported and their client roles failed the runner preferred-path
proof check; see `qir-focused-other/report.md` and packet captures. No peer or
checker was changed. An initial focused attempt with system Python failed before
network execution because `pyshark` was missing; subsequent runs use the saved
runner virtual environment. The runner registration hash was verified restored
to `d247b41bfea03530fc7515cb4e62750ff873caba2c5d382ca7bf552aa1af0d5e`.

The required full 176-cell QIR matrix is **currently live** via exec session
`92640`, PID `666752`, output `/home/ubuntu/zquic-repair4-evidence-20261122/qir-full.log`
and results `/home/ubuntu/zquic-repair4-evidence-20261122/qir-full/`. Poll that
specific live session or PID; do not restart solely because a wait times out.
After it finishes, inspect full results and packet proof, diagnose server-role
client failures, update three public docs with actual limits, audit frozen
artifacts and runner restoration, clean only owned residue, and run final
`git diff --check`. The goal remains active.

## 2026-11-22 later continuation (matrix still active)

The full QIR matrix is still running under exec session `92640`, wrapper PID
`666752`; poll that handle or process. It has completed the two ngtcp2
directions (22 cells each) and the zquic-server/quiche-client direction
(22 cells). The ngtcp2 directions have 27 successes, 17 unsupported and no
failures in aggregate. The quiche direction has 11 successes, 9 unsupported
and 2 failures (`multiplexing`, `connectionmigration`). The run is now on the
quiche-server/zquic-client direction. `qir-full.log` and `qir-full/` are the
live evidence paths. Runner registration is expected to differ temporarily
while the wrapper runs; verify exact restoration only after terminal exit.

Additional PA03 tests now cover actual authenticated short-packet PN-zero,
reordered, duplicate and fresh-PN processing in `ZquicAPITest.cc`, plus primary
and retry PATH_RESPONSE dispatch with pending ACK in `ZquicAckPublishTest.cc`.
The API fixture also drains its ACK timer; Valgrind identified and prompted a
separate existing `disabledCongestionRecovery` fixture timer-lifetime repair.
After that repair, native and Valgrind API tests passed with zero unsuppressed
errors and no definite/indirect/possible leaks. The complete zquic suite was
rerun and passed (25 programs, 279 groups). Its log is
`resume-zquic-full-final-tests.log`. Source library and QIR image bytes were
unchanged by these test edits.

Focused packet analysis is in `qir-focused-packet-analysis.md`. It records a
real advertised preferred CID/port, source-correct server challenge and matched
client response, CID change, and complete transfer for ngtcp2. Captures show
quiche, quic-go and MsQuic clients sent zero UDP packets using port 8443; their
focused preferred-path checker failures therefore reflect absent client probes.
The exact tested image was saved as `zhttp-qir-repair4-20261122.tar.zst`, SHA-256
`de4fc77a95be571e9c067e6a20b3ee88dd31aad69253e41d9cb45c52b0bdcbe4`.
Its Docker ID remains
`sha256:78907feac7568edb6ed0421b42efbba96e70ec9f91e2e3d641d3a25b2582d653`.
All five pinned peer/simulator image IDs matched their baseline during this run.

A fresh prerequisite audit (`resume-freeze-audit.json`) confirms unchanged
configure arguments, 11 matching baseline artifacts, missing removed old Zxdp
library, and a changed Zutcp library from unrelated concurrent work. Do not
rebuild Zutcp or restore Zxdp. The three planned public docs have been updated
with implemented configuration and verified focused coverage; revise their
verification numbers/limits against the final matrix result. Final cleanup,
registration restoration, and whole-tree `git diff --check` remain pending.

## Matrix continuation checkpoint

At approximately 27 minutes of the full run, four of eight role/peer directions
(88 of 176 cells) had exported results. `zquic-server/ngtcp2-client` reported
14 succeeded, 8 unsupported; `ngtcp2-server/zquic-client` reported 13
succeeded, 9 unsupported. `zquic-server/quiche-client` reported 11 succeeded,
9 unsupported, 2 failed (`multiplexing`, `connectionmigration`);
`quiche-server/zquic-client` reported 10 succeeded, 10 unsupported, 2 failed
(`rebind-port`, `rebind-addr`). The live wrapper has advanced to
`zquic-server/quic-go-client`. The authoritative final summary remains pending.
See `/home/ubuntu/zquic-repair4-evidence-20261122/completion-audit.md` for
requirement/evidence mapping. Do not clean runner containers or restore the
registration while the wrapper is live.

## 2026-11-22 final matrix and cleanup

The required full QIR run finished on the immutable repair-4 image. All eight
directions exported 22 cells each (176 total): 95 succeeded, 74 unsupported,
and 7 failed. The authoritative report and case artifacts are under
`/home/ubuntu/zquic-repair4-evidence-20261122/qir-full/`. Both ngtcp2
directions had zero failures and the focused migration passed in both roles.
The full-run failures were zquic server/quiche client `multiplexing` and
`connectionmigration`, zquic server/quic-go client `connectionmigration`,
zquic server/MsQuic client `connectionmigration`, quiche server/zquic client
`rebind-port` and `rebind-addr`, and MsQuic server/zquic client `rebind-addr`.
All three failing preferred-address client pairings completed file comparison
but sent zero UDP packets to preferred port 8443 in the saved full-run traces.
The rebinding and multiplexing failures remain unresolved, with their logs
preserved. The wrapper exit code was 1 due to failed cells.

The wrapper restored `implementations_quic.json` exactly (SHA-256
`d247b41bfea03530fc7515cb4e62750ff873caba2c5d382ca7bf552aa1af0d5e`).
Its revision is `19016767e70789d70416442a1118ad82b5b5fc2e`; all five pinned
peer/simulator image IDs still match `qir-baseline.json`. The tested QIR image
ID and archived tarball hash match those above. No owned QIR containers or
networks remain, and the original Apport `core_pattern` is in place. Thirty-eight
root-level runtime test directories, each containing only generated `cert.pem`
and `key.pem`, were verified and removed. `git diff --check -- zquic zhttp
zquic_repair4_status.md` passes. Whole-tree `git diff --check` reports only
pre-existing trailing whitespace in unrelated `TODO.md:8`, which was left
untouched. The three public documents now state the final matrix limits.
