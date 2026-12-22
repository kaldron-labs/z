# Integrating OpenPGM into Zmq

- **Author** — hrogers-kaldron
- **Status** — Approved
- **Date** — 2026-12-21

## Overview

Port OpenPGM into `zmq_pgm` so the [Zmq Hub](../../../zmq/README.md),
the PGM transport and the network backend can share packet storage and
use one I/O path. Z's goal is to pass payloads by reference wherever
possible, minimize dynamic allocation and give operators the telemetry
and controls to tune the allocations that remain. The workload's
[`ZiMultiplex`](../../../zi/README.md) must control network I/O, including
the choice of a supported user-mode network backend.

Stage 1 completes the existing backend's feature set by making fragmentation
optional. That gives the migration a working reference for both packet
formats. Stage 2 brings the code into the Z build. Stages 3–9 progressively
replace the mechanisms that keep packet memory and I/O under OpenPGM's
control. Canonical OpenPGM remains an independent interoperability peer.

## The Problem

The current [backend](../../../zmq_pgm/src/ZmqPGM.cc) uses Zi to watch
file descriptors owned by an external library. When a descriptor is ready,
OpenPGM still performs the socket operation and manages the packets. The
Hub can schedule that work, but it cannot select the storage or the
network path used inside the library.

- **Transmit.** The [sender](../../../zmq_pgm/src/ZmqPGMTx.cc) passes
  views of Hub buffers to `pgm_sendv`. OpenPGM allocates packet storage
  and copies payload bytes into it while computing checksums. A publication
  exceeding the vector count limit can incur an earlier copy when the
  adapter combines buffers. OpenPGM retains its own packets for repair.
- **Receive.** The [receiver](../../../zmq_pgm/src/ZmqPGMRx.cc) obtains
  OpenPGM buffers and copies their payloads into a newly allocated Hub
  buffer. Even a complete message arriving in one packet crosses this
  boundary before a subscriber can retain it.
- **Allocation.** Z can account for the Hub buffers. The library's packet
  stores, peer records and window allocations are outside Z's named heaps
  and pools. Operators cannot use Z's allocation telemetry to attribute
  that memory or tune its reuse as traffic and loss rates change.
- **I/O.** A workload can attach a user-mode TCP/UDP backend to Zi.
  OpenPGM's own socket calls bypass that choice. For UDP-encapsulated PGM,
  the relevant capability is multicast UDP, including the unicast traffic
  used for repair. Native PGM uses raw IP and has separate I/O requirements.

Compiling the same library under Z would leave all four costs in place.
The port must change who owns the buffers from allocation through final
release, and who sends and receives packets. A subscriber can hold a frame
after Hub close, and a sender may need a packet for repair after local
send completion. Reusing storage too early corrupts either path. Copying
every payload to avoid those lifetime issues defeats the purpose of the
port.

## Goals

The finished backend must meet three criteria in addition to passing the
wire tests.

- **Payload copies.** Carry references to the original storage through
  delivery, retry and repair wherever the buffer layout and lifetime allow.
  Identify the specific constraint behind every remaining copy. Retaining
  a message or retrying a send should not itself require a payload copy.
- **Memory.** Eliminate unnecessary dynamic allocation. For unavoidable
  allocations, identify the heap or pool, the available telemetry and
  tuning settings, the owner and the event that releases storage. Check
  peak usage and live state after drain under the same traffic and loss.
- **Network I/O.** Route transport work through the workload multiplexer.
  Verify which provider handles actual packets, including repair traffic.
  A socket readiness callback alone does not establish that Zi performed
  the I/O.

Follow the nine stages in [goal.md](goal.md) in order. Each stage ends
with a working backend and its own verification. A later stage cannot
supply the first evidence that an earlier stage worked.

### Verification at every stage

Before stage 1, run the existing Hub and PGM tests and the
[Linux multicast fixture](../../../zmq_pgm/itest/README.md) in the current
build. Record the revision, build directory, selected network, peer
revision and patches, commands and results in the phase index. Resolve
baseline failures before relying on the fixture for comparisons.
Trace one short message, a fragmented message and a repaired message
in both directions. Record where payload bytes are copied, where storage
is acquired and retired, and which component performs each socket call.
Mark allocations invisible to Z as unmeasured. Repeat the comparison
when a stage changes those paths.

At each numbered handoff, repeat these checks in addition to that stage's
specific checks below.

1. Audit the stage's diff against the [C++](../../../docs/cpp.md),
   [naming](../../../docs/style.md#naming), [framework](../../../docs/framework.md)
   and [I/O](../../../docs/io.md) rules. Run `scripts/zverify` on the affected
   files. Identify imported code still awaiting conversion by stage.
   Fix new findings before proceeding.
2. Incrementally rebuild the affected libraries, module and tests in the
   selected build. Run the Hub and PGM unit suites, then run the multicast
   fixture in both directions. Use the existing peer in stage 1 and the
   independent canonical build from stage 2 onward. Keep the previous
   stage's passing cases in the suite.
3. Compare received bytes, message boundaries, observed packet options,
   completion counts and loss recovery with the expected results for
   each mode. Check partial startup and shutdown separately. A successful
   echo alone cannot show whether PGM fragmented a message.
4. Append the revision or diff identifier, exact commands, results and any
   repairs to the [phase index](index.md). A failure, missing peer, skipped
   case or empty test selection leaves that stage open. Fix the issue and
   rerun the affected checks before starting the next stage. Defer the full
   dependent rebuild and final memory check to stage 9.

### 1. Let publishers control PGM fragmentation

| Owner | Declaration from the goal | Contract |
| --- | --- | --- |
| `Zmq::HubCf` | `const ZfCf::AnyNode *protocolCf = nullptr` | Pass the configuration node through to the backend at initialization, following [Zdb's store configuration](../../../zdb/src/Zdb.hh). |
| PGM configuration | `bool fragment = true` | Only the backend interprets this setting. Omission enables fragmentation. |
| [`Zmq::Protocol`](../../../zmq/src/ZmqProtocol.hh) | `virtual unsigned mps() { return 0; }` | Report the maximum payload size of one Tx stream buffer. Zero disables this check. |

The PGM backend interprets `network`, `port`, `udp`, `window`, `rate` and
`fragment`. Preserve the required network and destination port and the
current defaults of native PGM, a 1,024-packet window and no configured
rate cap. The existing `limit()` still bounds the complete publication.
For PGM, distinguish three different socket values.

| OpenPGM value | What it measures | Use |
| --- | --- | --- |
| `PGM_PDU` | Largest application message | Existing total size check |
| `PGM_MSSS` | Payload fitting a packet without the fragment option | Per-buffer MPS when fragmentation is disabled |
| `PGM_MSS` | Payload left in a packet carrying fragment metadata | Fragment construction when required |

With `fragment=true`, report zero from `mps()`. Allow the existing
stream to roll over and send one application message using `OPT_FRAGMENT`
when needed. A short message can still travel in one packet.

With `fragment=false`, a nonempty publication is **one packet**. Its
Tx buffer holds that packet's payload and reserves space for its headers.
MPS counts payload bytes only. Exactly MPS bytes fit. The write that would
exceed MPS fails the stream immediately, before rollover can allocate a
second buffer. Discard the entire unsent prefix. Later writes cannot clear
the failure and `flush()` returns false. Nothing enters the Tx queue, no
packet is emitted and no completion runs. A new stream remains usable.

The [Zi stream](../../../zi/src/ZiTxStream.hh) normally rolls over on
append or reservation when space runs out. Setting its capacity alone
would still permit a second buffer. In this mode the Hub must also reject
any attempt to stage a buffer before explicit flush. Cover detached buffer
adoption, which can hand off a preceding buffer even before it fills.
Leave ordinary rollover unchanged for protocols reporting zero.

**Stage 1 passes when** the injected protocol and peer checks below pass.
Apply the total publication limit independently in both modes.

| Case | Required observation |
| --- | --- |
| Setting omitted or true, payload spans buffers | Rollover succeeds within the total limit. The peer receives one complete message. |
| False, MPS minus one or exactly MPS | The stream succeeds and the packet carries no `OPT_FRAGMENT`. |
| False, MPS plus one in a single write | `failed()` is true before flush. No prefix reaches Tx. |
| False, several writes reach MPS, then one more byte | The last write fails immediately. There is no second buffer and no multi-buffer flush. |
| False, an oversized reservation or detached buffer | Failure is sticky. No path can bypass the single-buffer rule. |
| False, two successful flushes on the same stream | Each flush starts a separate publication with its own full payload allowance. |

### 2. Build the transport as C++ and establish an independent peer

Start from OpenPGM 5.3.128 at the [existing pin](../../../zmq_pgm/interop/openpgm.cmake).
Copy the transport sources and required headers into `zmq_pgm/src`. Preserve
copyrights, `COPYING`, `LICENSE`, upstream provenance and the record of
local changes through subsequent moves. Carry the
[existing fixes](../../../zmq_pgm/ext/openpgm.patch) into the production
copy. Limit source edits here to those needed for the Z C++ build.
Keep the algorithms, data structures and call boundaries recognizable
so failures can be compared with stage 1.

Remove the production dependency on the external C build. Make the
canonical peer a dependency of interoperability work in the build selected
by `zconfig`. Move `openpgmpeer.c` out of `zmq_pgm/itest` into
`zmq_pgm/interop`. Keep the TAP driver, assertions and fixture instructions
in `zmq_pgm/itest`. Peer and backend must never share the ported protocol
objects. The current peer and module both link the staged library, so
simply retaining the current link lines would invalidate this comparison.

**Stage 2 passes when** the compilation commands show the same C++ compiler
and build options for the copied files and the backend. Verify the
production dependency graph, installed files and dynamic dependencies
exclude the external build, headers and shared library while retaining
the notices. Verify the peer independently links canonical OpenPGM.
Repeat stage 1's wire checks, including short vectors with odd lengths,
unaligned checksum copies, fragment retries and local unicast repair.

### 3. Express the imported C operations in C++

Apply these patterns throughout the imported code. Convert the declaration,
definition and all callers of an operation together.

| C pattern | C++ form | What changes |
| --- | --- | --- |
| `typedef struct X { ... } Y;` | `struct Y { ... };` | Remove the separate tag and alias. Update forward declarations and references to `struct X`. |
| `R Y_foo(Y *, ...)` | `struct Y { R foo(...); };` | Move the operation onto its owning type and remove the explicit receiver argument. |
| `R Y_foo(const Y *, ...)` | `struct Y { R foo(...) const; };` | Preserve read-only access on the member. Review other queries for missing `const`. |
| `Y_foo(y, arg)` | `y->foo(arg)` | Call the member directly and delete the old free function. |

For example, the imported receive window's `pgm_rxw_length` reads the
window, so it becomes a `uint32_t length() const` member. In contrast,
`pgm_rxw_add` changes the window and becomes a mutable operation. Apply
the same distinction to the transmit window, peer state, socket setup,
packet processing and cleanup. Keep packet layout and ownership stable
during this pass. Leave the systematic naming changes to stage 4.

**Stage 3 passes when** converted callers use the members directly,
initialization failures release all acquired resources, and packet
lengths, offsets, checksums and sequence progression match stage 2 for
the same inputs. Compare fields independently of varying sender IDs.

### 4. Apply Z names throughout the port

Apply the goal's casing pattern, `struct foo_bar { void baz(); }` →
`struct FooBar { void baz(); }`. Preserve the already conforming member
name. For the window example, remove the C prefix and type suffix from
`pgm_rxw_t` when placing the type in its PGM namespace. Apply the same
rule to macro names using the mixed-case module prefix required by
[Z naming](../../../docs/style.md#casing-and-member-prefixes).

Rename production files with the `ZmqPGM` prefix, scope related types
in namespaces and update types, functions, members, macros, guards,
includes and build inputs together. Preserve names mandated by the wire
protocol and the exported `ZmqProtocol` factory. Keep the independent
peer in its upstream naming scheme.

**Stage 4 passes when** a case-insensitive filename check finds no
collisions, the build has no references to superseded paths, the
module loads by its factory symbol and the stage 3 packet checks pass
unchanged. Check the source list for accidentally compiled old copies.

### How to adopt a Z layer in stages 5–8

The [adoption map](adoption.md) supplies the concrete replacements.
The [source survey](source-survey.md) records the baseline across the
imported files and all six Z layers. Reconcile that survey with each
stage's actual diff. Apply every matching replacement and delete its
displaced code. Review conditional implementations and newly exposed
call sites as the port changes.

1. **Survey Z.** Start with the layer's build manifest, then read its
   headers, implementations and tests. Identify the operations each
   facility supplies, including individual capabilities inside larger
   classes and headers. Use the [API comparison](../../../docs/z_stl_boost_folly_bde_rust.md)
   as a cross-check. A list of header names alone is insufficient.
2. **Survey the port.** Inspect all production source and header files
   remaining after the previous stage. Include inline functions, macros,
   embedded algorithms, platform branches and repeated work inside the
   adapter. Find matches by behavior even when names differ. Leave the
   external interoperability peer independent.
3. **Match and replace.** For each overlap, check the actual API against
   the required semantics, storage lifetime, allocation costs and thread
   ownership. Replace the matching work at every call site. If only part
   of a routine is generic, replace that part and retain the PGM-specific
   behavior. Delete obsolete helpers, storage, includes and build inputs.
   Apply the change to a complete working path before moving to the next
   group of replacements.
4. **Verify coverage in both directions.** Record the surveyed facilities,
   corresponding port locations, replacements, deletions and checks in the
   phase archive. Mark Z facilities with no applicable use. For remaining
   OpenPGM work, identify the behavior the layer cannot supply. Revisit
   that remainder in the next layer's survey. Add focused checks for each
   replacement beyond the examples listed below.

**Every adoption stage requires** a second pass over the resulting source
and the survey record. Any unexamined facility, unused duplicate left in
the build or applicable replacement still outstanding blocks progression,
even if all interoperability tests pass.

### 5. Adopt Zu

Survey all of [Zu](../../../zu/src/) against the complete port and
replace every matching facility. Examples include byte-order conversions,
integer helpers, byte views and assertions. Also look inside protocol
operations for generic work such as comparison, hashing and formatting.
Retain protocol-specific rules such as sequence wrap and checksum
composition wherever a generic operation alone does not implement them.

**Stage 5 passes when** packet field values round-trip at byte boundaries,
sequence comparisons work across wrap, and checksums match for the same
payload split at odd and even offsets. Account for each retained helper
by identifying the PGM behavior it supplies.

### 6. Adopt Zm

Survey all of [Zm](../../../zm/src/) against the port left by stage 5.
Replace every applicable facility, including matches in synchronization,
timekeeping, callbacks and object lifetime. For example, replace
private hash tables, intrusive lists and queues in peer lookup,
window bookkeeping and repair scheduling. Preserve lookup keys and
ordering. Remove every membership before a peer or packet is reclaimed.
Assign heap identifiers to persistent allocations. Use `ZmLocal` for
temporary objects and `ZmScratch` for runtime-sized scratch arrays where
appropriate. No callback or retry may retain a view of expired scratch.

**Stage 6 passes when** repeated sender arrival, expiry, window rollover,
repair and close leave no stale lookup entries or queued nodes. Check live
object counts after drain against the baseline, distinguishing reusable
heap capacity from live state. Exercise scratch fallback as well as small
inputs.

### 7. Adopt Zt

Survey all of [Zt](../../../zt/src/) against every remaining OpenPGM
facility and replace every match. For example, examine the storage and
bookkeeping in the receive and retransmit windows against
[`ZtWindow`](../../../zt/src/ZtWindow.hh),
[`ZtBitWindow`](../../../zt/src/ZtBitWindow.hh) and
[`ZtBitmap`](../../../zt/src/ZtBitmap.hh). Check sequence wrap, eviction,
gaps and retained packet lifetimes before selecting a replacement.
A match for slot storage can eliminate a private array even when the
decision to request a repair remains specific to PGM.

Use `ZtEnumNS` for named states and options that need runtime names.
Preserve numeric wire values. Replace owned arrays and strings with
Zt storage, identify their heaps and keep borrowed views within the
lifetime of their backing. Remove the displaced C allocation and string
routines after converting their final users.

**Stage 7 passes when** value and name mappings agree, network and group
selection still resolve to the same endpoints, and long inputs and
repeated setup and teardown exercise growth and release. Confirm the
packet fixtures still decode to the same values. For any replaced window
operations, replay out-of-order arrivals, missing packets, eviction and
sequence wrap and compare the resulting delivery and repair decisions.

### 8. Adopt Ze, Zf and Zi

Complete the full survey and replacement process for each of
[Ze](../../../ze/src/), [Zf](../../../zf/src/) and [Zi](../../../zi/src/).
Check the remaining port against all three layers, including facilities
outside the packet path. Record coverage separately for each layer so a
successful I/O migration cannot conceal unexamined Ze or Zf facilities.

Describe backend settings with `ZfStruct` metadata and report failures
through Ze. Preserve stage 1's configuration behavior. Replace private
packet storage and I/O machinery with `ZiIOBuf`, the workload's
`ZiMultiplex` and its `ZiRx` and `ZiTx` paths. Register allocators before
the first allocation. Keep receive state on Rx and send progress on Tx.
Transfer references across workers and drain outstanding callbacks before
releasing their owners. Complete the [Zi raw IP precursor](../../zi/036_raw_ip/plan.md)
before switching native PGM to the workload provider. This dependency
covers epoll, IOCP and Zutcp on all five Zpkt backends.

**Stage 8 passes when** the same settings still select the same transport,
retained frames survive Hub close while the multiplexer lives, and
backpressure, pending repair, timer cancellation and partial startup all
finish without duplicate callbacks or access to released state. Check
the affected Zi tests and repeat the live loss fixture. Trace a single
packet from the selected provider through subscriber retention and from
publication through window eviction. Compare the copies and allocations
with the baseline. Verify that selecting a capable user-mode provider
routes UDP multicast, native PGM and repair through it. Use the
precursor's verified provider matrix. Verify PGM on its supported Linux
providers and use Zi's own fixtures to verify IOCP independently.

### 9. Fold the remaining transport API into the backend

Remove the imported application-facing socket and option API after its
last callers have moved to backend operations. Keep the Hub, its protocol
contract and dynamic factory as the integration boundary. Remove unused
exports, headers, build targets and installation rules. Keep the canonical
peer and attribution independent of this cleanup.

**Stage 9 passes when** a rebuilt dependent can use the installed SDK to
load the module and exchange messages without external OpenPGM. Inspect
the exports and installation manifest. Run the accumulated suites and
the final Valgrind leak and invalid-access check through loss, retry and
shutdown. Record the results and any outstanding verification.

## Non-Goals

- Providing any guarantees beyond those of canonical OpenPGM and RFC 3208.
- Preserving legacy API, ABI, configuration or build compatibility. Update
  affected callers, tests and documentation in the stage that changes the
  interface. Remove superseded interfaces without compatibility shims or
  forwarding wrappers. Wire interoperability with canonical OpenPGM remains
  a requirement throughout the migration.

## Design Decisions

**Q1 (resolved by author). Can a flush contain multiple buffers with
fragmentation disabled?**

No. With MPS of 1,400 bytes, an 800-byte write followed by another
800-byte write fails during the second write. The stream cannot roll
over. The first 800 bytes are discarded along with the rest of the
publication. An explicit successful flush between the writes would
produce two independent publications.

**Q2 (resolved by author).** Keep native PGM and extend Zi for raw IP in
a [separate precursor plan](../../zi/036_raw_ip/plan.md). Zutcp gains raw
IP through Zpkt. Epoll and IOCP expose the same Zi receive contract within
their OS capabilities.

**Q3 (resolved by author).** Every raw receive buffer starts with an IP
header. Keep the provider's header when available. Zi synthesizes the
header when the underlying API returns only the upper-layer bytes.
Record provenance so consumers can distinguish received header fields
from unavailable fields.

## Critical User Journeys

The following are acceptance cases under controlled fixture conditions.
A Tx completion describes the local send outcome. The fixture observes
peer delivery separately.

### Operate a multicast workload

An operator selects a network backend before registering the workload's
allocators. During a burst with retransmissions, the operator can identify
which pools retain packets, observe their use and tune capacity. After the
repair window advances and subscribers release their frames, those buffers
are available for reuse. Trace the selected provider to verify that both
the original packets and repairs followed the configured path.

### Publish with the default settings

Given a configured Hub with no explicit fragmentation setting, a publisher
flushes a message larger than one packet but within the publication limit.
The canonical receiver obtains the exact payload as one message. If the
send stalls after the first fragment, retry resumes that publication and
the application gets one completion.

### Reject an oversized buffer locally

Given a publisher with fragmentation disabled, a buffer at MPS can be
sent without a fragment option. On a fresh stream a buffer one byte
larger fails before admission. The receiver sees no data from that
publication. A subsequent valid publication still reaches the receiver.

### Recover from packet loss

Given the fixture's 32-packet sender window, suppress one original packet
locally. The receiver recovers the missing update and delivers the next
one in order. Suppress forty updates to exceed the window. The receiver
reports interruption for that source, discards incomplete framing and
continues receiving later traffic. Retained earlier messages remain valid.

### Install a production-only backend

Given a production selection without interoperability tooling, a builder
compiles and installs the module using the normal Z toolchain. An SDK
consumer loads it without an external OpenPGM library. Selecting the
interoperability suite separately supplies the independent peer without
changing the production module.

## Technical Plan

### Configuration and publication admission

The Hub continues to select the protocol with the existing factory
contract. Replace the typed `ProtocolCf` path and `HubCf::config` with
`HubCf::protocolCf`. Forward the node to `Protocol::init`. The backend
reads its fields during initialization and owns any data it needs beyond
that call. The Hub does not interpret PGM fields. Migrate the PGM unit
fixture, live fixture and documented callers alongside the interface.
Follow the [Zdb initialization pattern](../../../zdb/src/Zdb.cc) for
passing the borrowed node. Consolidate metadata, event reporting and
duplicated configuration machinery in the adoption stage for Ze and Zf.

```text
configuration node -> Hub::init -> Protocol::init -> backend settings
                                      |
provider starts and establishes path geometry
                                      |
Protocol::limit + Protocol::mps -> Hub Tx stream -> explicit flush
                                             |
                                    submit whole publication
                                             |
                                    Tx-owned retry and completion
```

After successful protocol startup, cache both limits before enabling
activation and publication. Treat them as independent. A finite
publication limit bounds the total admitted bytes. A positive MPS puts the
PGM no-fragment stream into single-buffer operation. The physical stream
capacity includes the reserved headroom and tailroom, while MPS counts
the application payload. Use the real unfragmented payload bound
`PGM_MSSS` with external OpenPGM. After the Zi cutover, derive the same
quantity from the selected path and encapsulation geometry. Use the
effective MTU, the applicable IP and UDP headers and the PGM header and
options required for the send. Record the bound published at startup and
check the mode against the live peer at the boundary.

Reuse the Zi stream's sticky whole-publication failure. Set the buffer
capacity for a publication to fit at MPS even if this takes more space
than the ordinary Zi buffer default. Rollover in this mode rejects before
the stream can start another buffer. Check reserve, append and detached
buffer paths since they reach rollover differently. A failed attempt
drops the staged prefix. An explicit flush admits a single nonempty
buffer. A successful flush clears the publication's accumulated state
while retaining the stream for another publication. For default
fragmentation, preserve message boundaries across rollover and apply
the independent total limit. Short messages can use the unfragmented
send path in either mode. During the transition, the existing OpenPGM
call accepts input spans and performs its own packetization. Once the
backend constructs packets in Zi backing, each transport Tx buffer is
one packet. A fragmented message then retains a sequence of packet
buffers. The Hub's current `Fragment` headroom bookkeeping is distinct
from PGM's `OPT_FRAGMENT` wire option.

Keep one admitted publication at the head until its send is resolved.
Backpressure preserves the original send state. A known unsent attempt
can complete as `NotSent`. A partially sent or otherwise ambiguous
attempt completes as `Unknown` if the transport can no longer continue
it safely. Keep the existing admission closure and drain behavior for
that failure. Do not report local queue admission as peer delivery.

### Production import and interoperability

Stage 2 moves the transport from a staged C shared library to private C++
sources in `zmq_pgm/src`. Generate or supply only the build-time
configuration needed by the imported transport. Base the inventory on
OpenPGM's production source manifest and preserve a path map to the pin.
Use the [phase 003 patch](../../../zmq_pgm/ext/openpgm.patch) as a
regression checklist during import. Complete the C++ compilation handoff
with the imported code still recognizable, then do mechanical
conversions and renaming in stages 3 and 4.

```text
Z build -> Zmq -> ZmqPGM module -> private ported sources
                                  |
                           multicast network
                                  |
itest TAP driver -> standalone peer -> canonical OpenPGM C build
```

Select external peer tooling through Z's interoperability configuration.
An integration fixture that launches the peer declares that dependency
and identifies an unavailable peer during suite selection or setup.
Keep the test and tooling targets separate. The consumer build must
configure and install without needing a peer checkout, Autotools or
canonical OpenPGM on the loader path. Keep the peer's own version and
build inputs visible in test evidence. Place peers on distinct endpoint
addresses for repair checks. Keep the known shared-port case as a
separate regression setup where the provider supports it. This prevents
a unicast NAK being delivered to the wrong socket from masquerading as a
PGM window failure.

Keep a repeatable peer workload for both directions. Verify small
unfragmented traffic, oversized rejection, fragmented assembly, repair
within the sender window and gap reporting beyond it. Capture packet
options separately from received application bytes. Preserve the
second-fragment transient refusal case through stage 8 by moving its
injection from the old socket call to the Zi provider boundary. Drive
shutdown with a queued burst and repair outstanding. Compare completion
counts and packet sequences across the transition.

### Ownership through the port

Stages 5 through 8 replace facilities according to the full two-way
survey above. Convert all callers of a facility and delete its displaced
implementation at the same handoff. Preserve sequence and window
semantics as storage changes. For each window, peer table, queue and
timer, record its owner and how normal progress or close retires it.
Keep per-stage copies and allocation measurements so regressions can be
associated with the stage that introduced them.

After the I/O cutover, keep receive parsing, peer state and receive
windows on the Hub's Rx shard. Post repair requests to the Tx shard with
the fixed protocol information and any retained bytes needed. Tx owns
the send sequence, retransmit window, current submission and completion
state. At a provider boundary, pass the original buffer reference and a
range to the destination owner. Keep provider ownership of active I/O
and device completions on the Zi shards. Do not move protocol state
merely because socket readiness or device completion happens there.

```text
Zi provider Rx -> packet backing -> PGM Rx -> Hub framing -> retained frame
                                      |
                              repair work to Tx
                                      v
producer -> Hub buffer -> PGM Tx window -> Zi provider Tx
                                  |              |
                         window retirement  device retirement
```

Register the workload's application, Rx and transport Tx allocators
before the first allocation. Use provider-compatible headroom and
tailroom so receive can keep the original backing, and send can construct
PGM framing directly where the provider can submit it. Each physical
transport buffer holds one packet. Keep one packet reference per window
entry and retain the same packet through retransmission and retry.
Deliver a complete contiguous message by reference to the packet backing.
When a fragmented message must feed a contiguous application interface,
assemble once into final registered storage. Keep the provider's pending
submission lease separate from the retransmit window lease. Window
eviction cannot release a buffer still in hardware or retained by a
subscriber. The [repair ownership rules](adoption.md#packet-buffers-and-io)
cover reuse of the original backing and when an RDATA packet needs a
separate buffer to protect an outstanding ODATA submission.

For UDP encapsulation, use the chosen provider's unconnected UDP
datagram path for multicast and unicast repair. Preserve the distinction
between the PGM destination port in the PGM header and the UDP
encapsulation port used by Zi. For native PGM, open protocol 113 through
the raw IP precursor on that same provider. Parse from the delivered IP
header to the PGM header, including variable IPv4 header length and
available IPv6 extensions. Respect the synthesized header marker and
the delivered length. Verify required native IP options using a capture
on the sending path. The PGM transport must not choose another provider
when the configured endpoint is unavailable. Report the startup failure
through the normal Hub path. See [RFC 3208](https://www.rfc-editor.org/rfc/rfc3208.html#section-8).

### Teardown and final surface

Seal publish admission, stop new receive work, cancel timers on their
owners and drain posted Rx work. Drain Tx continuations, resolve or
cancel the head publication, retire repair state and close the Zi
endpoints. Call the close completion once after the final drain. Apply
the same ownership order to partial startup. Retained subscriber buffers
may outlive the Hub and must return before the workload multiplexer
and its allocators are destroyed.

When the final internal caller of the imported socket API has moved,
remove that API, its dispatch and setup wrappers and unused platform
branches. Keep the Hub protocol contract, the dynamic module factory,
and backend configuration and usage documentation. Check that the
installed SDK contains no imported headers or standalone OpenPGM
library, and that the module has no dependency on the canonical peer.

## Alternatives Considered

### Send multiple unfragmented messages from one flush

Allowing rollover with fragmentation disabled would turn one flush into
several independent PGM messages, one per packet buffer. Subscribers
would see a message boundary for each packet. A transport failure after
the first send could leave a delivered prefix.

**Author decision.** With fragmentation disabled, a publication uses a
single packet buffer. The write that crosses MPS fails before rollover.
A successful nonempty flush sends one packet containing one message.
See [Q1](#design-decisions).

### Keep a separate OpenPGM library in production

The existing build limits changes to the upstream code. It provides a
reference for the first stage and makes it possible to compare behavior
before and after the port. It also leaves packet allocation, retransmit
backing and socket I/O under the library's control. Building a private C++
copy without the later adoption stages would still leave those costs.

**Scope set by the goal.** Bring the source into the Z build, then replace
the duplicated facilities with Z's. Keep a separate canonical OpenPGM
build as the interoperability peer. See [goal.md](goal.md).

### Keep native PGM on dedicated sockets or remove native mode

Dedicated raw sockets would retain native PGM with less Zi work, but
would bypass the selected provider and its buffers on that path.
UDP-only operation would use Zi's existing datagram interface and
could serve UDP-encapsulated peers. Native PGM peers would lose a
compatible transport.

**Author decision.** Retain native PGM and implement raw IP in Zi as a
[precursor](../../zi/036_raw_ip/plan.md). Use the selected provider for
both UDP-encapsulated and native PGM. See [Q2](#design-decisions).

### Expose the operating system's raw receive layout

Passing through the received bytes exposes the available header
unchanged and avoids synthesis. Some raw socket APIs return IPv6 payload
without an IP header. A consumer would have to account for the
provider and the address family to locate the PGM header and determine
the local destination.

**Author decision.** Provide an IP header on every raw receive. Preserve
the original when supplied and synthesize it in headroom when the
underlying API omits it. Mark synthesized headers. See
[Q3](#design-decisions).

## Detailed Implementation

File paths are relative to the repository root. Build and check each
numbered stage before beginning the next. Record the files changed, exact
commands, test results and follow-up repairs in `arc/zmq/004_zmq_pgm/index.md`.
Retain all earlier passing cases.

### Before stage 1. Establish the baseline

Reuse the current Clang Debug messaging build at `build/mq`, or recover
the same configuration if it has moved. Confirm the compiler, components
and suite selectors in its `CMakeCache.txt`. Reuse compiled objects and
defer rebuilding dependents until stage 9. Run the existing Hub, Zi and
PGM tests and the isolated multicast fixture. Record the interface,
address, ports, canonical pin and applied patches.

At each handoff build the affected suite targets `zi-unit-tests`,
`zmq-unit-tests`, `zmq_pgm-unit-tests` and `zmq_pgm-integration-tests`.
Run their CTest labels with `--no-tests=error --output-on-failure`. For
the PGM suites use `ctest --test-dir build/mq -L '^zmq_pgm-(unit|integration)$' --no-tests=error --output-on-failure`.
Check the TAP output for skipped cases. Run `scripts/zverify` on the
changed files and apply the relevant
[audit topics](../../../skills/audit/SKILL.md#find-the-applicable-flags).
Record findings still covered by a later import stage and repair new
findings at the stage that introduced them.

### 1. Add fragmentation configuration and the stream limit

| File | Change and rationale |
| --- | --- |
| `zmq/src/ZmqProtocol.hh` | Replace `ProtocolCf` with the borrowed `ZfCf::AnyNode` pointer in `init`. Add `virtual unsigned mps() { return 0; }`. Keep the separate total byte limit. |
| `zmq/src/Zmq.hh` and `zmq/src/Zmq.cc` | Forward `HubCf::protocolCf`. Cache the limits after startup. In single-buffer mode, size the stream for MPS plus reserved headroom and tailroom. Reject non-flush buffer handoff through the existing send callback so rollover marks the stream failed and discards the pending publication. Check payload size before taking a queue slot. Preserve normal rollover when `mps()` is zero. |
| `zmq_pgm/src/ZmqPGM.hh`, `zmq_pgm/src/ZmqPGM_.hh` and `zmq_pgm/src/ZmqPGM.cc` | Move settings to a backend-owned value. Use the Zf node and field facilities to read `network`, `port`, `udp`, `window`, `rate` and `fragment`. Validate required settings during setup. Default `fragment` to true. Read `PGM_PDU` at connection setup and `PGM_MSSS` for no-fragment mode. |
| `zmq_pgm/src/CMakeLists.txt` | Remove the obsolete typed configuration header from installation. Delete the header after moving its remaining declarations to private module files. |
| `zmq_pgm/src/ZmqPGMTx.cc` | Pass one buffer to `pgm_send` when fragmentation is disabled. Check the bound before the first attempt. Retain the default vector/APDU path. Both paths preserve the active publication and its bytes on transient refusal. |
| `zmq/test/ZmqHubTest.cc` | Update the injected protocol signature. Exercise zero MPS, exact size, overflow after a prefix, reserve, detached input and successive explicit flushes. Check sticky failure and no send or completion for rejection. Exercise the total byte bound separately. |
| `zmq_pgm/test/ZmqPGMTest.cc` and `zmq_pgm/test/CMakeLists.txt` | Supply Zf nodes and keep partial-start and allocator registration coverage. Remove the test's private include path after it stops using `PGMCf`. |
| `zmq_pgm/itest/zmqpgmitest.cc`, `zmq_pgm/itest/openpgmpeer.c` and `zmq_pgm/itest/CMakeLists.txt` | Verify omitted, enabled and disabled settings. Compare peer bytes and packet options. Capture at the test interface to prove that the packet sent at MPS carries no fragment option. Keep retry after the second-fragment refusal, loss and close cases. Remove the test's private config header dependency. |
| `zmq/README.md`, `zmq_pgm/README.md` and `zmq_pgm/itest/README.md` | Document the node, size limits, single-packet flush and wire checks. Show separate successful flushes for separate publications. |

**Handoff.** A write crossing MPS fails before rollover. The rejected
publication produces no packet or completion and consumes no queue slot.
A packet at MPS reaches the peer without `OPT_FRAGMENT`. The default
still delivers the fragmented message as one publication. Check the
installed common header with the configuration node type.

### 2. Import production sources and separate the canonical peer

| File | Change and rationale |
| --- | --- |
| `zmq_pgm/src/CMakeLists.txt` | Compile the inventory below as private C++ sources of `ZmqPGM` using `z_target_build_options`. Drop the external-build subdirectory and link. Keep production headers private and install the LGPL notices and provenance with the module. |
| `zmq_pgm/src/openpgm/CMakeLists.txt` and `zmq_pgm/src/openpgm/config.h.in` | Declare the imported source list and generate the active target's configuration in the binary tree. Use CMake probes or definitions for used platform paths. Limit edits to C++ compilation fixes, including syntax, conversions, attributes and linkage. |
| `zmq_pgm/src/openpgm/COPYING`, `zmq_pgm/src/openpgm/LICENSE` and `zmq_pgm/src/openpgm/README.md` | Preserve license texts and file notices. Record the upstream pin, generated inputs and local changes. Carry over the production fixes from `zmq_pgm/ext/openpgm.patch` and keep that patch available as historical evidence. |
| `zmq_pgm/src/ZmqPGM_.hh`, `zmq_pgm/src/ZmqPGM.cc`, `zmq_pgm/src/ZmqPGMRx.cc` and `zmq_pgm/src/ZmqPGMTx.cc` | Use the module's private port declarations. Preserve setup, Rx and Tx call boundaries for the initial compile. Preserve the behavior exercised by the existing shared-port repair regression where supported. |
| `zmq_pgm/ext/CMakeLists.txt` and `zmq_pgm/ext/build-openpgm.cmake` | Move the build to `zmq_pgm/interop/openpgm.cmake` and `zmq_pgm/interop/build-openpgm.cmake`. Keep the pinned gitlink at `zmq_pgm/ext/openpgm`. Remove production packaging rules from the peer build. Document build-only adjustments, such as the pkg-config template filename at this pin. Build the canonical protocol code without the production patch. |
| `zmq_pgm/itest/openpgmpeer.c` and `zmq_pgm/interop/openpgmpeer.c` | Move the peer source and keep its OpenPGM API. Pass interface, group and peer addresses at launch. Use distinct host addresses in isolated namespaces for live repair so the canonical peer does not need the production reuse-port configuration. |
| `zmq_pgm/interop/CMakeLists.txt`, `zmq_pgm/interop/README.md`, `zmq_pgm/itest/CMakeLists.txt` and `zmq_pgm/itest/zmqpgmitest.cc` | Define one guarded peer target in the interoperability directory. Either the tool role or the fixture can include its build by a known binary path. Only the peer links canonical OpenPGM. Pass the built peer path to the driver and keep assertions in `itest`. Test cleanup when child startup fails. |
| `zmq_pgm/itest/pgmnet.sh` | Add a fixture helper for distinct namespace IPs. Bring up the veth links, establish the multicast route in each namespace, and give each peer distinct hostname resolution for native sender identity. Pass the local interface to each process and clean up fixture-owned namespaces and children on exit. Keep the stage 1 shared-port regression separate from this topology. |
| `cmake/ZComponents.cmake`, `cmake/ResolveBuild.cmake`, `scripts/setup-deps` and `scripts/zconfig-help.txt` | Route `--interop-modules mq_pgm` and `--integration-modules mq_pgm` to peer-only dependencies. Classify both as Linux suites. Require the peer checkout and prepare its tools only for a selected role needing it. Add any missing Autoconf, Automake, Libtool and Perl package mappings. The production selector has no peer dependency. |
| `docs/dependencies.md`, `docs/testing.md`, `zmq_pgm/README.md`, `zmq_pgm/itest/README.md` and `arc/zmq/004_zmq_pgm/plan.md` | Explain consumer and peer prerequisites, the retained gitlink, the suite commands, and namespace setup. Update links to the moved build files. |

Compare production C++ compile commands with the adapter's command.
Run a production-only configure and install without the peer checkout
available. Reuse the compiler and flags from the messaging build.
Select `--components mq_pgm --profile consumer` for the production
check. For the fixture check select `--integration-modules mq_pgm`.
Check the peer tooling is separately selectable with
`--interop-modules mq_pgm`. CMake must generate the same production
module in each selection.
Inspect the installed file list and `readelf -d` output. Verify the
peer's dynamic dependencies in the fixture build and confirm the
standalone C library appears only there.

#### Import inventory for stages 2–4

Upstream paths are relative to the pinned
`zmq_pgm/ext/openpgm/openpgm/pgm` tree. Production paths are relative
to `zmq_pgm/src/openpgm`. Preserve the original directory and basename
at stage 2, using `.cc` for translation units. Convert declarations
and their users at stage 3. Apply the listed destination names at
stage 4 to all retained files. Keep copyright, license and provenance
with each move.

| Upstream input | Stage 4 destination | Reason to import |
| --- | --- | --- |
| `cpu.c` | `ZmqPGMCPU.cc` | Compile and initialize the platform runtime at the pin |
| `thread.c` | `ZmqPGMThread.cc` | Compile and initialize the platform runtime at the pin |
| `mem.c` | `ZmqPGMMem.cc` | Preserve storage and container behavior until the Zm and Zt replacements |
| `string.c` | `ZmqPGMString.cc` | Preserve storage and container behavior until the Zm and Zt replacements |
| `list.c` | `ZmqPGMList.cc` | Preserve storage and container behavior until the Zm and Zt replacements |
| `slist.c` | `ZmqPGMSList.cc` | Preserve storage and container behavior until the Zm and Zt replacements |
| `queue.c` | `ZmqPGMQueue.cc` | Preserve storage and container behavior until the Zm and Zt replacements |
| `hashtable.c` | `ZmqPGMHashTable.cc` | Preserve storage and container behavior until the Zm and Zt replacements |
| `messages.c` | `ZmqPGMMessages.cc` | Preserve setup diagnostics and telemetry until the Ze and Zi replacements |
| `error.c` | `ZmqPGMError.cc` | Preserve setup diagnostics and telemetry until the Ze and Zi replacements |
| `math.c` | `ZmqPGMMath.cc` | Preserve packet encoding, checksum and forward error correction behavior |
| `packet_parse.c` | `ZmqPGMPacketParse.cc` | Preserve packet, window and repair behavior while moving storage and I/O |
| `packet_test.c` | `ZmqPGMPacketTest.cc` | Preserve packet, window and repair behavior while moving storage and I/O |
| `sockaddr.c` | `ZmqPGMSockaddr.cc` | Preserve address, interface and network transport setup |
| `time.c` | `ZmqPGMTime.cc` | Retain peer identity, source construction and scheduling at the import handoff |
| `if.c` | `ZmqPGMIF.cc` | Preserve address, interface and network transport setup |
| `inet_lnaof.c` | `ZmqPGMInetLnaOf.cc` | Preserve address, interface and network transport setup |
| `getifaddrs.c` | `ZmqPGMGetIfAddrs.cc` | Preserve address, interface and network transport setup |
| `get_nprocs.c` | `ZmqPGMGetNProcs.cc` | Preserve address, interface and network transport setup |
| `getnetbyname.c` | `ZmqPGMGetNetByName.cc` | Preserve address, interface and network transport setup |
| `getnodeaddr.c` | `ZmqPGMGetNodeAddr.cc` | Preserve address, interface and network transport setup |
| `getprotobyname.c` | `ZmqPGMGetProtoByName.cc` | Preserve address, interface and network transport setup |
| `indextoaddr.c` | `ZmqPGMIndexToAddr.cc` | Preserve address, interface and network transport setup |
| `indextoname.c` | `ZmqPGMIndexToName.cc` | Preserve address, interface and network transport setup |
| `nametoindex.c` | `ZmqPGMNameToIndex.cc` | Preserve address, interface and network transport setup |
| `inet_network.c` | `ZmqPGMInetNetwork.cc` | Preserve address, interface and network transport setup |
| `md5.c` | `ZmqPGMMD5.cc` | Retain peer identity, source construction and scheduling at the import handoff |
| `rand.c` | `ZmqPGMRand.cc` | Retain peer identity, source construction and scheduling at the import handoff |
| `gsi.c` | `ZmqPGMGSI.cc` | Retain peer identity, source construction and scheduling at the import handoff |
| `tsi.c` | `ZmqPGMTSI.cc` | Retain peer identity, source construction and scheduling at the import handoff |
| `txw.c` | `ZmqPGMTxWindow.cc` | Preserve packet, window and repair behavior while moving storage and I/O |
| `rxw.c` | `ZmqPGMRxWindow.cc` | Preserve packet, window and repair behavior while moving storage and I/O |
| `skbuff.c` | `ZmqPGMPacketBuf.cc` | Preserve storage and container behavior until the Zm and Zt replacements |
| `socket.c` | `ZmqPGMSocket.cc` | Preserve address, interface and network transport setup |
| `source.c` | `ZmqPGMSource.cc` | Preserve packet, window and repair behavior while moving storage and I/O |
| `receiver.c` | `ZmqPGMReceiver.cc` | Preserve packet, window and repair behavior while moving storage and I/O |
| `recv.c` | `ZmqPGMRecv.cc` | Preserve packet, window and repair behavior while moving storage and I/O |
| `engine.c` | `ZmqPGMEngine.cc` | Compile and initialize the platform runtime at the pin |
| `timer.c` | `ZmqPGMTimer.cc` | Retain peer identity, source construction and scheduling at the import handoff |
| `net.c` | `ZmqPGMNet.cc` | Preserve address, interface and network transport setup |
| `rate_control.c` | `ZmqPGMRateControl.cc` | Retain peer identity, source construction and scheduling at the import handoff |
| `checksum.c` | `ZmqPGMChecksum.cc` | Preserve packet encoding, checksum and forward error correction behavior |
| `reed_solomon.c` | `ZmqPGMReedSolomon.cc` | Preserve packet encoding, checksum and forward error correction behavior |
| `galois_tables.c` | `ZmqPGMGaloisTables.cc` | Preserve packet encoding, checksum and forward error correction behavior |
| `wsastrerror.c` | `ZmqPGMWsaError.cc` | Preserve setup diagnostics and telemetry until the Ze and Zi replacements |
| `histogram.c` | `ZmqPGMHistogram.cc` | Preserve setup diagnostics and telemetry until the Ze and Zi replacements |
| `version_generator.py → version.c` | `ZmqPGMVersion.cc` | Preserve the pinned version constants and emitted copyright notice |
| `include/impl/byteorder.h` | `include/impl/ZmqPGMByteOrder_.hh` | Preserve packet encoding, checksum and forward error correction behavior |
| `include/impl/checksum.h` | `include/impl/ZmqPGMChecksum_.hh` | Preserve packet encoding, checksum and forward error correction behavior |
| `include/impl/cpu.h` | `include/impl/ZmqPGMCPU_.hh` | Compile and initialize the platform runtime at the pin |
| `include/impl/endian.h` | `include/impl/ZmqPGMEndian_.hh` | Preserve packet encoding, checksum and forward error correction behavior |
| `include/impl/engine.h` | `include/impl/ZmqPGMEngine_.hh` | Compile and initialize the platform runtime at the pin |
| `include/impl/errno.h` | `include/impl/ZmqPGMErrno_.hh` | Preserve setup diagnostics and telemetry until the Ze and Zi replacements |
| `include/impl/fixed.h` | `include/impl/ZmqPGMFixed_.hh` | Compile and initialize the platform runtime at the pin |
| `include/impl/framework.h` | `include/impl/ZmqPGMFramework_.hh` | Compile and initialize the platform runtime at the pin |
| `include/impl/galois.h` | `include/impl/ZmqPGMGalois_.hh` | Preserve packet encoding, checksum and forward error correction behavior |
| `include/impl/get_nprocs.h` | `include/impl/ZmqPGMGetNProcs_.hh` | Preserve address, interface and network transport setup |
| `include/impl/getifaddrs.h` | `include/impl/ZmqPGMGetIfAddrs_.hh` | Preserve address, interface and network transport setup |
| `include/impl/getnetbyname.h` | `include/impl/ZmqPGMGetNetByName_.hh` | Preserve address, interface and network transport setup |
| `include/impl/getnodeaddr.h` | `include/impl/ZmqPGMGetNodeAddr_.hh` | Preserve address, interface and network transport setup |
| `include/impl/getprotobyname.h` | `include/impl/ZmqPGMGetProtoByName_.hh` | Preserve address, interface and network transport setup |
| `include/impl/hashtable.h` | `include/impl/ZmqPGMHashTable_.hh` | Preserve storage and container behavior until the Zm and Zt replacements |
| `include/impl/histogram.h` | `include/impl/ZmqPGMHistogram_.hh` | Preserve setup diagnostics and telemetry until the Ze and Zi replacements |
| `include/impl/i18n.h` | `include/impl/ZmqPGMI18n_.hh` | Preserve setup diagnostics and telemetry until the Ze and Zi replacements |
| `include/impl/indextoaddr.h` | `include/impl/ZmqPGMIndexToAddr_.hh` | Preserve address, interface and network transport setup |
| `include/impl/indextoname.h` | `include/impl/ZmqPGMIndexToName_.hh` | Preserve address, interface and network transport setup |
| `include/impl/inet_lnaof.h` | `include/impl/ZmqPGMInetLnaOf_.hh` | Preserve address, interface and network transport setup |
| `include/impl/inet_network.h` | `include/impl/ZmqPGMInetNetwork_.hh` | Preserve address, interface and network transport setup |
| `include/impl/ip.h` | `include/impl/ZmqPGMIP_.hh` | Preserve address, interface and network transport setup |
| `include/impl/list.h` | `include/impl/ZmqPGMList_.hh` | Preserve storage and container behavior until the Zm and Zt replacements |
| `include/impl/math.h` | `include/impl/ZmqPGMMath_.hh` | Preserve packet encoding, checksum and forward error correction behavior |
| `include/impl/md5.h` | `include/impl/ZmqPGMMD5_.hh` | Retain peer identity, source construction and scheduling at the import handoff |
| `include/impl/mem.h` | `include/impl/ZmqPGMMem_.hh` | Preserve storage and container behavior until the Zm and Zt replacements |
| `include/impl/messages.h` | `include/impl/ZmqPGMMessages_.hh` | Preserve setup diagnostics and telemetry until the Ze and Zi replacements |
| `include/impl/nametoindex.h` | `include/impl/ZmqPGMNameToIndex_.hh` | Preserve address, interface and network transport setup |
| `include/impl/net.h` | `include/impl/ZmqPGMNet_.hh` | Preserve address, interface and network transport setup |
| `include/impl/notify.h` | `include/impl/ZmqPGMNotify_.hh` | Retain peer identity, source construction and scheduling at the import handoff |
| `include/impl/packet_parse.h` | `include/impl/ZmqPGMPacketParse_.hh` | Preserve packet, window and repair behavior while moving storage and I/O |
| `include/impl/packet_test.h` | `include/impl/ZmqPGMPacketTest_.hh` | Preserve packet, window and repair behavior while moving storage and I/O |
| `include/impl/processor.h` | `include/impl/ZmqPGMProcessor_.hh` | Compile and initialize the platform runtime at the pin |
| `include/impl/queue.h` | `include/impl/ZmqPGMQueue_.hh` | Preserve storage and container behavior until the Zm and Zt replacements |
| `include/impl/rand.h` | `include/impl/ZmqPGMRand_.hh` | Retain peer identity, source construction and scheduling at the import handoff |
| `include/impl/rate_control.h` | `include/impl/ZmqPGMRateControl_.hh` | Retain peer identity, source construction and scheduling at the import handoff |
| `include/impl/receiver.h` | `include/impl/ZmqPGMReceiver_.hh` | Preserve packet, window and repair behavior while moving storage and I/O |
| `include/impl/reed_solomon.h` | `include/impl/ZmqPGMReedSolomon_.hh` | Preserve packet encoding, checksum and forward error correction behavior |
| `include/impl/rwspinlock.h` | `include/impl/ZmqPGMRWSpinLock_.hh` | Compile and initialize the platform runtime at the pin |
| `include/impl/rxw.h` | `include/impl/ZmqPGMRxWindow_.hh` | Preserve packet, window and repair behavior while moving storage and I/O |
| `include/impl/security.h` | `include/impl/ZmqPGMSecurity_.hh` | Compile and initialize the platform runtime at the pin |
| `include/impl/slist.h` | `include/impl/ZmqPGMSList_.hh` | Preserve storage and container behavior until the Zm and Zt replacements |
| `include/impl/sn.h` | `include/impl/ZmqPGMSeq_.hh` | Preserve packet, window and repair behavior while moving storage and I/O |
| `include/impl/sockaddr.h` | `include/impl/ZmqPGMSockaddr_.hh` | Preserve address, interface and network transport setup |
| `include/impl/socket.h` | `include/impl/ZmqPGMSocket_.hh` | Preserve address, interface and network transport setup |
| `include/impl/source.h` | `include/impl/ZmqPGMSource_.hh` | Preserve packet, window and repair behavior while moving storage and I/O |
| `include/impl/sqn_list.h` | `include/impl/ZmqPGMSeqList_.hh` | Preserve packet, window and repair behavior while moving storage and I/O |
| `include/impl/string.h` | `include/impl/ZmqPGMString_.hh` | Preserve storage and container behavior until the Zm and Zt replacements |
| `include/impl/thread.h` | `include/impl/ZmqPGMThread_.hh` | Compile and initialize the platform runtime at the pin |
| `include/impl/ticket.h` | `include/impl/ZmqPGMTicket_.hh` | Compile and initialize the platform runtime at the pin |
| `include/impl/time.h` | `include/impl/ZmqPGMTime_.hh` | Retain peer identity, source construction and scheduling at the import handoff |
| `include/impl/timer.h` | `include/impl/ZmqPGMTimer_.hh` | Retain peer identity, source construction and scheduling at the import handoff |
| `include/impl/tsi.h` | `include/impl/ZmqPGMTSI_.hh` | Retain peer identity, source construction and scheduling at the import handoff |
| `include/impl/txw.h` | `include/impl/ZmqPGMTxWindow_.hh` | Preserve packet, window and repair behavior while moving storage and I/O |
| `include/impl/wsastrerror.h` | `include/impl/ZmqPGMWsaError_.hh` | Preserve setup diagnostics and telemetry until the Ze and Zi replacements |
| `include/pgm/atomic.h` | `include/pgm/ZmqPGMAtomic.hh` | Compile and initialize the platform runtime at the pin |
| `include/pgm/engine.h` | `include/pgm/ZmqPGMEngine.hh` | Compile and initialize the platform runtime at the pin |
| `include/pgm/error.h` | `include/pgm/ZmqPGMError.hh` | Preserve setup diagnostics and telemetry until the Ze and Zi replacements |
| `include/pgm/gsi.h` | `include/pgm/ZmqPGMGSI.hh` | Retain peer identity, source construction and scheduling at the import handoff |
| `include/pgm/if.h` | `include/pgm/ZmqPGMIF.hh` | Preserve address, interface and network transport setup |
| `include/pgm/in.h` | `include/pgm/ZmqPGMNetTypes.hh` | Preserve address, interface and network transport setup |
| `include/pgm/list.h` | `include/pgm/ZmqPGMList.hh` | Preserve storage and container behavior until the Zm and Zt replacements |
| `include/pgm/macros.h` | `include/pgm/ZmqPGMMacros.hh` | Compile and initialize the platform runtime at the pin |
| `include/pgm/mem.h` | `include/pgm/ZmqPGMMem.hh` | Preserve storage and container behavior until the Zm and Zt replacements |
| `include/pgm/messages.h` | `include/pgm/ZmqPGMMessages.hh` | Preserve setup diagnostics and telemetry until the Ze and Zi replacements |
| `include/pgm/msgv.h` | `include/pgm/ZmqPGMMsgVec.hh` | Preserve packet, window and repair behavior while moving storage and I/O |
| `include/pgm/packet.h` | `include/pgm/ZmqPGMPacket.hh` | Preserve packet, window and repair behavior while moving storage and I/O |
| `include/pgm/pgm.h` | `include/pgm/ZmqPGMApi.hh` | Preserve packet, window and repair behavior while moving storage and I/O |
| `include/pgm/skbuff.h` | `include/pgm/ZmqPGMPacketBuf.hh` | Preserve storage and container behavior until the Zm and Zt replacements |
| `include/pgm/socket.h` | `include/pgm/ZmqPGMSocket.hh` | Preserve address, interface and network transport setup |
| `include/pgm/time.h` | `include/pgm/ZmqPGMTime.hh` | Retain peer identity, source construction and scheduling at the import handoff |
| `include/pgm/tsi.h` | `include/pgm/ZmqPGMTSI.hh` | Retain peer identity, source construction and scheduling at the import handoff |
| `include/pgm/types.h` | `include/pgm/ZmqPGMTypes.hh` | Compile and initialize the platform runtime at the pin |
| `include/pgm/version.h` | `include/pgm/ZmqPGMVersion.hh` | Preserve the pinned version constants and emitted copyright notice |
| `include/pgm/winint.h` | `include/pgm/ZmqPGMWinint.hh` | Compile and initialize the platform runtime at the pin |
| `include/pgm/wininttypes.h` | `include/pgm/ZmqPGMWinIntTypes.hh` | Compile and initialize the platform runtime at the pin |
| `include/pgm/zinttypes.h` | `include/pgm/ZmqPGMIntTypes.hh` | Compile and initialize the platform runtime at the pin |
| CMake-generated `config.h` | `ZmqPGMConfig.hh` | Target-specific configuration in the build tree |

Materialize `version.cc` from the pin's generator with deterministic
metadata and retain its emitted notice. Check in the pinned
`galois_tables.cc` input with provenance. Production builds need neither
generator. Cross-check the table against the manifest and compiler
include graph. Keep upstream examples, tests, management programs
and AIX assembly out of the production target.

**Handoff.** The compiled port passes both wire modes with the canonical
peer independently linked. Check short uneven vectors, odd checksum
offsets, repair and the interrupted-fragment retry. Verify an offline
rebuild reuses its own inputs, and a private source edit recompiles the
port through the module's build target.

### 3. Convert C declarations and calls to natural C++

Apply the following conversions to the full [import inventory](#import-inventory-for-stages-24).
They describe the shapes of declarations and operations. Facility
substitutions and systematic renaming have their own later handoffs.

| OpenPGM pattern | C++ form and application |
| --- | --- |
| `typedef struct X { ... } Y;` | `struct Y { ... };`. Remove both the alternate tag and the typedef. Apply to the aliased structures in the packet, error, transport, synchronization and window headers. |
| `typedef struct pgm_rxw_t pgm_rxw_t;` followed by a separate definition | Forward-declare `struct pgm_rxw_t;`, then define it once. Use the C++ type directly at all declarations, including references to incomplete types. |
| `R Y_foo(Y *, ...)` | `struct Y { R foo(...); };`. Move source, receiver, socket and window operations to their owning types. A lookup helper needing several independent owners can remain a private free function. |
| `R Y_foo(const Y *, ...)` | `struct Y { R foo(...) const; };`. For example, convert `pgm_rxw_length(const pgm_rxw_t *)` to `length() const`, while `pgm_rxw_add` becomes a mutating member. |
| `Y_foo(y, arg)` | `y->foo(arg)`, or `y.foo(arg)` for a value or reference. Update declarations, definitions and all callers together. Remove the former free function. |
| Function pointer typedefs such as `pgm_equalfunc_t`, `pgm_hashfunc_t`, `pgm_log_func_t` and `pgm_time_update_func` | Use `using Fn = R (*)(Args...);`. Preserve a required calling convention at an actual OS boundary. Give internal callbacks typed arguments when the old `void *` signature existed only for a C container or context. |
| `PGM_BEGIN_DECLS` and `PGM_END_DECLS` throughout imported headers | Use private C++ linkage for the production port. Keep C linkage only at the Z factory and genuine external C callbacks. The separate canonical peer keeps the original headers. |
| Raw allocation, explicit zeroing, initialize/free pairs | Use explicit initial values and constructors and destructors for the socket, peer, windows and supporting objects. A handle that has not been acquired remains in its empty state. Later layers replace the allocation facility. |
| Failure labels following partial socket open, bind or peer construction | Express acquisition so each acquired descriptor, membership and allocation is released once. Use local ownership with deterministic cleanup. Keep protocol-state jumps that do not represent resource cleanup. Check all partial setup exits. |
| `pgm_new0(T, 1)` plus follow-up assignments | Construct a typed object in its initial state. Preserve zero/default distinctions and result semantics. Leave named heap adoption to stages 6–7. |
| `pdata[1]` and manual tail-size arithmetic in the Rx and Tx windows | Encapsulate the slot access, capacity and destruction behind the window type now. If the temporary tail allocation remains, construct its objects before use. Replace the storage with the surveyed Zt array in stage 7. |
| `void *` with a cast to recover the original record, including `pgm_hashnode_t` key/value and `pgm_list_t::data` | Use typed references and accessors at PGM call sites. Keep original pointer identity and membership order. Temporary generic containers move to intrusive Zm in stage 6. |
| `(struct pgm_sk_buff_t *)link` and `(pgm_peer_t *)link` used to recover an owner from first-member layout | Give the temporary node a typed access path to its owner. Do not rely on a member offset surviving the conversion. Convert to the named intrusive node in stage 6 and keep packet backing independent of the node. |
| Cast from malloc or callback data, integer truncation, and casts over wire bytes | Use ordinary implicit conversions when legal, `T(value)` for intentional arithmetic conversion, and an explicit byte view or layout cast at a documented wire/OS boundary. Preserve alignment constraints and the existing checksum offsets. |
| Anonymous or discriminated unions used to reinterpret storage in `gsi.c`, `tsi.c`, `rxw.c`, `txw.c` and `socket.c` | Name the storage or express its active alternative explicitly. Separate native views from internal state. Solving a storage cast must not change any wire byte or serialized width. |
| `STATE(x)` in `source.c` | Access the member of the typed pending-send state. Keep the saved packet, fragment offset, packet count and retry flags together. Clear or retain them at the same terminal or transient result. |
| `restrict` and GNU/compiler portability wrappers in production declarations | Use C++ qualifiers and the compiler's supported form when the non-aliasing promise is established and needed. Remove C-only spelling shims for `bool`, `inline` and integer constants as soon as the configured C++ type supplies them. |
| Anonymous or tagged integral enums and constant macros | Use the Z anonymous-enum form inside the owning type or namespace. Keep explicit wire values, field widths and masks. Use `ZtEnumNS` and `ZtFlagsNS` for applicable name lookup in stage 7. |
| C compound or designated initializers and array initialization plus `memset` | Use a C++ aggregate or constructor with explicit defaults and declaration-order initialization. Preserve zero initialization of all emitted option and padding bytes from the existing fixes. |
| Negative, count or status return values with optional error out-parameters | Preserve result distinctions while making ownership explicit. Avoid treating an error as an empty value. Stage 8 translates the native/transport result boundary to Ze and Zi. |
| Variadic `va_list` formatting and null-terminated string arrays | Give C++ call sites typed formatting or a sized view as the relevant layer is adopted. Stage 3 keeps any necessary narrow formatting boundary while callers and ownership become explicit. |
| Temporary sized storage using `pgm_alloca` and `pgm_newa` | Give scratch an explicit scope. Specialize fixed-size cases as automatic objects. Stage 6 migrates runtime-sized scratch to `ZmScratch` and large scoped objects to `ZmLocal`. Keep any buffer lent to asynchronous I/O out of scope-bound storage. |

Convert packet views first, then window operations, then peer, socket,
timer and setup operations. Update `zmq_pgm/src/ZmqPGM_.hh`,
`zmq_pgm/src/ZmqPGM.cc`, `zmq_pgm/src/ZmqPGMRx.cc` and
`zmq_pgm/src/ZmqPGMTx.cc` with their rewritten call sites. Extend
`zmq_pgm/test/ZmqPGMTest.cc` with layout, partial setup and lifetime
cases. Use the [source survey](source-survey.md) to check whole-file
coverage, including declarations that do not appear in the main API.

**Handoff.** Compare decoded headers, checksums, sequence progression
and window behavior with stage 2. Exercise partial startup and stop.
Displaced receiver-taking functions have no callers left.

### 4. Rename source files and symbols

Apply the inventory destinations and update `zmq_pgm/src/CMakeLists.txt`
and `zmq_pgm/src/openpgm/CMakeLists.txt`. Rename the config template to
`zmq_pgm/src/openpgm/ZmqPGMConfig.hh.in` alongside its generated output.
Update adapter includes and guards. In the private PGM namespace remove
redundant C prefixes and suffixes, while preserving the exported factory
name. Refresh `zmq_pgm/src/openpgm/README.md` so the map still identifies
each upstream file and notice.

**Handoff.** Check for case-folded name collisions and obsolete paths.
Confirm only the new source names appear in compiler commands. Load the
factory and pass the unchanged wire, allocation and teardown checks.

### 5. Adopt Zu

Implement the [Zu replacement list](adoption.md#5-adopt-zu) against the imported inventory. Start with the
byte-order, math, span, formatting and assertion helpers in
`ZmqPGMByteOrder_.hh`, `ZmqPGMEndian_.hh`, `ZmqPGMFixed_.hh`,
`ZmqPGMMath.cc` and `ZmqPGMMath_.hh`. Convert their users in packet
construction, parsing, checksums, time, addresses and comparisons.
Remove matching definitions after moving each complete path to Zu.
Keep protocol-specific sequence wrap and checksum composition wherever
a generic helper covers only part of the operation. Remove empty files
from `zmq_pgm/src/openpgm/CMakeLists.txt` and record all substitutions
and retained routines in the phase index.

Extend `zmq_pgm/test/ZmqPGMTest.cc` with field byte boundaries, sequence
wrap, and checksum inputs split at odd and even offsets.
**Handoff.** Every applicable Zu substitute is in use, the displaced
helper is absent, and the same packet checks pass.

### 6. Adopt Zm

Replace the peer table and repair state memberships before converting
secondary utility code. For every peer, show which index owns the
reference, which memberships are shadows, and which callback removes
them at expiry. For every slot, prove it is queued in at most one
receive recovery state and can be unlinked before reuse. Keep the
existing application-sequence `ZmPQueue`. The
[queue comparison](adoption.md#intrusive-containers) explains the
separate transport-window and deadline requirements.

Implement the [Zm replacement list](adoption.md#6-adopt-zm), starting with the
[intrusive membership map](adoption.md#intrusive-containers) for peer lookup, expiry, repair queues and interface lists. Convert the users of
`ZmqPGMHashTable.cc`, `ZmqPGMList.cc`, `ZmqPGMSList.cc`,
`ZmqPGMQueue.cc` and their headers to the appropriate intrusive Zm
container. Preserve keys, ordering and bounded retirement. Remove all
memberships before destruction. Survey atomics, synchronization,
callbacks, allocation, time and randomness as well. Use `ZmLocal` for
scoped objects and `ZmScratch` for runtime scratch where they fit. No
view of scratch can escape a call. Assign heap IDs to the remaining
long-lived allocations and keep their allocation and release paired.
Update the production manifest for deleted definitions or files.

Extend `zmq_pgm/test/ZmqPGMTest.cc` for peer churn, overlay membership
removal, window rollover, scratch fallback and stop with queued repair.
**Handoff.** After repeated drain there are no live peer, packet or
queue entries attributable to a finished workload. Record live counts
separately from reusable memory capacity. Confirm the Zm survey is
complete and the loss and retry results still match.

### 7. Adopt Zt

Implement the [Zt replacement list](adoption.md#7-adopt-zt). Use
`ZtEnumNS` for named enums. Replace owned arrays and strings where Zt
supports the needed behavior, including users of `ZmqPGMString.cc`
and `ZmqPGMString_.hh`. Account for heap IDs and borrowed-view lifetimes.
Compare `ZtWindow`, `ZtBitWindow` and `ZtBitmap` with slot storage and
flags in `ZmqPGMRxWindow.cc` and `ZmqPGMTxWindow.cc`. Preserve PGM
policy for eviction and repair across sequence wrap. Review remaining
formatting, parsing and other facilities. Remove superseded code from
the referenced inventory and production manifest.

Extend `zmq_pgm/test/ZmqPGMTest.cc` with enum value and name mapping,
owned storage and release, and window operations across wrap and
gaps. **Handoff.** All suitable Zt facilities are adopted, wire
values agree with stage 6, and repeated startup and close finish with
the same live state as baseline.

### 8. Adopt Ze, Zf and Zi

Apply the [Ze, Zf and Zi replacement lists](adoption.md#8-adopt-ze-zf-and-zi).
Migrate [packet storage and I/O](adoption.md#packet-buffers-and-io) as
one working path per transport. Start with UDP and verify provider
identity and ownership before moving native PGM to the raw precursor.
Use direct Zi datagram callbacks for packet I/O. Keep application
framing in the established Hub stream. Remove private packet storage
and socket work when both paths make every old caller unreachable.

| File | Change and rationale |
| --- | --- |
| `zmq_pgm/src/ZmqPGM_.hh` and `zmq_pgm/src/ZmqPGM.cc` | Apply `ZfStruct` metadata and the Zf configuration facilities. Map diagnostics and I/O results to Ze and Zi conventions. Register the workload's typed allocators before first allocation. Open endpoints on the selected Zi provider. Report startup only after provider setup, binding and membership succeed. Retain derived limits with backend state. |
| `zmq/src/Zmq.hh`, `zmq/src/Zmq.cc`, `zmq/src/ZmqTx.hh` and `zmq/src/ZmqProtocol.hh` | Make registered buffers and required framing geometry available through the owning Hub. Keep the common protocol interface generic. Move PGM publication buffers onto the appropriate transport backing. Remove obsolete generic `Fragment` headroom markers after their last use is gone. |
| `zmq_pgm/src/ZmqPGMRx.cc` and `zmq_pgm/src/ZmqPGMTx.cc` | Use Zi endpoint receive and transmit paths. Preserve original packet backing across shards, write one packet per transport Tx buffer, and retain that packet in the send window. Keep an independent provider lease until each submission retires. On refusal preserve the current send state. Cancel transport work and timers on their owners during close. |
| `zmq_pgm/src/openpgm` inventory and both production CMake manifests | Survey all remaining facilities against Ze, Zf and Zi. Replace private packet backing, socket I/O, polling and event notification and convert timers to absolute deadlines on the workload scheduler. Preserve PGM's protocol state, wire checksum and recovery behavior. Delete each displaced definition after moving its last user. |
| `zmq_pgm/test/ZmqPGMTest.cc`, `zmq_pgm/itest/zmqpgmitest.cc`, `zmq_pgm/interop/openpgmpeer.c` and `zmq_pgm/itest/CMakeLists.txt` | Check backing identity, provider refusal, retained frames, partial startup and close. Drive native and UDP-encapsulated PGM against canonical OpenPGM. Move transient fault injection to the provider boundary. Assert send, completion and receive counts through repair and interruption. |
| `zmq_pgm/README.md`, `zmq_pgm/itest/README.md` and `docs/testing.md` | Explain provider selection, packet layout, pool ownership, permissions and how to run native and UDP fixtures. Record which copies remain and the conditions requiring them. |

Use the verified [Zi precursor](../../zi/036_raw_ip/plan.md) for raw IP.
Its implementation owns Zi, epoll, IOCP, Zutcp and Zpkt changes for raw
IP. PGM consumes the IP header and provenance delivered by Zi. Check port
and group setup separately for UDP and native operation. In native mode
observe the IP options required for PGM in captured output. Prove both
original and repair datagrams pass through the requested provider.

**Handoff.** Verify all inherited PGM checks, both transport modes on
supported Linux providers, and the affected Zi tests. Trace one packet
from the registered Rx backing to retention and one from Tx construction
through both device retirement and window eviction. Compare the
observed copies and allocations with baseline. Record separate survey
coverage for Ze, Zf and Zi before retiring the imported API.

### 9. Retire the standalone API and verify the installed SDK

Update `zmq_pgm/src/ZmqPGM_.hh`, `zmq_pgm/src/ZmqPGM.cc`,
`zmq_pgm/src/ZmqPGMRx.cc` and `zmq_pgm/src/ZmqPGMTx.cc` to call backend
internals directly. Delete `zmq_pgm/src/openpgm/include/pgm/ZmqPGMApi.hh`.
Delete obsolete application entry points and option dispatch from
`ZmqPGMSocket.cc`, `ZmqPGMRecv.cc`, `ZmqPGMEngine.cc` and their
private declarations. Retain internal functions still required by
the backend on their owning types. Remove empty files from both
production CMake manifests and refresh the source map and licensing
in `zmq_pgm/src/openpgm/README.md`. Update `zmq/README.md`,
`zmq_pgm/README.md`, `docs/dependencies.md` and the phase index.

Install the resulting SDK in a staging prefix. Compile the messaging
consumer against the installed headers and load the module with
`LD_LIBRARY_PATH` unset. Inspect dynamic dependencies, exported symbols,
license notices and installation assets. Rebuild affected dependents
now. Run the accumulated Zi, Hub and PGM suites and do the final
Valgrind leak and invalid-access check through startup failure,
early close, retry and repair. Record the fixture and provider results,
including anything still unverified.

**Handoff.** The installed module exports the Z factory. Production and
its consumer work without the canonical C library. The peer still
interoperates in both modes. No production caller uses a retired
interface and the required verification has recorded evidence.

*Drafted with EGM*
