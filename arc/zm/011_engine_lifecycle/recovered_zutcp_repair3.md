# Zutcp repair 3: one multiplexer backend instance

## Objective and boundary

Complete this repair before DPDK work. Applications use Ztcp, or Ztls above it,
through ZiMultiplex. Zutcp implements an alternate ZiMxPlugin backend; it is not
another application networking API. The app constructs and configures
Zutcp::Instance and statically installs it through the existing ZiMultiplex::plugin() setter. Application connection and
transfer code uses Ztcp/Ztls through ZiMultiplex, not Zutcp connection classes
or protocol state. The modules zu, zm, zt, ze, zf, zi, zv, zxdp, ztcp and zfix
are frozen: do not modify their source, headers, tests, build inputs or docs.
Rebuilding them does not authorize repairs in them. No dynamic module loading
or string-option configuration belongs
to this repair.

One Zutcp::Instance provides outbound connections and listening/accepted
connections for its multiplexer. It implements ZiMxPlugin and thereby Ztc::Mx,
not Ztc::Hub. Delete the copied Zutcp::Hub<App>, Client, Server, HubParams,
ClientParams, ServerParams and nativeInstance() bridge.
Internal connection and listener records remain necessary; separate client/server
owner engines do not. Do not replace the unwanted API with renamed wrappers.

This is an implementation repair, not DPDK implementation. Keep AF_XDP, existing
TCP behavior and packet/pool contracts. Do not combine the independent Zdb TxTCP
allocation/exhaustion repair with this change. Preserve concurrent edits already
in the working tree, including the removal of ZutcpLog and its test.

## 1. Use the existing plugin boundary

Keep app-owned static bootstrap: construct one Zutcp::Instance for the mx,
initialize it with init(Params params), using the single InstanceParams value
while stopped, then install
it through the existing ZiMultiplex::plugin() setter before allocator registration.
Keep the existing ZiMxPlugin constructor and virtual operational interface.
No Zi changes, plugin factory, module loading, serialized options or new generic
configuration API are required. Preserve allocator/provider lifetimes and the
existing stopped-state plugin installation contract.

Application bootstrap may include Zutcp headers and name Instance and its typed
configuration. That does not authorize direct application use of transport
connections or a second Hub/Client/Server API. No Zi or Ztcp source may include a
concrete Zutcp header or link against libZutcp.

## 2. Consolidate the transport owner

Move responsibilities from Zutcp.hh's Hub and Server and Zutcp.cc's nested
client/listener owner engines into the existing Instance implementation.

* Use the single InstanceParams record for device/pool/scheduler setup and TCP
  policy. Fold all live HubParams fields into that single stopped-state policy:
  SACK, window scaling, timestamps, ECN, maxData, admission/retained-tuple/cookie
  bounds, connection/user/close/idle timeouts, heartbeat, payload cap, RTO bounds,
  TLP peer delay, ACK hold, control reserve and Rx retention. Preserve defaults,
  validation and units. Error reporting belongs to plugin setup and Zi callbacks,
  not a second application Hub error callback. Do not silently lose an old setting.
* Keep one shared admission ledger, secret/ISN/TFO state, closed-tuple history,
  endpoint/tuple routing and control/data pool ownership per Instance. Internal
  listeners retain only their local bind/options, accept callbacks, pending/live
  membership and listener-specific drain state. Internal outgoing and accepted
  connection records retain their own protocol state and ZiConnection association.
* Make the connection implementation refer directly to its owning Instance.
  Replace app()->nativeInstance(), nativeTx() mode branches and dynamic_cast
  discovery in production protocol paths with the already known owner. Internal
  CRTP for concrete connection behavior is allowed; it must not recreate an
  application-facing Hub, Client or Server API. Do not keep a no-instance mode
  in production merely to support deterministic unit fixtures.
* Connect and accept through the existing ZiMxPlugin virtual entry points and Zi
  callbacks. Keep one connection-owner collection capable of both directions;
  remove Connections::Client and the Server-derived listener engine. Each Zi
  connect/listen completion, association/watch notification and terminal callback
  must retain its current ordering and exactly-once behavior.
* Instance implements ZiMxPlugin and thereby Ztc::Mx, not Ztc::Hub. Remove
  synthetic client/listener hub registrations and their hub-only counters and
  configuration. Do not add a Hub telemetry adapter or another lifecycle owner.
  Ztc::Mx::allQueues() provides telemetry visibility of queues that already exist.
  Iterate Instance's own internal objects and expose their queues through the
  normalized queue telemetry interface, including connection/listener queues and
  queues within Zxdp. Delegate Zxdp enumeration to its existing allQueues().
  Visit each queue once and return the number passed to the callback. This is
  observation, not queue management. No additional container, index,
  registry, cache or other queue-tracking structure is permitted. Preserve
  existing ownership/lifetime rules during traversal; do not change frozen Zi.
* Drive all transport ownership from the existing mx Rx/Tx threads and plugin
  start/stop callbacks. Preserve the asynchronous Rx-to-Tx drain, accepted Tx
  retirement, delayed owner destruction and restart behavior in docs/IO.md.
  stopListening affects its listener; stopping the instance drains every role.

Keep internal protocol types in their existing files where practical. Make the
connection/endpoint headers private build inputs rather than advertising them as
application APIs. Zutcp.hh exposes Instance and the consolidated InstanceParams, without including
private protocol headers or defining the removed application hierarchy. Tests may include private headers
from the source tree; they are not compatibility interfaces.

## 3. Resolve paths on Rx

Reuse the existing destination-IP-based Linux route/static-neighbor lookup.
Run it on the multiplexer Rx thread during initial outbound connection setup.
Remove the non-I/O-worker selection, sender-slot fallback and worker round trip.
The existing helper uses blocking netlink queries; Rx execution of this infrequent
setup work is intentional. Do not introduce a route worker or new resolver service.

Use a direct structured result, conceptually
`ZuUnion<IPPath, ZeException> resolve(ZiIP remote, ZiIP local = {});`.
The Instance supplies its configured Linux interface identity. Preserve source-IP
selection, next-hop MAC, local MAC, route MTU and static-neighbor requirements.
Complete connection setup on Rx before the first SYN. Preserve generation checks,
error propagation and endpoint teardown safety when simplifying asynchronous
setup bookkeeping; remove counters only when no remaining setup operation needs
them. Do not add ARP/ND or routing to Zxdp.

Migrate zutcp/itest/zutcpiptest.cc with the resolver. Consume its direct success
and structured failure results inside an Rx continuation, assert Rx ownership,
then signal the control caller. Remove the held-worker cancellation case: no
route worker remains. Instead order an Rx lookup before real mx shutdown and
assert lookup completion precedes plugin-stop completion and teardown drains.
Preserve its independent IPv4/IPv6 route, static-neighbor, source selection, MAC,
MTU, endpoint unbind and packet assertions.

## 4. Migrate consumers without losing coverage

Convert zutcpclient, zutcpserver and zutcppair to Ztcp with app-owned static
Zutcp plugin bootstrap through the existing ZiMultiplex::plugin() setter. The
existing zutcpapptest.cc Ztcp path is the application integration precedent.
Keep Zutcp includes and Instance/configuration types confined to backend bootstrap. Connection and transfer code must contain no Zutcp connection types,
casts, protocol Reader/Writer calls or direct protocol-state inspection. Adapt
zutcpbench to the same static plugin ownership model. Keep the existing Zfix
benchmark bootstrap unchanged; preserve the Instance construction/configuration
contract it uses and verify it by rebuilding zfix.

Preserve command-line modes, payloads, exit status and fixture-visible readiness
needed by existing native/interop runners. Move protocol-private fault injection,
TFO authorization probes, tuple-history inspection and wire assertions out of
application examples into private test infrastructure. Preserve those assertions
at the protocol/native-test level; do not expose a replacement application API
or add a Zi feature solely to transport test hooks. Ordinary application transfer
and callback tests must exercise Ztcp -> ZiMultiplex -> plugin.

Replace unit TestApp inheritance from Hub with small test-only contexts or
private fixture access to the actual protocol state/configuration. Such contexts
must not supply a second production transport owner. Keep deterministic unit
coverage for receive queues, retained backing, recovery, timers, options and
handshake behavior. Raw backend tests may directly exercise the plugin's private
facilities; they are backend tests, not examples of application integration.

Ztcp is a dependency of the converted Zutcp executables, not of libZutcp.
Build ztcp before zutcp's executables using the explicit scoped rebuild order
below. Ztcp itself depends only on Zi and lower layers. Do not introduce a
Ztcp <-> Zutcp library cycle or change frozen modules to accommodate the repair.

## File boundary

Modify production/backend files:

* zutcp/src/Zutcp.hh, Zutcp.cc, Zutcp_.hh,
  ZutcpConnection.hh, ZutcpCliCxn.hh and ZutcpSrvCxn.hh: owner consolidation,
  configuration, endpoint/connection plumbing, telemetry and synchronous setup.
* zutcp/src/ZutcpTypes.hh, ZutcpBuf.hh, ZutcpPQueue.hh,
  ZutcpConnectionUtil.hh, ZutcpSched.hh, ZutcpRecovery.hh, ZutcpPath.hh,
  ZutcpSock.hh and ZutcpDiag.hh: make the required private include graph
  idempotent with direct prerequisites. Keep public configuration types/defaults
  in Zutcp.hh so installed bootstrap headers do not include private protocol
  implementation headers.
* zutcp/src/ZutcpConnection.cc: include private ZutcpConnection.hh explicitly
  after the backend umbrella so CxnTimer remains declared when the umbrella no
  longer includes connection implementation headers. Make prerequisite includes
  explicit in the private header graph.
* zutcp/src/ZutcpTypes.cc and zutcp/src/ZutcpDiag.cc: add explicit declaring-header
  includes if the umbrella change removes their required transitive declarations.
  These include adjustments propagate the umbrella change; do not refactor
  otherwise unaffected includes.
* zutcp/src/Makefile.am: installed/private header boundary; keep library linkage
  independent of Ztcp. No new production source file is required by this plan.
* zutcp/example/Makefile.am, zutcp/util/Makefile.am and
  zutcp/bench/Makefile.am: build order and executable include/link boundaries.
* zutcp/example/zutcpclient.cc, zutcp/example/zutcpserver.cc,
  zutcp/util/zutcppair.cc and zutcp/bench/zutcpbench.cc: consumer conversion.
* zutcp/bench/analyze-wire.py and zutcp/bench/analyze-wire-selftest.py: update
  benchmark evidence checks for normalized public connection/queue telemetry;
  retain private pool/admission checks in native infrastructure.

Modify test sources/infrastructure:

* zutcp/test/ZutcpConnectionFixture.hh, ZutcpTestAlloc.hh, ZutcpAPITest.cc,
  ZutcpBufferTest.cc, ZutcpConnectionStateTest.cc, ZutcpDataTest.cc,
  ZutcpHandshakeTest.cc, ZutcpLoopTest.cc, ZutcpRxAccountingTest.cc,
  ZutcpRxAdmissionTest.cc and ZutcpTimerTest.cc; zutcp/test/Makefile.am.
* zutcp/test/ZutcpConnectionTest.cc, ZutcpCongestionTest.cc, ZutcpPMTUDTest.cc,
  ZutcpPQueueTest.cc, ZutcpRecoveryTest.cc, ZutcpRttLossTest.cc,
  ZutcpRuntimeTest.cc and ZutcpSockTest.cc: propagate explicit private-header
  includes and initialize real Instance-backed protocol/producer state where
  their old isolated setup relied on the removed mode.
* zutcp/itest/zutcpmxtest.cc, zutcpstacktest.cc, zutcpapptest.cc,
  zutcppairtest.cc, zutcpiptest.cc and Makefile.am. Retain optional Ztls consumer
  coverage without rebuilding modules outside the allowed set.
* Create private zutcp/test/ZutcpTestInstance.hh for shared unit/backend test
  support. Reuse existing protocol assertions and existing native driver sources
  for protocol-specific probes instead of adding production hooks.
* zutcp/itest/zutcppairfixture.sh, zutcpmxfixture.sh, zutcpappfixture.sh,
  zutcpmxlossfixture.sh, zutcprecovery.py, zutcpoptions.py and zutcptfo.py;
  zutcp/interop/zutcpkernelfixture.sh and zutcptcp.py: adjust application launch
  and probe placement only as required; preserve independent wire checks.

Update docs: zutcp/README.md, GUIDELINES.md, test/README.md, itest/README.md,
util/README.md, bench/README.md and interop/README.md only
where it describes the removed Zutcp application transport API. Document static
Instance configuration and existing plugin installation in zutcp/README.md.
Update concepts_brief.md and the DPDK review report to use this repaired baseline
after implementation, not to claim it is done now.
Regenerate affected Zutcp Autotools outputs using repository practice. Do not
modify frozen build inputs or tracked generated outputs in frozen modules.
Do not restore files removed by other active work or edit unrelated modules.

## Scoped rebuild procedure

Adopt [REBUILD.md](REBUILD.md)'s execution and debugging procedure with the scope
and freeze restrictions here taking precedence over its full phase list:

* Rebuild only zu, zm, zt, ze, zf, zi, zv, zxdp, zutcp, ztcp and zfix. Do not run
  the full Phases 1–18 or an unrestricted top-level build. All of these modules
  except zutcp remain frozen throughout; diagnose/report a frozen-module defect
  without changing that module or silently expanding the repair.
* Use clang debug only. ASan, LSan, gcc, MinGW and ARM builds are out of scope.
  Reuse compatible existing builds, batch rebuilds, and do not make clean
  unnecessarily. Any necessary configuration transition or clean/rebuild must
  stay within the allowed module set.
* Use subagents for independent work and one shared make jobserver with total
  concurrency 8 across all agents. Do not give each agent an independent -j8
  build. Respect library dependencies and finish src before its dependent
  test/util/itest/example/bench/interop directories. Build the lower layers in
  order zu, zm, zt, ze, zf, zi, zv; build zxdp and ztcp before Zutcp executables,
  then rebuild zutcp and zfix. Use explicit module/directory targets rather than
  broadening top-level traversal or modifying frozen Makefiles.
* Run applicable suites for the allowed modules with make -C <module>/test test,
  and the scoped native/interop fixtures below. Repair defects only in Zutcp.
  Do not rebuild zdbus, ztls or any other unlisted module to enable optional
  consumer checks. Run existing compatible Ztls consumer coverage only if its
  prerequisites are already available; record unavailable coverage separately.
* Follow REBUILD.md for autonomous execution, external listeners/debugging and
  ptrace, subject to the execution environment's actual permission requirements.
  Use valgrind outside the sandbox when diagnosing memory corruption. Remove
  task-created test/crash residue from /tmp and the worktree after each phase;
  preserve other active work and reusable build outputs.

## Buildable checkpoints and acceptance

1. In one atomic source change, consolidate owners/configuration/telemetry,
   convert all removed-API callers and adapt fixtures/build order. There is no
   intermediate compatibility Hub/Client/Server layer. Complete the scoped
   clang-debug rebuild above and run the complete Zutcp unit suite before native
   verification; do not build the full configured tree.
2. Run existing privileged AF_XDP native drivers in the repository's isolated
   namespace fixtures, independent kernel-peer interop, and Ztcp application
   drivers. Run optional Ztls coverage only under the scoped procedure above.
   Use docs/BUILD.md and current test READMEs for exact commands, subject to the
   allowed rebuild set and freeze. Skips are not acceptance of required checks.
   Preserve existing protocol/wire checks and record environmental limitations
   and unavailable optional coverage separately from passed tests.

Add or adapt meaningful assertions for one instance simultaneously listening
and connecting, multiple listeners, failed connect/listen cleanup, stopListening
while other roles remain active, stop/restart with both roles and retained backing.
Verify held Tx/Rx backing survives completed stop unchanged, then return those
leases before rebinding the same pools on restart, as frozen Zxdp requires. Cover
allQueues() enumeration of the actual Zutcp and Zxdp queues, with no
omissions, duplicate visits or additional queue-tracking structures. Verify
native Tx pool exhaustion still follows existing connection-failure policy and
teardown drains.
Retain registration-time MTU clamping, static routes/neighbors, boolean send/ACK
publication, intrusive IOBuf receive retention and allocator/provider lifetimes.

Finish with git diff --check, clean build diagnostics and a source/dependency scan:
Zutcp concrete types in applications are confined to Instance/configuration
bootstrap; no Zutcp Hub/Client/Server hierarchy, nativeInstance() or aliases
remain; libZi/libZtcp do not depend on libZutcp; libZutcp does not depend on
libZtcp. Internal low-level unit fixtures and backend integration drivers are
explicitly separate from application code.
Verify the installed backend umbrella and public bootstrap headers compile
without source-tree private headers. Verify zu, zm, zt, ze, zf, zi, zv, zxdp,
ztcp and zfix have no task-induced source, test, build-input or documentation
changes; preserve their pre-existing concurrent edits. Record scoped build/test
results and remaining limitations before returning
to DPDK.
