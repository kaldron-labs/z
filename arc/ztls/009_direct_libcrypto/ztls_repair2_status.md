## Latest requested cleanup — completed 2026-11-20

The user-requested macro/type/include/formatting pass is complete. It uses the
updated project `.clang-format`, preserving the user's configuration file.
Internal macros use `Ztls_CamelCase`; build tunables use guarded
`ZtlsCamelCase` defaults. Deleted the entire old Engine.hh77–102 compatibility
block and unused stringification helpers, deprecated aliases/markers and other
unnecessary C aliases. Array extents use ZuTraits; branch hints and compile-time
assertions use ZuLikely/ZuUnlikely and ZuAssert. Dependent Zquic macro callers
were migrated without compatibility aliases. P384 HPKE availability now follows
its overrideable provider switch consistently.

Anonymous structs/unions were replaced with named types throughout Ztls,
including Context, HandshakeProps and Ech. Client CA names are a borrowed span;
ticket-request fields are flattened. The OpenSSL async header/public aliases and
combined StreamRecord bitfield declaration requested earlier are retained.
Includes follow the layer order; each library header first includes guarded
ZtlsLib.hh. Manual house-style corrections cover hard8-column tabs for909 data
members, friend/namespace/constructor layout, prose comments and awkward aggregate
initializers. No trailing whitespace or repeated blank lines remain. Only three
unbreakable test literals exceed98 columns; fixture bytes/licenses are preserved.

Authoritative current-source evidence under `macro-cleanup/`:

- `build-final.log`: full Ztls build passed without compiler diagnostics.
- `validation-results.json`: Ztls unit21/122, integration3/15, native vault1/1;
  age allfive modes both directions and HTTP request/output/error checks passed;
  Zquic full build plus unit25/248 and integration1/6 passed.
- `validated-source.json` / `validated-source-drift.json`: exact snapshot, no drift.
- `header-results.json`: all27 library headers compile standalone.
- `defaults-results.json`: override/preprocessor checks and disabled-provider
  syntax checks passed; all tunables guarded and requested overrides honored.
- `review/REPORT.md`: independent review; all concrete findings corrected.
- `completion-audit.json`: all86 C++ files checked, no naming/guard/anonymous
  violations; libcrypto required and present, libssl absent.
- `whitespace-audit.json`: no trailing/repeated whitespace; three literal-only
  line-length exceptions. Native repeated-pause integration retains the known
  ASan makecontext/swapcontext support warning; no sanitizer failure occurred.

This focused pass does not claim completion of the larger original REBUILD
matrix. Its unfinished phases and interrupted QIR run below remain historical
pending work; no old network/benchmark jobs were resumed for this cleanup.
All checks for this focused pass are terminal. The shared broker is retired.
All source changes remain uncommitted; the dirty starting worktree was preserved.

# Paused by user — 2026-11-20 16:05 UTC

User instructed stop. Goal is paused. All subagents interrupted; root Zhttp
pipeline, Linux takeover pipeline and QIR full matrix processes terminated.
No Docker containers or fixture processes remain. Task-owned stale Zutcp netns
entries deleted; shared broker2446951 retired and FIFO removed. Do not resume
these phases without user instruction.

Latest user-requested isolated edit after stopping: ZtlsCxn.hh now includes
openssl/async.h and uses ASYNC_JOB / ASYNC_WAIT_CTX, removing duplicate opaque
tag forward declarations. A focused header syntax check was run; see current
conversation for its result. This edit postdates the previously passing Ztls
snapshot/audit; broader repair verification was not resumed.

The subsequent user question flagged the anonymous client-only ECH grouping in
Ech (ZtlsCxn.hh around58). Root explained it is leftover grouping without a
technical anonymity/nesting requirement. It has NOT been changed yet.

QIR image built with current ASan artifacts, matrix was interrupted after
starting; incomplete results only. Root permitted concurrent QIR installation
staging while Linux tests ran; libtool rewrote libZm transiently, causing three
loader127 failures. Staging finished. That failed acceptance remains preserved;
a new takeover acceptance96750 started but was stopped by user. No Phase6
completion claim. Its latest reviewed fixture edits are preserved in three
Zutcp itest sources and source-review evidence. Original Linux agent suffered
repeated infrastructure auth failures; branches agent had taken over.

Prior checkpoints follow; this paused header takes precedence.

# Ztls repair 2 — successor handover

Recorded: **2026-11-20 15:42 UTC**. Repository: `/home/ubuntu/src/z`.
HEAD: `92423e40ac2f1585a9a73cc1705a69831a828a9d`.

## Live phases at 15:52 UTC

Phase4 Zquic complete/frozen: build warning-free, unit25/248, itest1/6,
source unchanged (`phase4-zquic/results.json`), session49390 terminal0.
Root Phase8 Zhttp all/unit/itest live exec16853 via run-module-phase.py.
`/root/final_audit` resumed to own full QIR image/matrix once root signals
current Phase8 artifacts ready; isolated runner and external staging ready.
Phase14 Zdb passed full build/unit5/110 unchanged. Branch agent Phase15
zdb_sqlite session72760 and ztc/src lib-stage prerequisite→zdf session28597.
Phase16 Zrl2/2 and required Phase19 Zgtk1/1 passed unchanged; extra GTK
Xvfb integration leaked native320bytes/3 allocations, identically reproduced
in an ASan gtk_init-only program with no Z libraries. Unsuppressed evidence
`rebuild-branches/19-summary.json` and native-gtk-probe.*.

Linux Phase6 full native integration terminal with97tests and failures:
stack sticky detached flag, mapped-window-v4 assertion46, DPDK ASan UAF in
test Connection::write callback that resets itself then reads capture.
Native Ztcp/Ztls application drivers passed. Agent owns demonstrated fixture
repairs under corrected dependent scope; UDP/kernel matrix not yet executed.
No Ztls/Zquic or frozen lower-layer source edits permitted.

## Scope correction at 15:50 UTC

User asked whether Zutcp is a dependent. Verified: `zutcptlsapptest` in
`zutcp/itest/Makefile.am` links libZtls; libZutcp itself links lower layers and
libcrypto, not Ztls. Ztls does not depend on Zutcp. Root's earlier statement
that all Zutcp source was frozen was too broad: Phase6 is open and Zutcp's
module-level dependent tests are within the authorized scope. Agent
`/root/rebuild_linux` may minimally repair the demonstrated sticky `detached`
test flag after proving rejected-send/backpressure behavior. Frozen foundation,
Zpkt, Ztcp, Zdbus and Ztls remain untouched. Phase6 units22/319 passed; full
native suite stack-test failure is under diagnosis; isolated stack58 assertions
passed, GDB reproduced eventual send/reuse success with sticky detached=false.
Preserve both failing and passing evidence. Update outside-scope comparisons to
allow actual authorized dependent changes, not only Ztls/Zquic.

## Latest continuation checkpoint (takes precedence over older sections)

The final audit found `RecordSink` still retained publication/ready function
pointer members. Root replaced them with borrowed `RecordPublisher` virtual
operations; `PacketTarget` derives from it and owns the existing synchronous
transport/telemetry behavior. Tests migrated; Tx packet tests explicitly check
ready-once-before-publish, final packet identity and publication failure order.
Only four source files changed after the 15:33 checkpoint: `Ztls.hh`,
`ZtlsBuf.hh`, `ZtlsTxPacketTest.cc`, `ZtlsRxPacketTest.cc`.

Latest pipeline is terminal and passing: build session22065 exit0 (no compiler
warnings), unit68161 exit0 (21 executables/122 tests), extra50102 exit0
(itest3/15, native vault1/1, age build, all five reference modes both directions,
and HTTP byte/diagnostic/file-error checks). Evidence: `phase3-publisher-*`.
New full source checkpoint: `source-checkpoint-publisher-final.json`.

Old broker PID2409467 terminated during continuation; verified no make workers
were live, removed stale FIFO and started a detached replacement PID2446951.
Authoritative PID file: evidence `jobserver.pid`; same FIFO/run-make wrapper.
Current agents (old handover agents no longer exist):
`/root/final_audit` finishing full lexical/AST/map audit;
`/root/rebuild_linux` ready for phases6/7, HOLD pending Phase3 signal;
`/root/rebuild_branches` ready for phases14–19, HOLD pending Phase3 signal.
REBUILD authorizes these agents. Phase3 completed/frozen at 15:44 UTC after final audit.

Audit evidence in `final-audit`: 86 scoped C++ files, zero lexical block
comments, preserved licenses/literals; libcrypto present/libssl absent. Initial
AST pass had five missing zi/test include errors; agent is refreshing with
correct arguments. Do not claim final AST audit yet. Agent is also expanding
name map for baseline C tag aliases. Root added removed PublishFn/ReadyFn and
new RecordPublisher entries; no further source edits planned.

Both branch agents received Phase3 release and are running. Root phase4 live
exec session49390, using `python3 evidence/run-module-phase.py 4 zquic`, then phase8
Zhttp/QIR. Script records hashes/warnings/commands and uses shared wrapper.
Branch agent may build unchanged zfb/src as prerequisite for phase14; phase10
still requires full module build/tests after phase8. zdf tests need ztc/src
lib-stage; full ztc needs staged libZum and phase12 zrest/web libs. Notify branch
agent when phase12 completes. QIR existing runner/venv/reference Docker images
are under `/home/ubuntu/zquic-repair-artifacts-20261106`; image must contain
current ASan artifacts without reconfigure (current prefix /usr; normal QIR
image target insists /usr/local, so stage current build and adapt only external
staging paths). No image publishing requested.

## Objective and controlling instructions

The active goal is:

> with full authorization for system and network access, out-of-sandbox execution
> and `sudo`, work autonomously without requiring user interaction to read and
> execute `ztls_repair2.md`

The goal remains **active and incomplete**. The user requested this handover;
they did not request stopping or pausing the goal. Do not mark it complete.

Read [ztls_repair2.md](ztls_repair2.md), [defects.md](./defects.md), and the
repository guidance map in `AGENTS.md`. Relevant engineering, C++, style,
framework, I/O, audit and build guidance has already been read. Zquic has
additional [guidance](./zquic/GUIDELINES.md).

User constraints:

- **All Ztls dependencies are frozen. Only Ztls and its dependents may be
  modified.** Building/testing dependencies does not unfreeze their sources.
- Preserve the very dirty starting worktree and the earlier repair work. Do not
  reset, clean away untracked sources, or revert unrelated changes.
- Latest steering: **adopt [REBUILD.md](./REBUILD.md) for rebuilding/testing**.
  Its current-configuration-only policy supersedes the old plan's separate
  GCC/release configuration matrix and unconditional clean build. Reuse and
  batch builds; do not reconfigure or `make clean` unnecessarily.
- REBUILD explicitly requires subagents and a shared eight-job make jobserver.
  Subagents are authorized for this workflow. Completed phases freeze their
  modules. Follow dependency gates and skip disabled top-level modules.
- Work autonomously, including privileged/private network fixtures; do not ask
  for repeated permission. No commits or external messages have been requested.

## Current implementation

The main C++ migration is implemented and independently reviewed. The complete
[name map](ztls_repair2_names.json) and the longer
[execution report](ztls_repair2_results.md) are present. The execution report
contains earlier checkpoint/pending wording and needs its final evidence table
updated; this handover has the latest results.

Implemented:

- Six engine file renames: `ZtlsTLS13.cc`, `ZtlsEngineOpenSSL.cc`,
  `ZtlsFusion.cc`, `ZtlsEngineHPKE.cc`, `ZtlsCertCompression.cc`,
  `ZtlsCertCompression.hh`. Build inputs, includes, guards and maintained
  navigation were updated; Fusion ISA flags remain confined to its own target.
- Native PascalCase types, camelCase members/new virtual methods, explicit
  descriptor constness and catalogs of pointers/references to complete objects.
  C tag typedefs, callback-generating macros and macro-generated hash tables
  were removed. ECH/handshake/hash/early-data enums use framework conventions;
  internal `EncodeCHMode` uses an anonymous enum in a namespace.
- Converted 709 C block comments in 33 C++ files using a lexical scanner.
  Non-comment language tokens were checked unchanged at conversion time.
  Strings, directives, fixture bytes, disabled diagnostics and full licensing
  text were protected. All nine upstream notices were independently compared
  with the starting archive after marker/whitespace normalization and matched.
- Virtual cipher/AEAD/hash/key-exchange interfaces and factories. Complete
  concrete contexts use their own first-base named `ZmNHeap`; no prefix-size
  allocation, fake `super` inheritance or offset-zero object recovery remains.
- Real inherited Fusion 128/256-bit GCM storage; owned GHASH arrays and virtual
  growth/setup. `FusionEcbContext` is now initialized, noncopyable and owns its
  expanded-key cleanup through a destructor. Explicit disposal is idempotent;
  reinitialization retires old keys; enclosing objects rely on member cleanup.
- Native-state hash cloning without copying polymorphic objects. Digest
  finalization and deletion are separate. `HashContext::final` returns status;
  HMAC snapshot returns `Ztls_ERROR_NOT_AVAILABLE` without changing output/state,
  and unsupported HMAC clone returns null.
- Virtual clock, RNG, ClientHello, certificate/signature/compression, ticket,
  traffic-key, extension and ECH hooks, plus message emitters and Zquic extension
  collection. `recordLayer()` replaces function-address identity checks.
- Owned `VerifySignature` objects replace the retained function-pointer/void*
  pair. Success, malformed/unexpected messages, provider rejection, reset and
  teardown release the object exactly once. Native signing job retirement and
  shard ownership remain intact.
- Owning native sign/verify hooks, crypto context bases and signature verifiers
  are noncopyable. `Cxn` is an exposed-data-first struct.
- Removed the unused `ExtensionDecoder` declaration; the map records it under
  `removedTypes`, not as a surviving renamed type.

Independent review found and root fixed two concrete hazards:

1. Fusion one-shot supplementary encryption assumed any cipher was a Fusion
   context and used the payload's AES round count. It now checks actual dynamic
   type and matching rounds once at the operation boundary. Other providers,
   secondary-base wrappers and different widths use the generic virtual
   supplementary operation after all ciphertext/tag bytes exist. The native
   fused fast path is retained.
2. EC initialization failure could release the retained EC key twice. A test
   interposes native `EC_POINT_point2oct` to fail encoding after ownership is
   staged and counts native final release through OpenSSL ex-data cleanup. The
   old path reproduced premature release and an ASan crash when the caller
   subsequently freed its key. `x9_62_init_key` now detaches `privkey` before
   deleting the failed partial context, preserving transfer-on-success.

The review agent rechecked the final ownership changes and reported no new
concrete correctness issue. This is review evidence, not a replacement for the
remaining completion audit.

### New and extended tests

`ztls/test/ZtlsEngineObjectTest.cc` is in the normal test manifest. It covers
SHA vectors, clone/reset independence, HMAC rejection/reset, AES vectors,
secondary polymorphic-base adjustment/destruction, named-heap release, safe
pre-release clearing, AEAD vectors/tag rejection/optional capabilities,
OpenSSL/Fusion mixed supplementary providers, mismatched widths, both available
Fusion widths and alignment checks, every configured key-exchange group,
partial native cipher/AEAD failure, and the EC transfer-on-failure regression.

`ZtlsRawHandshakeTest.cc` covers all six verifier lifetime cases, ECH
acceptance/rejection, ClientHello/extension hooks, real Brotli compressed
certificate handshakes when available, resumption, retry, epochs and KeyUpdate.
The ECH tests use their own message drive; the older shared exchange helper's
assumption about early ticket output does not apply to ECH. SNI comparisons
exclude the stored NUL via `ZuCSpan{serverName.data()}`.

### Retained native boundaries

OpenSSL ASYNC/RSA adapter signatures, ticket callback **parameters**, native OS
and OpenSSL types, and the `ZtlsVaultStore` C-linkage factory remain native.
`VaultStoreFn` uses normal C++ alias syntax. Existing `ZmFn` async continuations
remain scheduling/lifetime state. The object test's C symbol interposition is a
native test boundary, not an object dispatch table. No dependency was modified.

## Current configuration and process state

Current build configuration is **Linux x86-64, Clang ASan `-O1 -g -DZDEBUG`,
`/usr`**, DPDK/SQLite/Gtk enabled, PostgreSQL/QuickFIX disabled. Recorded
configuration: `./z.config -c -D -P /usr`; config.h remained unchanged. Do not
switch configurations for this task after the user's REBUILD instruction.

All builds/tests launched so far are **terminal**. The latest complete Ztls
pipeline, exec session **70055**, returned **0**. Do not restart it based on
stale log observations.

The only intentional live process is the shared jobserver:

- Python PID **2409467**, exec session **55565**; observed live at handover.
- FIFO: `/home/ubuntu/ztls-repair2-evidence/jobserver.fifo`.
- Server: `/home/ubuntu/ztls-repair2-evidence/jobserver.py`.
- **Every top-level make call must use**
  `/home/ubuntu/ztls-repair2-evidence/run-make`.

The wrapper reserves one implicit slot from the eight-token FIFO and invokes
GNU make with `MAKEFLAGS=-j --jobserver-auth=fifo:...`. Recursive makes inherit
that jobserver. Do not start independent `make -j8` instances or add another
jobserver. The wrapper strips `-j8` if supplied. Verify the PID/session/FIFO are
still live before use; a FIFO alone is not authoritative process evidence.
Do not run the broker again while this one is alive. Retire the broker and FIFO
when all REBUILD work is finished.

## Authoritative passing results

Latest final-source Ztls pipeline:

| Check | Result | Evidence below `/home/ubuntu/ztls-repair2-evidence` |
| --- | --- | --- |
| `run-make -C ztls all` | Passed; no build warnings found | `phase3-ztls-owned-build.log` |
| Optional `ztlsageinterop` build | Passed | `phase3-ztls-age-build.log` |
| `run-make -C ztls/test test` | **21 executables, 122 top-level tests passed** | `phase3-ztls-owned-unit.tap` |
| `run-make -C ztls/itest test` | **3 executables, 15 tests passed** | `phase3-ztls-owned-itest.tap` |
| Real native vault interop | **1 executable, 1 test passed** | `phase3-ztls-owned-interop.tap` |
| EC failure regression after fix | Passed, release count 0 before caller release and 1 afterward | `ownership-fix-after.tap` |
| Independent final review | No new concrete issue after fixes | `/root/object_review` messages |

The native repeated-pause integration emits the known runtime warning that
ASan does not fully support `makecontext/swapcontext`; its assertions passed.
This is not a compiler warning and was not suppressed.

**`ownership-probe-before.tap` is intentionally failing pre-fix evidence**:
it reproduced the EC ownership bug and contains an ASan crash. It is not an
unresolved current failure. Other earlier failed checkpoint logs are also
retained as causal evidence. Use the latest `owned-*` and after-fix results.

Current source/build-input SHA manifest (1,729 files):
`source-checkpoint-20261120T1533.json`. No source changed between the latest
pipeline and this snapshot. `outside-scope-checkpoint.json` is `[]`: no tracked
file outside Ztls/Zquic changed from this goal's starting snapshot.

## REBUILD phases and agents

All three agents currently report completed and can be restarted with
`collaboration.followup_task`. None has an active build/test process.

| Agent | Work and authoritative evidence |
| --- | --- |
| `/root/rebuild_foundation` | Phase 1 passed: 137 executables / 2,245 tests across zu/zm/zt/ze/zf/zi/zv. Phase 2 Ztcp passed: 3 / 7. Phase 3 Zdbus passed: 7 / 26. All source hashes unchanged, no warnings/residue. Logs/status/manifests under `rebuild-foundation/phase-1-*`, `phase-2-*`, `phase-3-dependency-*`. |
| `/root/rebuild_linux` | Phase 5 Zpkt passed: 6 unit executables / 18 tests plus all AF_XDP lifecycle modes, filter/wake, standalone and software-DPDK packet/wake/loop checks without skips. Sources unchanged. Evidence `rebuild-linux/phase5-results.json`. Awaiting Phase 3 signal before Phase 6. |
| `/root/object_review` | Read-only D1–D5/ownership/license review. Found the supplementary and EC issues and copyability hazard, then checked their repairs. No edits/builds. |

**Frozen completed modules:** zu, zm, zt, ze, zf, zi, zv, ztcp, zpkt.
Zdbus passed and remains source-frozen under the original dependency freeze.
**Phase 3 has deliberately not been declared globally complete/frozen yet**:
finish the remaining Ztls reference/example and final source audits first, so a
newly demonstrated Ztls defect can still be repaired before that gate closes.

Skip `zdb_pq` (disabled) and Phase 20 `zdash` (commented out in top-level
Makefile.am). Other enabled phases 4 and 6–19 remain outstanding.

Linux agent already read the relevant fixture documentation and prepared:

- Phase 6 Zutcp native tests and Ztcp/Ztls application drivers in private
  fixtures, IPv4/IPv6 UDP/mixed tests, DPDK and the independent 36-case kernel
  interoperability matrix.
- Phase 7 Zfix build/unit suite and functional kernel/native/DPDK comparisons,
  both families, bridge captures and `zfix/bench/check-wire.py`. Current ASan
  observations must not be reported as optimized performance measurements.

Use that agent's existing context rather than rebuilding its inventory.
`sudo -n`, namespaces, networking/capture utilities and DPDK PMDs are available.
The fixture docs' older release/reconfigure/clean suggestions are superseded by
REBUILD's current-configuration-only instruction.

## Immediate successor actions

1. Read this handover and check the current worktree/process state. Preserve
   all source changes. Check broker PID/session before using the shared wrapper.
2. Run the age reference round trips and HTTP example checks against the latest
   built artifacts. Existing prior-run scripts are available (read before use):
   `/tmp/ztls-repair-age-roundtrip.py` and `/tmp/ztls-repair-example-check.py`.
   They cover all five age modes in both directions and exact byte comparisons;
   the HTTP script checks request/output bytes, usage/port diagnostics and file
   creation failure. Save fresh results under the evidence directory. These are
   earlier-goal tools; do not claim their old results prove this implementation.
3. Current real vault interop passed with
   `PATH=/tmp/ztls-repair-fixture:$PATH`. That pre-existing private fixture
   provides reference age binaries and a private GNOME Keyring daemon with its
   own library/schema environment. Do not replace system packages/libraries or
   delete unrelated prior user artifacts. Keep newly created phase residue out
   of `/tmp` and the worktree after completion.
4. Finish the final lexical/AST/name/frozen-source/linkage audit. Earlier AST
   and baseline artifacts are under
   `pre-rebuild/ztls-repair2-start/`; do not rerun the one-off migration scripts.
   Inspect **all owned enums/types**, not only `_t`/`st_` patterns (that broader
   check caught `encode_ch_mode`). Check ownership and real native boundaries,
   not only search counts. Check `readelf -d ztls/src/.libs/libZtls.so` confirms
   libcrypto and no libssl; an earlier current-source check did so, but record
   final evidence. The standalone Apache license is unchanged and distributed.
5. If these Ztls checks pass, declare Phase 3 complete and freeze Ztls. Notify
   `/root/rebuild_linux` to start Phase 6 through the shared wrapper. Start
   Phase 4 Zquic build/unit suite (Phase 2 already passed); update dependent
   callers if needed. Do not edit frozen Ztls merely to accommodate a caller.
6. Execute the remaining enabled REBUILD phases with the documented dependency
   gates and shared total concurrency of eight. Independent branches may be
   delegated to the completed agents. Include QIR interoperability and required
   network/benchmark fixtures; do not substitute a smaller unit-only matrix.
7. Update `ztls_repair2_results.md` with final phase outcomes, current hashes,
   complete D1–D5 evidence, limitations and any real unresolved blockers. Update
   this handover if work spans another successor. Only mark the goal complete
   after the complete requirement-by-requirement audit passes.

## Worktree and evidence cautions

The initial worktree had about 120 modified files from the previous repair and
broader dependent migration. Old engine paths now appear as deleted and new
names as untracked; this is expected. Existing
`ztls/itest/ZtlsPacketCert.hh` and `ztls/test/ZtlsRawHandshakeTest.cc` were already
untracked before this goal and contain important work. The new object test and
six renamed engine files are also untracked. Do not remove them as residue.
The pre-existing deletion of `ztls/src/engine/chacha20poly1305.h` is unrelated to
this execution's filename renames. Root planning/status files may be ignored by
git, but are real handover artifacts.

Starting diff/source archive/hashes and the implementation-stage scripts/logs
were moved from `/tmp/ztls-repair2-*` into
`/home/ubuntu/ztls-repair2-evidence/pre-rebuild/`. Many archived scripts contain
old `/tmp` paths and are historical, **not idempotent commands to rerun**.
No completed current-stage temporary files remain under that task prefix.

`clang-format-22` was installed as tooling, with new LLVM/Z3 packages and no
package upgrades. Formatting used the repository configuration with its
98-column guidance, no comment reflow/qualifier rewriting, and hard-tab
alignment. The formatter configuration is in the archived evidence directory.
No OpenSSL or Z dependency implementation was changed.

The prior goal's independent optimized-libcrypto Valgrind reproducer and its
portable-path results are historical external evidence, not a current Ztls
failure and not a reason to reconfigure this run. REBUILD now controls the
verification configuration. Unsupported native platforms (e.g. Windows vault
and ARM runtime) must be reported explicitly rather than claimed tested.
