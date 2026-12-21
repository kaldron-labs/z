# Initial implementation of `zmq` and `zmq_pgm`

| Author | Status | Date |
| --- | --- | --- |
| hrogers-kaldron | Finalized for implementation | 2026-12-21 |

## Overview

Linux is the target for the initial `zmq` and `zmq_pgm` implementation,
packaging and acceptance tests. Windows support is deferred.

A Z application publishes a feed through a `Zmq::Pub`. Receiving applications
each decide which updates to deliver to their local `Zmq::Sub` objects. The
first backend, `zmq_pgm`, carries the live feed over multicast using OpenPGM.
Each application owns its Hubs. A Hub may publish, subscribe, do both, or
have no active endpoints. It owns its protocol instance and its Pubs and Subs.

## The Problem

A publisher must continue sending as receivers join and leave. Two local
subscribers interested in the same update must each receive it, and closing one
must leave the other active. A receiver joining mid-feed also needs to know
when live delivery starts or breaks so the application can take a snapshot
and catch up. A successful local send alone cannot tell the publisher which
receivers processed the update.

OpenPGM brings its own sockets, allocations and pending transport work into
that lifecycle. When a Hub closes during a send or receive, the application
needs a definite point at which it can release the Hub without queued work
accessing it.

## Goals

- **Build from a clean checkout.** Add OpenPGM as a pinned external subrepo.
  Have the Z build invoke OpenPGM's own build system and link the resulting
  library into the dependency chain of `zmq_pgm`. An application using the
  common `zmq` API can select the built module by configuration.
- **Initialize a Hub using the Zdb pattern.** Accept `HubCf`, the application's
  `ZiMultiplex`, a `HubHandler`, and an optional `Protocol`. Exercise module
  loading through the `ZmqProtocol` factory and selection by `ZMQ_MODULE`.
- **Verify independent delivery over multicast.** Publish while no receiver is
  present, then deliver a later matching update to two active Subs with the
  same filter. Close one and verify the other receives the next update.
- **Preserve the application buffer contract.** All published and delivered
  messages use `ZiIOBuf` allocated from the supplied multiplexer with the
  backend's allocator types. The initial backend may copy payloads on send and
  receive. OpenPGM may allocate internal storage and call OS sockets directly.
- **Enable application-managed recovery.** Expose subscription activation
  and interruption, and preserve the application's feed sequence through
  delivery. A recovering subscriber can retain live updates while it obtains
  a snapshot and apply the updates after the snapshot boundary.
- **Demonstrate orderly shutdown under load.** Each OpenPGM protocol instance
  runs on its own configured Rx and Tx workers. Drain publishers while the
  transport can still progress. Quiesce socket and timer work, drain Rx and
  then Tx, and release the protocol only after pending callbacks retire.

## Non-Goals

Kafka, AMQP and Aeron implementations belong to later phases. Snapshot
contents, storage, transfer and cutover policy belong to the dependent
application. End-to-end zero-copy delivery and receiver processing
acknowledgments are outside this initial implementation.

The [shared messaging model](../002_data_model/index.md) records the
underlying API and ownership decisions.

## Technical Plan

### Components and build

Register `mq` and `mq_pgm` in `cmake/ZComponents.cmake`. The shared
`zmq/src` library depends on `zi` and installs the Hub, Pub, Sub and
Protocol interfaces. Only the loadable backend in `zmq_pgm/src` includes
OpenPGM headers and links its library. Selecting the common library alone
must work without the OpenPGM checkout or its build tools.

Add `steve-o/openpgm` at `zmq_pgm/ext/openpgm` in `.gitmodules` and pin
a tested commit in the parent repository. [OpenPGM upstream](https://github.com/steve-o/openpgm).
When the backend is selected, its CMake
target checks for the checkout, stages the source under the build tree,
and invokes OpenPGM's Autotools build. Generate the
configure script as required by the pin, configure with the target
toolchain, then run Make and stage the installation. Declare the installed
headers and library as build dependencies so a clean parallel build
cannot compile the adapter too early or pick up a host library. Verify
the installed backend loads outside the build tree, including its runtime
dependencies. [Z external build precedent](../../../zdb_pq/ext/CMakeLists.txt)
and [OpenPGM release build example](https://lists.buildroot.org/pipermail/buildroot/2020-September/279342.html).

### Hub and protocol boundary

`Hub::init(HubCf, ZiMultiplex *, HubHandler, ZmRef<Protocol> = {})`
accepts the application's workload multiplexer. Use the supplied protocol
or load the configured module with `ZiModule` and resolve
`ZmqProtocolFnSym` (`"ZmqProtocol"`). An application or test selecting
the module through the environment reads its path from `ZMQ_MODULE`.
Follow Zdb's factory lifetime rules. Report a missing module, a missing
symbol, or backend initialization failure before exposing a usable Hub.
[Z component loading rules](../../../docs/framework.md#dynamic-modules).

The Hub owns each Pub and Sub and one Protocol. Each back-pointer to an
owner is raw. During setup the PGM backend resolves its two configured
worker names on the supplied multiplexer and obtains its concrete message
allocators while registration is open. Fail initialization if the workers
coincide, are unavailable or use Zi's reserved I/O threads. The Hub
retains the allocator handles and exposes allocation for publication.
Multiple Hubs can coexist. Pair OpenPGM library initialization and
shutdown so closing one instance cannot invalidate another's sockets.

```text
Publishing Hub                              Receiving Hub
Pub → Tx worker → OpenPGM → multicast group → OpenPGM → Rx worker
                                                          │
                                               match feed and topic
                                                   ├─ Sub A
                                                   └─ Sub B
```

### Tx queue and publication boundary

`Hub::send(feed, topic)` returns a `ZiVTxStream` for that feed and topic.
Build each publication in a small `Zi::IOQueue`, the intrusive list used
by `ZiTx`. Each `ZiIOBuf` is already a list node. The send callback
appends each nonempty buffer with `pushNode(ZuMv(buf))` and tracks the
payload byte count. The stream owns its unfinished batch. A second open
stream has a separate batch, so their fragments cannot interleave.
[Zi buffer and queue](../../../zi/src/ZiIOBuf.hh) and
[Ztls staged packet output](../../../ztls/src/ZtlsBuf.hh).

Rollover stages a buffer. On `Flush`, append the last buffer and submit
the batch as one publication. At that point the total message length and
each buffer's offset are known. Hand off the batch to the configured Tx
worker in one operation. The next write starts a new batch. An empty
flush publishes nothing. Where two buffer lists need
joining, `pending.push(ZuMv(batch))` splices the nodes in order. Preserve
the end of each publication and its completion when joining lists. An
abandoned or failed stream releases its unfinished batch without sending a
prefix. [Zi stream callbacks](../../../zi/src/ZiTxStream.hh) and
[list splice](../../../zm/src/ZmList.hh).

On the Tx worker, check capacity for the whole batch before admitting it.
Start sending when an idle queue gains its first publication. Leave the
active publication at the head across OpenPGM would-block and rate-limit
returns. Resume on readiness or timer expiry. On acceptance, retire its
buffers with `shift()`, complete the publication once and advance to the
next. On terminal failure, settle outstanding publications before releasing
their buffers. Zquic demonstrates queue admission on the send owner and
Ztcp demonstrates explicit failure callbacks for queued output. Reuse
their queue discipline with OpenPGM's socket API. Flushing a publication
keeps the publisher available for its next message.
[ZiTx queue progression](../../../zi/src/ZiTx.hh),
[Zquic datagram admission](../../../zquic/src/Zquic_.hh), and
[Ztcp failure drain](../../../ztcp/src/Ztcp.hh).

A successful local send reports OpenPGM acceptance. It makes no claim
about delivery to any subscriber.

### Reception and repair

Rx copies each complete received message into multiplexer-allocated
`ZiIOBuf` storage before returning OpenPGM's borrowed storage. Dispatch to every
active matching local Sub, including two with identical filters. Define
buffer retention so a callback can keep an update for snapshot catch-up.
Closing one Sub retires only that recipient. On an unrecoverable gap,
notify the affected subscribers of the interruption. Preserve the source
identity when available so independent senders on a group stay distinct.
The dependent owns feed sequence numbers, snapshot contents and cutover.

Use the configured workers to drive nonblocking OpenPGM calls. Integrate
the library's readiness descriptors with Zi's external socket event loop
and schedule a wake-up for the interval OpenPGM reports when a timer is
pending or transmission is rate-limited. Keep sender control and repair
processing active even with zero local Subs or no new publications. This
matters during drain, when a sender may still have work despite an empty
application queue. Pass buffer handles and small status values across
workers. Each worker changes only the state it owns.
[Zi event loop](../../../zi/src/ZiEventLoop.hh) and
[OpenPGM readiness and timer integration example](https://github.com/zeromq/libzmq/blob/master/src/pgm_socket.cpp).

### Close and failure handling

1. Closing a Pub stops new submissions to that Pub. Closing a Hub stops
   new admissions and starts all publisher drains. Leave transport
   progress enabled. Apply the configured Hub-wide timeout interval per
   draining Pub, measured from its close, with a default of 10 seconds.
2. Tx completes pending sends as they resolve. At expiry, classify a
   provably unsent attempt as `NotSent` and an ambiguous attempt as
   `Unknown`. Serialize timeout and completion on the same owner so the
   caller sees one outcome. Publisher drain covers accepted application
   work and ends without waiting for every multicast receiver.
3. Once publishers finish, disarm new ingress, readiness callbacks and
   timers. Drain Rx and then Tx through asynchronous continuations.
   Remove watches before closing their sockets and release the protocol
   after both workers have retired queued references. Use the same cleanup
   for partially started instances, including failure after the first
   worker has installed a watch. The supplied multiplexer outlives this
   sequence and any retained message buffers. [I/O teardown rules](../../../docs/io.md#teardown).

### Verification

Use a test Protocol to force delayed completion, timeout, and close races.
Use the real module in a multicast integration test with separate sending
and receiving Hubs. Cover duplicate filters, publication before a receiver
joins, a retained message surviving Sub close, and
closing one Hub while another keeps working. Exercise recoverable loss
and an interruption beyond the repair window as distinct cases.

Test rollover followed by `Flush` and verify that the receiver gets one
complete message. Write and flush again on the same stream and verify a
second message. Repeat the flush with no new data and verify the count
stays at two. Cover two overlapping streams, a blocked head with another
publication behind it, and abandonment before flush. For a fragmented message, the
[design notes](notes.md) call for fragment metadata in reserved headroom.
At `Flush` the adapter knows the payload lengths and offsets. The pinned
OpenPGM vector-send API accepts only payload ranges and generates the
wire options in its own packet storage. Keep any Zi-side preparation in
headroom outside those ranges. See step 4 below.

On ingress the application supplies framing and routing. After framing,
`RouteFn` assigns the message's `Feed` and `Topic`, and `DataFn` receives
it for each matching Sub. The application owns its sequence representation.

## Alternatives Considered

### Competing consumers for matching subscriptions

With competing consumers, the receiving Hub would give each update to one
matching `Sub`. This distributes work, but if A and B both subscribe to
`prices.*`, only one would see a given `prices.IBM` update.

**Rejected by author** because A and B are independent recipients and each
must receive that update. An application that wants IBM and AAPL processed
by different workers can dispatch by key after its subscription receives
the update. [Subscription delivery contract](../000_amqp_protocol/index.md#decided-class-model).

## Detailed Implementation

Paths below are relative to the repository root. Each step identifies
its files, behavior, and acceptance check. Build and run the affected
suites at each handoff using the existing Linux Z configuration.

1. **Build the pinned dependency independently of the common library.**
   - Modify `.gitmodules` and add the gitlink `zmq_pgm/ext/openpgm` for
     upstream release `release-5-3-128`, commit
     `cd3456a5c437bb542d9af2a37778ec7941dc05a5`. The gitlink fixes the
     source used by CI, developers and source packages. A missing submodule
     should produce the exact submodule initialization command when
     `mq_pgm` is selected.
   - Add `zmq_pgm/ext/CMakeLists.txt` and `zmq_pgm/ext/build-openpgm.cmake`
     to stage the gitlink contents in the binary tree, run upstream's build,
     and expose its installed headers and library as a private build target.
     Track the pin, wrapper and toolchain as inputs. Use separate stage
     directories per target and configuration. Declare the build byproducts
     before compiling the adapter. Package the runtime library next to the
     module with its SONAME links and upstream notices.
   - On Linux copy `openpgm/pgm` from the subrepo into the stage. Give the
     release's `openpgm-5.2.pc.in` template the additional filename
     `openpgm-5.3.pc.in` there. Run `autoreconf -fi`, configure with the
     selected C compiler, flags, private prefix, `--enable-shared` and
     `--disable-static`, then invoke GNU Make and its install target.
     Read flags from that staging prefix. This exact release built and
     installed with Clang in the drafting probe, producing
     `libpgm-5.3.so.0` and headers under `include/pgm-5.3`.
   - In `cmake/ZComponents.cmake`, add `mq` with public dependency `i`,
     and `mq_pgm` with dependency `mq`. List both in `Z_LINUX_COMPONENTS`
     for this phase. Add the module build entry
     points `zmq/Makefile` and `zmq_pgm/Makefile` using the existing
     top-level Make forwarding convention. Update `docs/dependencies.md`
     with the pin, prerequisites and submodule setup.
   - **Handoff.** Configure and build `mq` alone with the submodule absent.
     Build the selected backend dependency twice from an initialized checkout.
     The second build should reuse its artifacts, including when offline.
     [Pinned upstream build tree](https://github.com/steve-o/openpgm/tree/cd3456a5c437bb542d9af2a37778ec7941dc05a5/openpgm/pgm).

2. **Load a backend and start an idle Hub.**
   - Add `zmq/src/CMakeLists.txt`, `ZmqLib.hh` and `ZmqLib.cc` under
     `zmq/src/` to build and export the common library. Add
     `zmq/src/Zmq.hh` and `zmq/src/Zmq.cc` for `HubCf`, `HubHandler`,
     Hub ownership and initialization. Add `zmq/src/ZmqProtocol.hh` for
     the installed `ZmPolymorph` protocol interface, factory type and
     `ZmqProtocolFnSym`. Keep OpenPGM types inside the backend.
     Retain a supplied protocol or resolve and call the configured factory,
     check its result and initialize it with the borrowed multiplexer.
     Use the Zdb-style application configuration path for `ZMQ_MODULE`.
   - Add `zmq_pgm/src/CMakeLists.txt`, `ZmqPGM.hh` and `ZmqPGM.cc` under
     `zmq_pgm/src/` for the concrete protocol, its configuration and the
     exported C factory `ZmqProtocol`. Specify Rx and Tx worker names,
     network interface, multicast group, PGM destination port and native
     PGM or UDP encapsulation settings. Keep feed-to-network mappings here.
     Resolve both worker names, reject conflicting assignments, and acquire
     message allocator handles on the stopped workload multiplexer before
     any allocation. For the copying backend use multiplexer App storage
     for buffers exchanged with the application. OpenPGM owns its socket
     buffers. Serialize process-level OpenPGM initialization and shutdown
     across Hubs and balance every successful acquisition on all exit paths.
   - Add `zmq/test/CMakeLists.txt`, `zmq/test/Makefile` and
     `zmq/test/ZmqHubTest.cc` for a deterministic injected test Protocol.
     Add `zmq_pgm/test/CMakeLists.txt`, `zmq_pgm/test/Makefile` and
     `zmq_pgm/test/ZmqPGMTest.cc` for backend configuration and lifecycle
     cases. **Handoff.** Open and close an idle Hub. Test missing module,
     missing symbol, invalid worker, allocator registration failure and
     partial start. Start two Hubs on separate worker pairs, close one and
     continue to operate the other. Exercise the real factory via its path.

3. **Route a frame to every matching subscription.**
   - In `zmq/src/Zmq.hh`, define the distinct `FeedID` and `TopicID`,
     Hub feed registry, per-feed topic registry, app owner pointers, and
     Hub-owned Pub and Sub handles from the [design notes](notes.md). A
     feed owns its topics. Keep node identities stable while callbacks can
     reference them. Implement add/find, activation, interruption and
     removal in `zmq/src/Zmq.cc`. Use the protocol registration hooks
     for any backend resource association. Subscriptions independently
     select a concrete topic or matching filter within their feed.
   - Add `zmq/src/ZmqRx.hh` for the `RxQueue` (`ZmPQueue` with overlap
     and overwrite disabled), its `RxMsg` node, retained buffer and
     feed/topic pointers, and the `RxFn`, `FrameFn`, `RouteFn` and
     `DataFn` contracts. Preserve the app's ability to allocate a derived
     node. Use `ZiRxStream` for framing. Respect its span-consumption
     contract, including incomplete input. Route once per complete frame,
     then call the data handler once per matching live Sub. A retained
     message must own its exact payload range, including when framing
     spans input buffers. A callback's temporary span cannot serve as
     that backing. Keep framing state separate per sender session and
     retire partial frames on a gap.
   - Extend `ZmqHubTest.cc` with a test feed named `prices`, IBM and AAPL
     updates, two identical subscriptions, and one IBM-only subscription.
     **Handoff.** Verify exact callback recipients, close a Sub from a
     callback and retain a message beyond that Sub's close. Verify a
     second feed with the same local topic ID routes independently.

4. **Turn each nonempty Flush into one OpenPGM message.**
   - Add `zmq/src/ZmqTx.hh` and wire it into `Zmq.hh` and `Zmq.cc`.
     `Hub::send(feed, topic)` returns a `ZiVTxStream`. Its private batch
     owns a `Zi::IOQueue`, byte count and destination. Move each buffer
     into the intrusive list. Rollover stages data. Nonempty `Flush`
     seals the batch, admits it as a unit to the bounded Tx queue and
     resets the stream for the next publication. Reserve admission before
     posting across workers so pending handoffs count toward the bound.
     An empty flush has no effect. Distinguish immediate admission failure
     from the later terminal send outcome.
   - Extend `zi/src/ZiTxStream.hh` with an opt-in whole-publication
     flush policy for the Zmq stream. An existing Zi stream can flush a
     valid prefix after an oversized printable and still return failure.
     Suppress that prefix for the whole-publication policy and discard
     its staged buffers. Preserve the default behavior and cover both
     policies in `zi/test/ZiTxStreamTest.cc`. Exercise move, discard
     and failure after rollover so none can submit an unfinished message.
   - Add `zmq_pgm/src/ZmqPGMTx.cc` to submit one ordered vector of payload
     ranges via `pgm_sendv` with `is_one_apdu=true`. APDU means one
     application message. At flush, walk the batch once to determine its
     total length and offsets. Keep reserved headroom outside each
     payload range. The library uses its transmit window to assign the
     first packet sequence and writes the fragment offset and total length
     in its own wire headers. Zi buffer boundaries can differ from wire
     packet boundaries. Enforce the socket's `PGM_PDU` limit. If a valid
     batch has more buffer ranges than `PGM_MAX_FRAGMENTS`, coalesce its
     payload into multiplexer-backed storage before submission. Hold
     the same payload and vector until acceptance or terminal failure.
     Retry only the current send for that socket after would-block or
     rate limiting, including when OpenPGM has progressed mid-message.
     [Pinned send implementation](https://github.com/steve-o/openpgm/blob/cd3456a5c437bb542d9af2a37778ec7941dc05a5/openpgm/pgm/source.c#L1847-L2203).
   - Extend both module unit tests. **Handoff.** Test one buffer, rollover,
     a second flush on the same stream, empty flush, over-limit input,
     queue full and overlapping streams. Force retry partway through a
     publication and confirm that a later publication cannot pass it on
     the same socket. Check buffer retirement and one callback per
     accepted publication.

5. **Drive multicast reception and sender repair on the configured workers.**
   - Add `zmq_pgm/src/ZmqPGMRx.cc` for OpenPGM receive and control
     processing. Use `ZmqPGM.cc` for socket creation, bind, group join,
     connect, and readiness registration. Make all calls nonblocking.
     Install a `ZiEvent::Loop` on the configured owner for external
     descriptors. Include the sender's control and repair descriptors
     even when a Hub has no Sub. On `WOULD_BLOCK` await readiness. On
     `TIMER_PENDING` or `RATE_LIMITED` use the corresponding OpenPGM
     remaining interval. Wake queued operations on their owning worker.
   - For normal `pgm_recvmsgv` results, walk all fragments of each
     returned APDU, copy their payload before the next receive, and pass
     data to the frame and route callbacks from step 3. On `RESET`
     extract the affected sender identity using the error-queue result,
     release that result per OpenPGM's contract, and notify affected
     Subs before resuming delivery. Exercise an independent sender on
     the same group so one loss cannot invalidate another feed's state.
     [Pinned receive implementation](https://github.com/steve-o/openpgm/blob/cd3456a5c437bb542d9af2a37778ec7941dc05a5/openpgm/pgm/recv.c#L646-L706).
   - Add `zmq_pgm/itest/CMakeLists.txt`, `zmq_pgm/itest/Makefile`
     and `zmq_pgm/itest/zmqpgmitest.cc` for separate live Hubs loaded
     through `ZMQ_MODULE`. Add `zmq_pgm/itest/openpgmpeer.c` as a small
     standalone peer linked only to staged OpenPGM. **Handoff.** Run in
     both directions using UDP-encapsulated multicast on a selected
     interface. Compare exact payload bytes for single-packet and
     fragmented messages. Publish before join, wait for explicit receiver
     readiness and verify delivery to both matching Subs. With controlled
     loss verify repair within the transmit window and interruption beyond
     it. Exercise late join by buffering live data, applying an app-defined
     snapshot and consuming updates after its sequence boundary.

6. **Close under load and verify the installed result.**
   - Complete close paths in `Zmq.cc`, `ZmqPGM.cc`, `ZmqPGMRx.cc` and
     `ZmqPGMTx.cc`. Close admission, start publisher drains together and
     preserve control traffic until drains finish. Arm each Pub's deadline
     from its close using the Hub interval (default 10 seconds). Serialize
     acceptance, timeout and cancellation on Tx. Classify an unsubmitted
     batch as `NotSent`, and a send that may have put fragments on the
     wire as `Unknown`. A timed-out partially sent APDU can leave retry
     state on its sender socket. Retire that socket before submitting
     another APDU on it and report interruption to affected publications.
   - After the last publisher drain, prevent new callbacks and timer
     rearming. Remove readiness watches, drain Rx, then Tx, and close
     sockets after their users retire. Release the Hub's Protocol last.
     Count posted cross-worker work during teardown. A retained message's
     payload stays valid on its workload multiplexer. Specify that registry
     pointers may be dereferenced only while their Hub is alive. Test double
     close, timer races, forced expiry, partial initialization and shutdown
     with an otherwise idle event loop in the suites above.
   - Add `zmq/README.md` for app initialization, routing callbacks, ownership,
     flush and completion semantics. Add `zmq_pgm/README.md` for the
     submodule build, module path, worker assignment and multicast setup.
     Add `zmq_pgm/itest/README.md` for interface selection, fixture
     ports, UDP encapsulation, native PGM permissions and loss injection.
     Update `docs/testing.md` to register the fixture and its port
     allocation. Include configuration and test commands in these files.
   - **Final handoff.** Build the `zmq-unit-tests`, `zmq_pgm-unit-tests`
     and `zmq_pgm-integration-tests` targets and run the matching CTest
     labels with `--no-tests=error --output-on-failure`. Run the existing
     Zi stream suite and rebuild dependents once at the end. Stage an
     installation, compile a consumer against the installed `mq` headers
     and run it against the installed module in a clean library search
     environment. Verify repeatable teardown and allocations at the final
     leak check. Review the changed declarations, buffer lifetimes,
     worker handoffs and test fixtures against the Z module rules and
     run `scripts/zverify` on the touched paths.
