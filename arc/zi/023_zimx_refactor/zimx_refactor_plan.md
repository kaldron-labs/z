# ZiMultiplex backend extraction

* **Author:** hrogers-kaldron
* **Status:** Final implementation plan
* **Date:** 2026-11-23
* **Source:** [zimx_refactor.md](zimx_refactor.md) and [shared backend excerpts](zimx_refactor_dup.md)

## The problem

`ZiMultiplex` contains both the shared scheduler and connection interface and the
Linux epoll and Windows IOCP implementations. Most I/O methods first test for an
application plugin, then run built-in platform code. This duplicates dispatch and
keeps operating-system state in the common type. The current tree also has many
callers that register a plugin after constructing the multiplexer, while the
checked-in `ZiMultiplex` declaration only shows a constructor plugin argument.
The migration must repair those callers as part of the change.

## Overview and goals

Select exactly one plugin for each `ZiMultiplex`. An explicit application
plugin wins; otherwise `defltPlugin(const ZiMxParams &)` constructs `ZiMxEpoll`
on Linux or `ZiMxIOCP` on Windows. The constructor owns the plugin, calls
`m_plugin->mx(this)` once, and thereafter dispatches I/O through the non-null,
stable `m_plugin` without per-call null checks. `ZiMxEpoll` and `ZiMxIOCP`
own their respective OS-specific code and state. `ZiConnection` retains the
common callback, context, and lifetime contract.

Acceptance criteria:

1. No epoll implementation remains in `ZiMultiplex.{hh,cc}`; it resides in
   `ZiMxEpoll.{hh,cc}`. No IOCP implementation remains there; it resides in
   `ZiMxIOCP.{hh,cc}`. Copy shared built-in fallback bodies into each kernel plugin. Keep the designated core helpers described below.
2. Default construction selects the matching OS backend. A supplied plugin is
   selected in the constructor and is never replaced.
3. Every `ZiMultiplex` and `ZiConnection` I/O entry point dispatches through the
   selected plugin without checking whether `m_plugin` exists. The plugin
   reference is never cleared during the object's operational lifetime; normal
   member destruction releases it after finalization.
4. Existing Linux socket behavior, `zutcp` behavior, allocator ordering,
   shutdown, telemetry, and watcher behavior pass their applicable tests.
5. Complete all applicable phases of [REBUILD.md](./REBUILD.md) in the
   current configuration. Record IOCP runtime verification as pending on Linux.

## Non-goals

* A compatibility setter or forwarding shim for post-construction plugin
  registration. Dependents change to constructor selection.
* New transport semantics, socket policy, packet format, or fallback from a
  failed application plugin to the default backend.
* Changing `ZiEventLoop`, which has a separate external-handle backend.

## Critical flows

* **Default Linux:** Given a `ZiMultiplex` with no plugin argument, construction
  creates `ZiMxEpoll`, binds it, and Linux TCP/UDP loopback, wake, stop, and
  restart use that backend.
* **Default Windows:** Given no plugin argument on Windows, construction creates
  and binds `ZiMxIOCP`; socket I/O and completion-port teardown use it.
* **Application plugin:** Given a configured `Zutcp::Instance`, construction
  selects it, binds the owning multiplexer once, completes its mx-dependent
  setup in that binding call, then uses it for allocation and I/O.
* **Setup failure:** If the plugin returns false from `mx(this)`, construction
  completes with `m_pluginFailed` set. That multiplexer cannot start.

## Technical plan

```text
application chooses plugin (or leaves argument empty)
                    |
                    v
ZiMultiplex constructor -> defltPlugin(params), only if empty
                    |
                    v
             m_plugin->mx(this)  [one-time binding]
                    |
          +---------+----------+
          |         |          |
      ZiMxEpoll  ZiMxIOCP  Zutcp::Instance
          |         |          |
      Linux I/O  Windows I/O  native TCP/UDP
```

### Plugin selection and binding

Keep `ZiMultiplex(ZiMxParams, ZmRef<ZiMxPlugin>)` as the only selection point.
Initialize `m_plugin` with the supplied reference or `defltPlugin(mxParams)`
in the member initializer list. Compile
`defltPlugin` for exactly one supported OS branch; make unsupported targets a
compile-time error. Build all common fields required by a plugin before
calling `m_plugin->mx(this)` in the constructor body, and publish the
multiplexer to `Ztc::MxMgr` only after binding succeeds. Make the setter a
one-time virtual binding operation so an application plugin can finish
mx-dependent initialization there. Calling it with a second non-null owner is
an application error. The base stores the raw backpointer; the derived binder
performs its setup. During destruction, call `final()` while `mx()` and the
allocator storage remain available, then clear the plugin's raw owner pointer
as part of teardown through a separate base-only unbind operation; do not
re-enter the derived setup hook or assign null to `ZiMultiplex::m_plugin`.

Use protected `virtual bool mx(ZiMultiplex *)` for setup. The base stores
the owner and returns true. Preserve the existing zero-argument pointer getter.
Each override returns true when its mx-dependent setup succeeds. On failure
it cleans up partially acquired resources and returns false. The constructor
calls the hook exactly once and records the result:

```cpp
m_pluginFailed = !m_plugin->mx(this);
```

A false result is permanent for this multiplexer. Keep the plugin reference
and backpointer valid until normal finalization. Reject allocator registration
and explicit allocation on this failed instance through their existing failure
returns. At entry to `start__()`, return false before implicit allocation,
worker startup or plugin activation. Remove the unconditional reset of
`m_pluginFailed` in the current start path. Keep an asynchronous activation
error local to that start attempt (pass it from `pluginStarted` to its waiter)
so it cannot overwrite the constructor result. On destruction finalize once
and remove the manager entry only if the instance was published.

### Buffer pool selection

Add `virtual bool kernel() const = 0;` to `ZiMxPlugin` and
`bool m_kernel = true;` to `ZiMultiplex`. After selecting the plugin and
before invoking its binding hook, the constructor executes
`m_kernel = m_plugin->kernel();` once. Both `ZiMxEpoll` and `ZiMxIOCP`
return true. `Zutcp::Instance` returns false. Every concrete test plugin
implements the query according to the transport it represents.

In buffer pool code, replace a positive plugin presence test with
`!m_kernel` and a negative one with `m_kernel`. In particular:

* In `allocator<...>()`, the Rx, TxUDP and TxTCP registrations use
  `bufPool(...)` when `!m_kernel`. A null pool still fails registration.
  Kernel transports use the existing typed built-in allocator.
* Delete `ZiMxPlugin::deferredBacking()` and its overrides in
  `zutcp/src/Zutcp.hh` and `zi/test/ZiIOBufTest.cc`. In
  `ZiMultiplex::alloc()`, after the existing successful-allocation check,
  call `m_plugin->alloc(m_rxPool, m_txPools)` whenever `!m_kernel`.
  The base hook returns success for providers whose pools are already backed.
  Propagate allocation errors and set `m_allocated` only on success so a
  failed attempt can retry with the same registered pools.

I/O dispatch goes directly through the selected plugin for both values of
`m_kernel`.

### Backend boundaries

For each I/O method with an existing plugin dispatch, the first edit is at
`if (m_plugin)` or its equivalent, including a check through
`m_mx->plugin()`. Preserve everything before that check verbatim. Make the
existing plugin call unconditional and move the built-in fallback into the
corresponding kernel plugins. Follow the fallback into its private helpers
and completion callbacks, including `executedConnect()`. A helper used by
the common prefix stays available to that prefix.

The existing plugin entry points determine the destinations. Move each
kernel fallback behind its matching override. Keep platform-only helpers and
request types private to the plugin. The detailed implementation below maps
both sides of every mixed function.

Ensure backend start failure, stop, finalization, and restart retain current
ownership: the Rx shard owns readiness/completion and listener state, Tx owns
sends, and cross-shard work uses existing scheduler handoffs. `ZiMultiplex`
drives one plugin lifecycle for all backends. After successful constructor setup, an activation failure leaves it
stopped and retryable under the existing allocator contract. Finalization
occurs once, including if start was never attempted.

### Stop and teardown

`ZiMultiplex::stop()` wakes Rx and asks the scheduler to stop. In
`stop__()` the control thread installs its completion waiter, calls
`m_plugin->stop()` once, and waits once for `pluginStopped(result)`.
Keep the Rx and Tx workers available while the plugin drains. After the
callback, finish scheduler shutdown and clear the scheduler wake hook.
Remove the core `rxInvoke(stop_0)` phase, its semaphore wait, and the
`stop_0`, `stop_1` and `stop_2` helpers from the core class.

Each kernel plugin owns the connection walk, last-disconnect continuation,
listener retirement and platform cleanup from those helpers. Epoll closes
pending connects and retires its eventfd and epoll fd. IOCP drains outstanding
operations before releasing the completion port and balancing Winsock startup.
Use the existing Zutcp wake protocol as the model for kernel backends.
After draining connections and pending completions, close admission to new OS
wake calls, wait asynchronously for active wake callers to leave, then retire
the wake handles and report completion. Subsequent scheduler wake callbacks
return without touching closed handles. Preserve wake access throughout the
drain itself.
The old direct post to the core semaphore becomes one `pluginStopped(result)`
notification per stop. Zutcp already drives its own connection and device
drain and reports completion through this callback.

Stop releases resources for the current run. Registered allocators and
their backing survive restart under the existing contract. At destruction
the core calls `final()` with the owner and allocator storage still available,
then detaches the plugin and releases that storage.

### `zutcp` construction order

The selected `Zutcp::Instance` must exist before `ZiMultiplex`. Change its
`init` to validate and retain configuration that does not require an mx:
`Zpkt::Env`, an owned interface name, and `InstanceParams`. It must not
request a `Zpkt::Nif`, register allocators, derive Rx/Tx owner IDs, size the
ingress pool, or assign queue ownership yet. Its `mx(this)` override performs
those steps once, after calling the base binder. The current stopped-state
check in `init` goes away; the constructor supplies a newly stopped mx.
`Zpkt::Env::nif(mx, name)` stays the factory for a Nif bound to that mx and is
called during binding. This avoids changing the packet provider interface.
The binding step then validates interface geometry, creates reserved pools,
derives ingress sizing and queue owners, and installs native allocators before
the application requests any `ZiMultiplex` allocator. Keep pre-binding config
errors as `init` results; return false from the setup hook on device errors after cleaning up partial setup. Test fixtures that currently pass an already
bound `Zpkt::Nif` must instead provide its selection/configuration before
construction so binding creates it for the chosen mx.

Use `ZuUnion<void, ZeException> init(Zpkt::Env *, ZuCSpan interfaceName,
InstanceParams)`. Retain the environment and copy the name into
`Zpkt::CfString`. Repeating the same prepared configuration succeeds.
Conflicting configuration fails before touching a device. During binding use
the owning mx to resolve the configured name through the existing environment.
The default plugin constructor reads backend tuning from the scalar and hash
parameters. Read scheduler configuration from the bound mx because its
scheduler parameters have already moved into the scheduler base.

### Baseline mismatch to resolve during implementation

The checked-in `ZiMultiplex.hh` has the constructor plugin argument but no
post-construction `ZiMultiplex::plugin(ZmRef<ZiMxPlugin>)` setter, whereas many
dependents still call that setter. The implementation must update those callers
in the same change. Do not add the setter back for compatibility. Preserve
`ZiConnection::plugin(void *)`, which is distinct per-connection transport
state and is used by `zutcp`.

## Alternatives considered

* **Keep built-in platform branches in `ZiMultiplex`.** It avoids moving the
  code but retains conditional dispatch and OS-specific state in the common
  type. Rejected by author: the stated acceptance requires isolation in
  `ZiMxEpoll` and `ZiMxIOCP`.
* **Allow plugin registration after construction.** It reduces caller edits
  but makes the selected transport mutable during setup and preserves a
  null/default transition. Rejected by author: dependent compatibility is a
  non-goal and constructor-time selection is required.
* **Create the `Zpkt::Nif` before `ZiMultiplex`.** It matches the old
  `Zutcp::Instance::init` signature but cannot use the current
  `Zpkt::Env::nif(mx, name)` contract, which binds a Nif to an existing mx.
  Rejected by author: perform mx-dependent setup in the plugin's `mx(this)`
  binding call.

## Detailed implementation

### Kernel source-to-destination map

Locate the named functions in [ZiMultiplex.cc](./zi/src/ZiMultiplex.cc)
and declarations in [ZiMultiplex.hh](./zi/src/ZiMultiplex.hh). In mixed
methods the existing plugin dispatch marks the first editable line. Each destination column names members or private
helpers of that plugin. Put definitions in its `.cc` file and declarations
and member storage in its `.hh` file. File-local helpers stay in the `.cc`.
Keep `debugBuf` and `wildcard` in ZiMultiplex core. Declare them as internal
static members accessible to both kernel plugins and define them once in
`ZiMultiplex.cc`. Guard `debugBuf` with `ZiMultiplex_DEBUG` and use
`ZtArray<uint8_t, ZtArrayHeapID<"ZiMultiplex.DebugBuf">>` for its return
type and the array it constructs. Both plugins call the core `wildcard`
for IPv4 and IPv6 wildcard addresses.
Delete `tosValue(unsigned)` when moving the ancillary-data readers. In
`getTOS`, return `ZiTOS(v)` directly at the three Linux and two Windows
call sites, with `v` the raw TOS byte. For control messages carrying an
`int`, retain the existing conversion to `uint8_t` when reading the value.
Each plugin defines its own file-local `static tcpMPS()` helper.
`ZiMxEpoll.cc` queries `TCP_MAXSEG` and `ZiMxIOCP.cc` queries
`SIO_TCP_INFO` and reads `TCP_INFO_v0::Mss`. Both publish the result
through the existing `ZiCxnInfo::mps` field.

| Current implementation in ZiMultiplex.cc | ZiMxEpoll.cc | ZiMxIOCP.cc |
| --- | --- | --- |
| Platform setup and message sizing | Linux TCP_MAXSEG and MTU queries, Linux includes, EPOLLRDHUP fallback, tagged event values and pointer decoding | NTDDI_VERSION before Windows headers, mstcpip, TCP_INFO and MTU queries, Winsock extension declarations, GUIDs, discovery and cleanup |
| Address and ancillary-data helpers | Use the Linux socket family helper and core wildcard helper for endpoint setup. Move the msghdr versions of recvTOS/getTOS/putTOS | Use the Windows socket family helper and core wildcard helper. Move the WSAMSG/WSABUF versions. Keep cxnType validation before common dispatch |
| udp_ fallback | udp override takes POSIX socket setup, multicast, bind/connect, nonblocking configuration and the successful endpoint callback tail | udp override takes the Winsock arm, completion port association and the same successful endpoint callback tail |
| connect_ fallback and connect completion | connect override takes POSIX bind and nonblocking connect; private completedConnect and connect(Connect *) handle readiness | connect override takes Windows bind and ConnectEx submission; private overlappedConnect handles completion. Both backends finish through the existing executedConnect sequence: obtain MPS, invoke factory, register accepted object, call connected |
| Connection telemetry | Socket buffer sizes and SIOCINQ/SIOCOUTQ queue lengths | Socket buffer sizes and FIONREAD, reporting zero for unavailable Tx queue length. Both plugins supply the four per-connection counters from their own connection state. ZiConnection supplies addresses and options |
| listen_ and stopListening_ fallbacks; accept | listen and stopListening own the POSIX listener, epoll registration and private accept readiness path | listen and stopListening own the Winsock listener. Post the initial accepts and move AcceptEx submission and overlappedAccept together |
| connected, recv_ and receive pump | Move interest changes, epollRecv and immediate priming to recv/connection setup. Keep the private bool receive pump used by rx to decide whether to process EPOLLOUT for the same event. Move Linux recvmsg/recv and retry/error arms | Move initial receive posting, outstanding-buffer hold, Winsock submission and overlappedRecv to receive setup and completion. Preserve kernel ownership of the buffer through completion |
| send fallback | send override takes the Linux send path, including retry and partial progress | send override takes the Winsock send path, WSABUF refresh and Winsock-specific diagnostics. Both use the existing context completion and offset rules |
| initSocket | POSIX setsockopt and nonblocking arm | Winsock options and completion-port arm |
| Registry management | Own socket-indexed connections, listeners, pending connects, watchers and their epoll_ctl add/modify/delete operations | Own socket-indexed connections, listeners, watchers and outstanding completion requests. Use IOCP request lifetime in place of the Linux pending-connect hash. Each plugin implements connection enumeration/watch; the mx still adds scheduler queues in allQueues |
| disconnect and close fallbacks | disconnect/close retain Tx-to-Rx handoff; move shutdown(SHUT_RDWR), its retry/error path and socket removal into the plugin | disconnect/close retain the same handoff; move DisconnectEx, overlappedDisconnect, CancelIoEx and pending-receive/disconnect gates into the plugin. Keep the connection alive through the application disconnected callback |
| Constructor and start__ | Store epollMaxFDs, initialize hashes and install worker signal masking at bind time before workers start. Preserve the startup caller’s signal mask change, epoll_create, semaphore eventfd, registration and failure cleanup in start | Initialize native registries on binding. Move WSAStartup, CreateIoCompletionPort and failure cleanup into start. Each plugin signals pluginStarted after its own setup finishes |
| stop_0/1/2 | Drain live connections, close outstanding connect sockets/listeners and release wake/epoll FDs | Drain connections, close listeners, process queued completions, release the port and balance WSAStartup with WSACleanup. Preserve ordering with scheduler shutdown: wake handles stay valid until the last scheduler wake can finish |
| rx, wake and wakeFD helpers | rx takes epoll_wait and tagged-event dispatch; wake takes the eventfd branch and readWake/writeWake | rx takes GetQueuedCompletionStatus and dispatch; wake takes PostQueuedCompletionStatus. The scheduler’s wakeRx requeue stays in ZiMultiplex |

| Current declarations in ZiMultiplex.hh | ZiMxEpoll.hh | ZiMxIOCP.hh |
| --- | --- | --- |
| Backend layout switches, connection helpers and state | Declare the private bool receive pump and epoll interest update. Keep public receive callbacks and contexts in ZiConnection | Move Zi_Overlapped, receive/disconnect completion declarations, pending flags and buffer reference, both overlapped records, WSABUF, WSAMSG, control bytes and receive flags. Initialize the moved flags with this state |
| Listener, Accept, Connect and hash types | Listener/hash, hashed Connect node and connection hash | Listener/hash, heap Accept and Connect requests with embedded overlapped callbacks, accept address buffer and connection hash |
| Backend methods and fields | epollMaxFDs, epollFD, wakeFD, listener/connect/connection registries, accept count, watch state, registration, receive-interest and wake helpers | completionPort, listener/connection registries, accept count, watch state, overlapped accept/connect and native close/drain helpers |

Keep public listen/connect/udp validation and thread handoffs, allocator registration,
scheduler start/stop coordination, and Tx sync/completion in the common classes.
During extraction preserve nested debug, filter, IPv6 and error branches with the
socket operation they guard. The public multicast request representation is
shared application data. The separate ZiEventLoop implementation is outside this map.

### Per-connection I/O counters

Move `m_rxCalls`, `m_rxBytes`, `m_txCalls` and `m_txBytes` out of
`ZiConnection` with their update sites. Each backend initializes four
64-bit counters to zero for each connection. Epoll and IOCP increment the
Rx pair in their receive completion and the Tx pair in their send completion,
at the same point relative to application callbacks as today.

For native TCP and UDP, move the updates currently made through
`ZiConnection::rxCall(n)` and `txCall(n)` to the owning Zutcp connection
state. Preserve their existing conditions and byte counts. TCP sequence-space
accounting in `ZutcpCxn.hh` has separate semantics from these I/O counters.
Rx writes its own pair and Tx writes its own pair. Connection telemetry and
the read accessors used by Ztcp, Ztls and tests must read that connection’s
plugin-owned counters, including any final values visible to callers during
teardown. In particular, Zutcp clears the live attachment in
`Instance::retire` before notifying the application. Give the connection
a retained handle to its plugin-provided accounting record when it is
published. Release that handle with the connection. Live endpoints update
the same record on their respective owners. Reading the counters after
detach then needs neither a live endpoint nor a lookup in a retired registry.
Initialize the handle before watcher and connected callbacks and return zero
for an unpublished connection. Preserve the existing telemetry field layout.

### Files to change

Use constructor injection for all fixture plugins. Construct them unbound
and move any mx-dependent constructor work into the binding override. In
ZiIOBufTest this includes installing the worker-start observer. Replace
post-construction registration tests with binding identity and rollback tests.

For Zutcp fixtures, replace the Context base construction order with
composition. Own the prepared instance before the typed multiplexer member,
initialize that member with the plugin, and give fixture users explicit
access to the instance and mx. Prepare the test Env with its test Nif module
before binding. For Zfix, keep device reset and environment preparation in
the fallible fixture init. Save the mx parameters at fixture construction,
construct the owned mx inside init, and propagate allocation or start failure through
the existing fixture failure result. Destroy the mx before its environment.

| File | Action and reason |
| --- | --- |
| `zi/src/ZiMultiplex.hh` | Modify: narrow the common class and `ZiConnection`, make plugin binding one-time, apply the ownership and callback mapping above, remove OS-specific state/types and null-checked dispatch. |
| `zi/src/ZiMultiplex.cc` | Modify: select and bind the plugin in the constructor; retain shared scheduler, callback, telemetry, allocator and lifecycle logic; move Linux/Windows I/O code to the backend files; keep the plugin reference stable through finalization. |
| `zi/src/ZiMxEpoll.hh` | Create: declare the Linux plugin, its platform-owned state and lifecycle/I/O overrides. |
| `zi/src/ZiMxEpoll.cc` | Create: move epoll, eventfd, Linux socket, event tagging, and wake/teardown code here without changing edge-trigger behavior. |
| `zi/src/ZiMxIOCP.hh` | Create: declare the Windows plugin, completion-port state, overlapped request state and overrides. |
| `zi/src/ZiMxIOCP.cc` | Create: move WSA, IOCP, Windows socket, extension lookup, completion dispatch and cleanup here. |
| `zi/src/ZiMxParams.hh` | Modify: retain epoll tuning as a default-backend parameter and keep platform guards coherent after the backend extraction. |
| `zi/src/ZiMxConfig.hh` | Modify: keep the Linux `epollMaxFDs` configuration field and platform guards aligned with `ZiMxParams`. |
| `zi/src/Makefile.am` | Modify: install the new backend headers and compile exactly the platform-appropriate backend source into `libZi` using the existing `LINUX` and `MINGW` automake conditionals; keep default plugin construction linkable. |
| `zi/README.md` | Modify: document constructor-time selection, one-time binding, default backends, and the removal of the obsolete registration sequence. |
| `docs/IO.md` | Modify: replace the post-construction attach rule with construction, bind, allocator, allocation and start ordering. |
| `zi/test/ZiMxLoopTest.cc` | Modify: verify the Linux default plugin through the existing TCP/UDP loop and restart paths, including wake and teardown. |
| `zi/test/ZiIOBufTest.cc` | Modify: construct test plugins before the mx, migrate allocator and lifecycle cases, and test stable plugin identity and cleanup after a false setup result. Verify built-in kernel buffers, non-kernel pool rejection and deferred backing through the cached kernel flag. |
| `zi/test/ZiRxTest.cc` | Modify: pass its Rx plugin to the constructor and preserve receive callback assertions. |
| `zutcp/src/Zutcp.hh` | Modify: change `Instance::init` inputs to mx-independent configuration and declare the one-time `mx` binding override. |
| `zutcp/src/ZutcpCxn.hh` | Move the native TCP receive and send accounting at the current rxCall and txCall sites to the plugin-owned per-connection counters. |
| `zutcp/src/ZutcpUDP.cc` | Update native UDP counters at the existing receive delivery and send completion sites. |
| `zutcp/src/Zutcp.cc` | Modify: split config validation from mx-dependent Nif creation, pool setup, queue ownership, allocator registration and cleanup after a false setup result; adapt lifecycle to the new plugin contract. |
| `zutcp/test/ZutcpTestInstance.hh` | Modify: make the fixture choose the test Nif/config before constructing mx, then obtain the bound plugin through the constructor; remove helpers that create a plugin for an already constructed mx. |
| `zutcp/test/ZutcpBufferTest.cc` | Modify: pass its test plugin during mx construction and preserve deferred-backing assertions. |
| `zutcp/test/ZutcpChecksumTest.cc` | Modify: migrate its plugin fixture construction order. |
| `zutcp/test/ZutcpRuntimeTest.cc` | Modify: migrate plugin selection and init tests, including duplicate binding, failure cleanup and finalization. |
| `zutcp/test/ZutcpUDPLeaseTest.hh` | Modify: construct the selected plugin before its mx fixture. |
| `zutcp/itest/zutcpapptest.cc` | Modify: select native transport in the mx constructor before application allocator setup. |
| `zutcp/itest/zutcpdpdkfixture.cc` | Modify: make the DPDK fixture prepare its plugin before constructing mx. |
| `zutcp/itest/zutcpdpdktest.cc` | Modify: replace post-construction binding and duplicate-registration assertions with constructor selection and one-time owner tests. |
| `zutcp/itest/zutcpiptest.cc` | Modify: migrate interface/Nif selection and native mx construction. |
| `zutcp/itest/zutcpmxtest.cc` | Modify: update client/server fixture construction while preserving callback, queue, teardown and restart coverage. |
| `zutcp/itest/zutcppairtest.cc` | Modify: construct its `Zutcp::Instance` before each mx and bind by constructor. |
| `zutcp/itest/zutcppooltest.cc` | Modify: test pool setup through one-time binding instead of old `init(mx, nif, params)` ordering. |
| `zutcp/itest/zutcpstacktest.cc` | Modify: migrate stack, reinitialization and fallback scenarios to immutable plugin selection. |
| `zutcp/itest/zutcpudptest.cc` | Modify: migrate native UDP transport construction. |
| `zutcp/util/zutcppair.cc` | Modify: prepare the native plugin before mx construction and move device creation to binding. |
| `zutcp/example/zutcp.cc` | Modify: select the native transport in the mx constructor. |
| `zutcp/example/zutcpd.cc` | Modify: select the native transport in the mx constructor. |
| `zutcp/bench/zutcpbench.cc` | Modify: construct/configure the benchmark plugin before the mx base is created; retain the existing benchmark workload and timing boundaries. |
| `zfix/bench/zfixbench.cc` | Modify: choose kernel or native transport before constructing the benchmark mx. |
| `zfix/interop/load_afxdp.hh` | Modify: change the AF_XDP loader to return a prepared plugin for constructor selection. |
| `zfix/itest/transport_fixture.hh` | Modify: select the transport in the fixture's mx constructor. |
| `zdb/test/ZdbFBTest.cc` | Modify: pass its test transport to the constructor. |
| `zquic/test/ZquicBufferTest.cc` | Modify: pass its buffer test transport to the constructor. |
| `zquic/test/ZquicSockTest.cc` | Modify: pass its socket test transport to the constructor. |
| `ztls/test/ZtlsRxStubTest.cc` | Create the provider unbound and remove its second attach call. |
| `zfix/util/load_native.cc` | Prepare the AF_XDP plugin before constructing the server or client mx in both entry paths. |
| `zutcp/src/ZutcpUDP.hh` | Declare per-endpoint UDP accounting alongside the state updated by the UDP implementation. |
| `zutcp/README.md` | Replace the native TCP setup example with prepare, construct, register, allocate, start. |
| `zpkt/README.md` | Update the TCP integration example to open its Nif during binding. |
| `zutcp/test/ZutcpAPITest.cc` | Migrate HubApp and other fixture instances that currently take an existing mx. |
| `zutcp/test/ZutcpRxAccountingTest.cc` | Bind the prepared fixture and verify native accounting on its existing receive path. |
| `zutcp/test/ZutcpConnectionFixture.hh` | Migrate the Context fixture and its instance references to the new construction order. |
| `zutcp/test/ZutcpConnectionStateTest.cc` | Migrate the Context fixture and its instance references to the new construction order. |
| `zutcp/test/ZutcpDataTest.cc` | Migrate the Context fixture and its instance references to the new construction order. |
| `zutcp/test/ZutcpHandshakeTest.cc` | Migrate the Context fixture and its instance references to the new construction order. |
| `zutcp/test/ZutcpLoopTest.cc` | Migrate the Context fixture and its instance references to the new construction order. |
| `zutcp/test/ZutcpRxAdmissionTest.cc` | Migrate the Context fixture and its instance references to the new construction order. |
| `zutcp/test/ZutcpTimerTest.cc` | Migrate the Context fixture and its instance references to the new construction order. |

### Implementation order and verification

Use [REBUILD.md](./REBUILD.md) as the execution procedure for all 20 phases.
Use the current build configuration and its enabled modules. Batch rebuilds,
reuse existing objects and regenerate changed Automake inputs under that
configuration. Assign independent phases to subagents as their dependencies
clear. All builds share one make jobserver with eight slots in total.
Diagnose and repair failures within the owning phase before freezing its
modules. After each phase, remove its temporary files, test outputs and
crash residue from the worktree and `/tmp`, preserving pre-existing files.
Use the network fixtures and debugging environment specified by the runbook,
including Valgrind when diagnosing memory corruption.

Apply the following refactor checks within the corresponding phases:

| REBUILD phase | Refactor work and evidence |
| --- | --- |
| 1 — Zi and foundations | Finish the core dispatch, both backend extractions, plugin API, allocator changes and Zi fixture migrations before freezing Zi. In `ZiIOBufTest`, have setup return false after resource acquisition. Verify one setup call, zero activations across two start attempts, cleanup and finalization. Exercise builtin allocation, pool failure and allocation retry after successful setup. In `ZiMxLoopTest`, cover default TCP/UDP, wake during stop, final callbacks and restart. Inspect the common source for residual backend branches, obsolete mx setters and `deferredBacking`. |
| 2–5 — consumers and packet providers | Verify Ztcp telemetry, the Ztls provider migration in `ZtlsRxStubTest` and Zquic buffer and socket tests. Run the enabled Zpkt unit and integration suites with their private fixtures. Follow the runbook’s dependencies and module freezes. |
| 6 — Zutcp on Linux | Complete native plugin setup, accounting and fixture migrations. Run unit tests, packet integration tests, Ztcp/Ztls application drivers and independent kernel TCP interoperability. Check counter reads after detach, device cleanup and single-callback stop. Include DPDK when enabled. |
| 7 — Zfix | Verify constructor selection in native loaders and fixtures. Run the Zfix tests and the AF_XDP fixture target where enabled. Build and run the prescribed Linux benchmark comparison for kernel TCP, AF_XDP and enabled DPDK. |
| 8–20 — downstream modules | Complete the remaining enabled phases, including QIR interoperability in Phase 8 and the migrated `ZdbFBTest` in Phase 14. Use the runbook’s dependency graph for parallel execution. |

On a Windows runner already configured for MinGW, Phase 1 also exercises
`ZiMxLoopTest`, `ZiIOBufTest`, and shutdown with outstanding accept and
receive operations. Verify completion or cancellation before releasing the
connection storage. Record the platform and enabled backends with the
results so Linux and Windows coverage are explicit.

*Drafted with EGM*
