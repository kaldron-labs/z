# Lifecycle consolidation with ZmEngine

## Objective

Use `ZmEngine` as the canonical start/stop controller for `ZiResolver`,
`zjrpc`, `zmcp`, `zrest`, `ztc`, and `zum`. In `zhttp`, make `PoolImpl` and
`ClientCore` engine completion cover their entire lifecycle, including work
currently performed before or after their transport controllers complete.

This is an implementation plan. Do not rebuild while the user's no-rebuild
instruction remains in effect. Preserve existing working-tree changes.

## Required contract

- `init` establishes configuration and resources with the engine stopped.
- `start` and `stop` use `ZmEngine` transitions, callback handling,
  idempotence, and pending opposite operations. Support start after a
  completed stop without requiring another init.
- `started(true)` means the entire component is ready, including its
  dependencies. Failed startup must finish rollback before `started(false)`
  exposes Stopped.
- `stopped(true)` means all component-owned work has drained or been
  cancelled, all relevant shard continuations have completed, and teardown
  can safely proceed. A stopped transport alone is insufficient.
- `stopped(false)` restores Running under the canonical engine contract.
  Establish how each implementation preserves or restores an operational
  state before reporting that result. Do not map a prior request or protocol
  failure to lifecycle failure after shutdown has completed successfully.
- The application must complete stop before calling `final` on a started
  component. `final` must neither call stop nor wait for shutdown. It may use
  `ZmAssert_` to enforce Stopped and drained-resource preconditions.
- An initialized component that never started, or whose startup failed and
  completed rollback, can be finalized directly. Inspect resource destructors
  as well as explicit final bodies for hidden joins or waits.
- Use assertions for fatal application contract violations. Handle expected
  network, protocol, cancellation, and resource-pressure failures through
  normal completion/error paths.

`ZmEngine` supplies start/stop control, not init/final implementations. Keep
resource initialization and finalization in their owning component.

## Design rules

1. Give each independently controlled component one authoritative engine.
   Prefer direct CRTP inheritance; use a contained controller where an
   existing facade or private implementation requires it. A child transport
   can retain its own engine, but must not determine its parent's state.
2. Implement `start_()` and `stop_()` as asynchronous operations ending in
   `started(ok)` and `stopped(ok)`. Use the existing owner-shard dispatch
   facilities and engine spawn/wake hooks where necessary. Do not introduce
   a control thread merely to use `ZmEngine`.
3. Remove duplicate lifecycle enums, start/stop waiter queues, and flags such
   as `m_stopDone` and `m_finalOK` once engine completion covers their purpose.
   Retain protocol states, ingress gates, and per-shard drain bookkeeping
   where they represent distinct operational facts.
4. Keep Rx and Tx state on their owning shards. Engine synchronization does
   not authorize cross-shard access. Snapshot fixed metadata and post handles
   for variable-size data using the existing framework patterns.
5. Expose engine APIs with `using` declarations where sufficient. Retain
   wrappers only when they add initialization checks, dispatch, or genuine
   result translation. Propagate API changes to dependents without shims.
6. Review callback lifetime and reentrancy before replacing existing queues.
   Preserve the repaired idempotent engine paths that unlock before invoking
   callbacks. Check synchronous hook completion, queued opposite operations,
   and callbacks that finalize an owner; do not promise destruction safety
   while an operation or continuation still requires that owner. Any further
   demonstrated engine defect belongs in `ZmEngine`, not a module workaround.

## Implementation order and scope

### 1. ZiResolver

Files: `zi/src/ZiResolver.hh`, `zi/src/ZiResolver.cc`.

- Make resolver `Main` use an engine for its complete scheduler, event-loop,
  and resolver-channel lifecycle. The scheduler's engine is only a child.
- Replace the private Stopped/Starting/Running/StopPending/Stopping lifecycle
  and associated start/stop callback queues with engine control. Review the
  existing Finalizing state against the application-owned final precondition.
- Start the scheduler and loop in order; finish failure rollback before
  completing startup. Stop query admission, timers, and outstanding resolver
  requests; drain the loop and scheduler before completing stop.
- Separate engine boolean completion from resolver diagnostic payloads.
  Adapt or change the public result API deliberately and update all callers;
  do not recreate an independent lifecycle queue to preserve the old API.
- Address the current final path's scheduler destruction/control-thread join:
  establish a completion boundary and ownership arrangement that permits
  final to release already-quiescent resources without waiting.
- Ensure a subsequent start can recreate the necessary runtime resources
  from retained configuration.

### 2. zhttp

Files: `zhttp/src/ZhttpClientImpl.hh`, `zhttp/src/ZhttpClient.hh`,
`zhttp/src/ZhttpClient.cc`; inspect `ZhttpTransport.hh/.cc` as dependencies.

**PoolImpl**

- Add complete-pool engine control. Keep `m_hubs` as the child transport
  aggregate rather than treating its state as the pool's lifecycle state.
- Complete startup only after transports, Rx state, Tx state, and request
  queue admission are ready.
- Move ingress shutdown, timer/discovery cancellation, transport shutdown,
  Tx drainage, and the final Rx continuation into the engine stop operation.
  Preserve the existing queue boundaries that retire already-dequeued work.
- Complete stop only when request slots, links, discovery posts, and queued
  owner callbacks are quiescent. Assert that state in final.
- Reset operational state within startup so repeated start/stop cycles work.

**ClientCore**

- Give the complete client an engine boundary that includes resolver
  startup/shutdown and the pool aggregate currently held in `m_ctl`.
- Start the owned resolver before pools. Roll back dependencies started by
  this attempt if a later stage fails. Preserve externally owned resolver
  semantics; do not stop a dependency the client does not own.
- Complete stop after pools and any owned resolver have fully stopped.
- Keep the typed client/pool facade delegation, while ensuring public
  completion reports this complete operation rather than an inner engine.

### 3. zjrpc

Files: `zjrpc/src/ZjrpcStdio.hh`, `ZjrpcClient.hh`, `ZjrpcServer.hh`.

- Adopt engine control in the shared `IOEndpoint` used by `IOClient` and
  `IOServer`; avoid adding another engine to each facade for the same work.
- Adopt complete-endpoint engines for `HTTPClient`, `HTTPServer`, `WSClient`,
  and `WSServer`. Include RPC cancellation/drain and connection cleanup in
  stop completion, beyond HTTP/WebSocket transport completion.
- Preserve application protocol errors separately from lifecycle results.
- Resolve stdio restart explicitly: retain configuration and establish handle
  ownership so runtime links can be reconstructed after stop. Never restart
  using a closed handle or silently take ownership of an application handle.

### 4. zmcp

Files: `zmcp/src/ZmcpClient.hh`, `ZmcpServer.hh`.

- Adopt engine control for `HTTPClient_::Client` (public `HTTPClient`),
  `IOClient`, `WSClient`, `HTTPServer`, `IOServer`, and `WSServer`.
- Include MCP peer/session cleanup, RPC/batch cancellation, SSE producers,
  request contexts, and outstanding owner-shard work in stop completion.
- Keep MCP handshake/session protocol state separate from lifecycle state;
  define which readiness condition startup promises using the existing API.
- Share lifecycle implementation where endpoint bases genuinely own the same
  operation. Do not put engines on parser/dispatcher classes merely because
  they have an init method.
- Apply the stdio ownership/reconstruction solution consistently with zjrpc.

### 5. zrest

Files: `zrest/src/ZrestClient.hh`, `ZrestServer.hh`.

- Give Client and Server engines covering HTTP plus REST-owned work.
- Include calls, responses, SSE work, and completion callbacks in the drain
  boundary; remove parallel completion flags when redundant.
- Make synchronous and asynchronous startup failure produce the same stopped
  state after rollback. Reset ingress/drain state on subsequent startup.
- Preserve resilient malformed-request handling and existing response policy.

### 6. zum

Files: `zum/src/ZumService.hh/.cc`, `zumd_daemon.hh/.cc`, and lifecycle
dependencies discovered through these controllers.

- Adopt complete-component engine control for `Zum::Service` and
  `Zum::Daemon`, including their private state implementations as appropriate.
- Model startup/rollback and shutdown of HTTP, database, publication,
  maintenance, and outstanding service work in dependency order.
- Keep authentication, service readiness, and maintenance protocol state
  separate from engine lifecycle state.
- Audit the rest of the module for implementations of the same four-method
  contract. Do not infer a lifecycle from unrelated request start methods.

### 7. ztc

Files: `ztc/src/ZtcApp.hh/.cc`, `ztcagent_daemon.hh/.cc`,
`ztchub_daemon.hh/.cc`, plus dependent application entry points.

- Adopt engines for `Ztc::App`, `Ztc::Agent`, and `Ztc::Hubd`.
- Replace their independent lifecycle orchestration with engine hooks while
  preserving registration, publication, connection, and telemetry state.
- Complete startup only after the dependencies promised by each public API
  are ready. Roll back partial startup in reverse dependency order.
- Drain timers, requests, subscriptions, sessions, telemetry, and transports
  before reporting stopped. Final releases already-stopped resources.
- Audit remaining module controllers and update dependent main paths to
  complete explicit stop on every successful-start exit path.

Implement zum before ztc where ztc controllers consume `Zum::Service`.
Within every stage, update dependent code when the owning API changes.

## Dependent code and documentation

- Inspect all source, test, integration, example, utility, benchmark, and
  interoperability directories in the affected modules, plus external module
  callers found by symbol searches.
- Remove reliance on final initiating shutdown. Ensure stop is executed even
  after connection/request failure or short-circuited application conditions.
- Update lifecycle documentation and examples to state completion ownership,
  restart behavior, and the stopped precondition of final.
- Preserve the existing `ZdbusClient` name. This plan does not migrate
  `zdbus`, `zgrpc`, data-store implementations, or terminal components.

## Validation and completion criteria

Perform source/diff review during implementation. Do not build or run tests
while the no-rebuild instruction remains in effect. Record deferred checks
explicitly rather than claiming runtime validation.

When execution is authorized, build affected libraries before dependents
using the configured toolchain and `make -j8`. Exercise meaningful lifecycle
cases through existing tests, extending coverage where a case is missing:

- init followed by final without start;
- successful start, repeated start, stop, repeated stop, then final;
- restart after completed stop;
- startup failure at each dependency stage, completed rollback, then final;
- stop during startup and start during shutdown;
- multiple completion callbacks and lifecycle reentrancy;
- expected request/protocol failure followed by successful shutdown;
- outstanding requests, timers, discovery, SSE, and shard work at shutdown;
- final after stop completion, including supported callback-driven teardown;
- fatal final-before-stop misuse in an isolated process.

For each component, review that the outer engine remains Starting or Stopping
until the last dependency/shard step completes, and that no independent
lifecycle state machine or redundant completion flag survives. Confirm that
final neither initiates shutdown nor waits, and that protocol hot paths retain
their existing allocation and shard-ownership properties.
