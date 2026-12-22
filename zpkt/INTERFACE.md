# Packet device lifecycle and ownership

## Construction and Env ownership

The application constructs and retains `ZmRef<Zpkt::Env>` before creating any Nif.
`env->init(cf)` loads the configured `module` and invokes its C-linkage
`ZpktPlugin(cf)` entry point, which returns a fully initialized Plugin. The plugin
owns typed, name-keyed interface configuration. The DPDK plugin directly owns EAL,
and the mlx plugin directly owns its private `Mlx::Env`.
Initialization creates no named Nif. Source Cf storage may be released afterward.
The module remains resident after any entry-point invocation, including failure.
Startup-only configuration/loading throws `ZeException`; no partially initialized
plugin is published.

`Env::nif(ZiMultiplex *, ZuCSpan name)` returns
`ZuUnion<Nif *, ZeException>`. It requires initialized Env and caller-serialized
setup. On a name miss, the multiplexer must be stopped. The Linux interface
name keys the configuration and the Env cache. For backends using host
geometry, core `nifQuery` resolves that name to `NifInfo` containing ifindex,
MTU, MAC and Rx queue count. Env passes that metadata to
`Plugin::nif(mx, name, info)`. DPDK resolves the configured native port and
supplies its own geometry. The backend opens resources during construction.
There is no separate Nif initialization method. Creation failure publishes no
child or cache entry and preserves structured errors.

After initialization and before device creation, `Env::loopback() const`
queries the loaded plugin. AF_XDP and AF_PACKET return false. DPDK reports
support and needs a `_loop` entry backed by a `net_ring` port to open it.
Solarflare and Mellanox report support when a software `_loop` entry is
configured. The exact name `_loop` bypasses host resolution. Unsupported opens
return a structured error. The cache and multiplexer rules also apply to
`_loop`. The name `lo` follows ordinary host lookup.

The recipient immediately acquires a `ZmRef<Nif>` from a successful result.
A new Nif is initialized, stopped and unallocated. Env owns a
unique-name `ZmRBTree` of child references; each child retains a raw Env pointer.
A same-name/multiplexer hit returns the existing pointer without query, reopening
or backend calls, even while running. A different multiplexer returns an error
without changing the child. Successful finalization removes only that child's
identity, clears its parent pointer and permits a replacement. Repeated final is
harmless; an old finalized child cannot retire a replacement.

Env has no engine or start/stop API. The application serializes init, lookup/tree
mutation and finalization. It stops/drains children using their existing engines
and returns dependent buffers before calling `Env::final()`. Env asserts stopped
children, holds a reference while finalizing each, and calls Plugin final only
after children have retired. A child error retains its reference and propagates
without finalizing Plugin underneath it. Env/Plugin final return result unions;
destructors log errors and never throw. External Nif references must retire
before releasing the final Env reference. Env outlives every child; the last Env
reference release destroys Plugin and its DPDK EAL member.

`Env::nifQueryFn(NifQueryFn)` accepts a nonnull plain function pointer with the
same result contract as `nifQuery`. It defaults to the real query, survives init,
and is configured during serialized setup. A query error never invokes Plugin.
This seam does not replace backend BPF attachment transactions.

## AF_XDP

Configure the multiplexer and its sender slot before construction. Select
`libZpkt_xdp.so` in Cf and provide `interfaces { name { txSid N } }`.
The key is the Linux interface name; `txSid` is required, nonzero and validated
against the supplied multiplexer. `rxSpin` controls the receive loop and `txSpin`
controls the sender loop. Rx defaults to `(Zi_DefltSpin<<2)` (16,384), and Tx
defaults to `Zi_DefltSpin` (4,096). AF_XDP redirects all
interface traffic, including non-IP frames. Its sender slot is distinct from Rx
and Tx owners. `env->nif(&mx, name)` opens synchronously using core-supplied
metadata and retains the borrowed multiplexer and link resources until final.

Zpkt tries native (driver-mode) XDP first. On a physical NIC this runs in the
driver's receive path before it builds an `sk_buff` for the network stack.
When the driver reports native attachment is unsupported, Zpkt tries generic
(SKB-mode) XDP, which runs after Linux has built the `sk_buff`. Both redirect
before IP and TCP processing. Generic mode copies into AF_XDP UMEM. Native mode
supports copying as well as zero-copy when the driver and bound queue support it.
[Linux AF_XDP documentation](https://docs.kernel.org/networking/af_xdp.html)

## Shared allocation

In applications using Zutcp, inject a `Zutcp::MxPlugin` into the multiplexer
constructor. Move the initialized, stopped, unallocated Nif into TCP with
`tcp->init(mx, env, ZuMv(nif), params)` before requesting allocator handles.
Initialization throws `ZeException` on failure. TCP borrows Env and consumes the
Nif reference only after validation succeeds. Failure preserves the caller's
reference and finalization obligation. An identical stopped repeat may
pass an empty reference, but Env, multiplexer and TCP configuration must match.
After success, TCP owns Nif lifecycle calls; TCP final clears its borrowed Env
pointer and never finalizes Env. Request allocator handles from that same
multiplexer. `mx.alloc()`
allocates before start when the application needs native Tx buffers early.
Otherwise `mx.start()` performs that allocation.

Configure TCP retries in the `Zutcp::MxParams` passed to `tcp->init()`.
For each backend, `txRetries` sets the number of immediate retries on the
shared TX thread after an idle device refuses original TCP data (default 1).
After these attempts, retry once per `txBackoff` interval while idle refusals
continue. The interval is a positive `ZuTime`, default 1 ms. Zero `txRetries`
skips the spin phase. Timed retries have no count limit and end on acceptance
or connection teardown.

Standalone XDP tests may call `xdp->alloc(rxPool, txPools)` directly. Create
the pools with
`bufPool(type, count, size, headRoom, tailRoom, align)` over `Rx`, `TxTCP`,
`TxUDP`, and `TxRaw`. One common ingress pool supplies receive frames. The intrusive
Tx list may contain multiple pools per role, each with independent geometry.
A transport can also supply internal Tx reserves with `reserveTxPools()`
before backing allocation. XDP retains pool references without changing the
caller list's membership.

Each pool has its own requested logical capacity, including the small transport
control pool. The canonical data base meets the cache-line, caller and native
alignment requirements. The physical data extent includes any required
protocol or native offset and is rounded to a multiple of `Zm::CacheLineSize`.
Private headers and padding preserve that alignment between slots.
Packet access, validation and interior pointer lookup use the logical geometry.

XDP maps one contiguous arena and registers it with one AF_XDP socket.
Linux requires a bound UMEM owner and separate FILL/CQ pairs for distinct
device/queue pairs. Queue zero owns the registration. Other queues retain
their own bound owners sharing that registration. Per-run service sockets
share with the owner for their queue. XDP publishes pool backing only after
registration and ring setup succeed. Failure releases provisional resources.
After success, allocation with the same pool set returns success without a
new mapping or registration. A different set returns an error.

## Packet service

Activate with `start(receive)` or `start(receive, txStopped, completed)`
after the multiplexer scheduler starts. The second form reports activation
through a callback. Supply each run's receive callback and optional sender
drain continuation at this point. An activation failure releases any per-run
sockets and mappings and retains the allocation for retry. Inspect `error()`
after start or stop completes.

The receive callback takes the Ethernet frame pointer, its length, and a
borrowed `ZiRxBurst *`. A singleton has a null burst. Backends supply a burst
scope when multiple frames were already available in one
dequeue. Contiguous deliveries may hand off original buffer nodes together.
The scope drains on return from that dequeue, including a wake or discard.

Call `rx()` from the receive owner. It processes frames until `wake()`
interrupts the loop. The multiplexer clamps `rxQuantum` to 1024 and each
backend also limits it by its receive capacity. The receiver spins up to the
configured idle budget and
then blocks on packet readiness and eventfd. Receiving packets or reposting
returned frames restarts that budget. If the common ingress pool is empty
and any queue has at most half its receive supply, the first returned frame
wakes the parked owner to replenish FILL. Empty queues have first claim on
available frames, in round-robin order.

Allocate on a Tx pool and write the complete Ethernet frame directly into
that backing. `send(packet, length)` accepts one outstanding kernel
submission per slot. The Tx owner can submit up to the multiplexer's
`txQuantum` frames with `send(ZuSpan<const Zpkt::TxPacket>)`. The multiplexer
defaults `txQuantum` to 64 and clamps higher values to that limit. Device
capacity may reduce the accepted prefix. The returned count accepts exactly
that many leading entries. The caller retains the remaining entries in
resubmittable form. DPDK submits the prepared prefix in one PMD call.
AF_PACKET submits it in one nonblocking `sendmmsg()` call and retries an
interruption before progress while running. Solarflare pushes a DMA vector
once and submits CTPIO frames individually. Mellanox commits one verbs
batch and signals its last request. AF_XDP publishes the
first frame through the scalar path and hands it off before preparing frame
two. Each call starts at one, then admits groups with targets 2, 4, 8, 16,
32 and 64, bounded by remaining input and capacity. It publishes a short
group immediately and ends at the first refusal or capacity shortfall.
The AF_XDP sender uses nonblocking `sendto()` on the assigned
multiplexer slot. Each nonempty group adds its count once, release-publishes
its producer index once, and schedules the sender after publication if the
addition observed zero pending descriptors. Descriptor consumption
tracks pending work. `pollTx()` separately retires kernel leases on the Tx
owner in batches bounded by `txQuantum` and the backend's completion capacity.
The caller returns its own allocation lease with the original pool.
Recycling waits for both leases.

`Nif::tcpChksumOffload()` and `Nif::udpChksumOffload()` report the respective
active transport checksum offloads. Query them after each start, including
restart. Zpkt discovers and enables device capabilities. The caller prepares
the checksum field. AF_XDP queries the netdev generic-
netlink XSK checksum capability, provisions a private Tx metadata prefix and
registers its length with UMEM. It reports true only with successful metadata
registration, native zero-copy service and current driver capability. Copy mode,
unsupported registration and pools requiring a full-page frame report false.
DPDK reports its enabled settings after configuration fallback. The physical
mlx backend reports UDP offload when the raw packet QP supports IP checksum
offload. AF_PACKET, direct Solarflare and software loops report false for UDP.
All frames use plain `send()`.

`TxRaw` sends use the same submission and return API with transport checksum
offload disabled even when the wire protocol is TCP or UDP. The caller
owns the complete frame bytes and supplies any checksums it requires.

When offload is false, supply a completed TCP checksum. When true, TCP frames
must contain the pseudo-header seed; DPDK derives native header lengths/flags
from the Ethernet/IP/TCP headers and leaves caller bytes untouched. It excludes
software Ethernet padding from the mbuf extent; the NIC supplies wire padding.
When UDP offload is true, unfragmented IPv4 UDP and IPv6 UDP without extension
headers must also contain a pseudo-header seed. The backend excludes Ethernet
padding from the native UDP offload extent. Other UDP layouts and raw protocols
retain their existing checksum contract. AF_XDP writes checksum start/offset
metadata before accepted transport frames and excludes software padding from
the descriptor extent. The private prefix preserves caller capacity, alignment
and configured head/tail room. Every accepted descriptor selects fresh metadata
options; refusal leaves caller bytes and the prefix unchanged. DPDK clears
stale mbuf flags on refusal/reuse. No software fallback exists inside Zpkt.

Call `txReady(packet)` on the Tx owner before rewriting headers in retained
backing. It checks the existing submission lease and reserves no capacity.
Both scalar operations return `int`. Compare the result against the I/O status constants.

| Result | `txReady(packet)` | `send(packet, length)` |
| --- | --- | --- |
| `Zi::OK` | The caller may write the frame. | The provider acquired its submission lease. |
| `Zi::NotReady` | A prior submission still holds the slot. | A prior submission or device capacity prevents acceptance. |
| `Zi::IOError` | The provider is down. | Terminal error, including a down provider or invalid frame extent. |

Supply an address within caller-held Tx backing from this provider. A bad backing
address violates an internal invariant and triggers a fatal assertion. Submit on
the same owner, and keep accepted bytes immutable until retirement. Refusal
acquires no submission lease. The vector overload returns the accepted prefix count.

## Stop and finalization

The caller quiesces its Rx and Tx service before stop and keeps the multiplexer
scheduler running until completion. Stop blocks new submissions and delivery,
drains queued sender work and Tx completion, and retires the run's callback
references and service sockets. XDP preserves its registered arena, FILL/CQ
mappings, posted frame accounting, and any application-held slots. Restart
opens fresh service sockets and uses the same pools and packet addresses.
If device failure leaves a transmit completion unresolved, its backing stays
accounted for and later activation first checks the retained CQ. If ingress
quiescence cannot establish a kernel grace period, finalization is required
before the backing can be replaced.

Return dependent buffers before finalization. While stopped, `final()`
releases the persistent ring mappings, registration socket, arena and
initialized link resources. This applies after any number of runs and before
the first start. It clears the borrowed multiplexer pointer. Standalone tests
call it while their multiplexer still lives. In an application, multiplexer
finalization drives TCP finalization, and TCP drives XDP finalization.

## DPDK lifecycle

Select `libZpkt_dpdk.so` through Env configuration. The concrete Plugin owns
EAL directly and loads its optional `eal` child using the unchanged EALParams CLI
facet metadata. Named fields and raw argv tokens may configure different options;
repeated list values preserve order. EAL retains one process-wide attempt and
its existing cleanup behavior, including native success before a later startup
failure. Independent EAL cases use fresh processes.

Each interface entry has required nonempty native `port`, optional `spin` (`Zi_DefltSpin`)
and `rxInterval` (50 microseconds). For a host name, the map selects the native
port even when the PMD owns the interface and it is absent from Linux. DPDK
takes MTU and MAC from that port and exposes its ifindex when supplied by the PMD.
It configures a single Rx queue. Applications that use Linux routing provision
their routing interface separately when needed. A configured `_loop` entry
must select a `net_ring` port. The opened port remains exclusive through
device finalization. Repeat lookup is owned by Env's tree.

A dedicated PCI function bound to VFIO or UIO has no Linux networking receive
queue. On bifurcated ports such as mlx5, open takes the socket-owned nftables
netdev guard on the PMD's ifindex. Start enables flow isolation before queue
configuration, starts the queues, then validates and creates an ingress
Ethernet wildcard with the sole action of delivery to queue 0. Installation
failure prevents readiness. Stop destroys the run's flow before stopping the
port. A failed removal retains the handle for retry. The netdev guard spans
all runs and releases on successful finalization. This also suppresses host
protocol processing of multicast copies and traffic during setup or teardown.
Probe the port and open the Nif in the same network namespace. Keep the
guarded netdev name stable. Hardware coverage is scoped to traffic
delivered to that physical function, VF or representor.

The `net_af_packet` PMD takes the same guard on its underlying Linux ifindex.
Configure its single PACKET_RX_RING with EAL vdev arguments `qpairs=1`,
`framecnt`, `framesz` and `blocksz`. The PMD allocates the ring at probe
and leaves it attached while stopped. Start drains stale frames before
delivery. Its socket ring buffers arrivals while the application Rx pool is
exhausted. Rx queue telemetry reports the capture capacity in frames.
`net_ring` and finite pcap-file input have no live host Rx path. The pcap PMD
opens live captures with a fixed library buffer policy. Select `net_af_packet`
for configurable live capture. [DPDK AF_PACKET PMD](https://doc.dpdk.org/guides/nics/af_packet.html)

Provision the common Rx pool and each distinct Tx pool as one unit.
If native allocation fails, retry with the same pool collection. Direct
standalone allocation is idempotent for that collection. Backing has native
mbuf headroom and exact logical capacity for the requested role. Tx pools
may be smaller than an MTU. The PMD can use every Rx mbuf.

Start configures one contiguous-frame Rx queue and one Tx queue. Run `rx()`
and `pollTx()` on their single owners. Call `send()` on the Tx owner with a
pointer within its native backing. Rejected sends preserve caller bytes and
ownership. The driver receives the original direct mbuf with one native
reference. Cacheless Tx mempool operations publish the exact returned mbufs
to the Tx owner, which retires their submission leases. An empty poll examines
no packet slots. Driver cleanup can make progress on an idle port. The same
`txReady(packet)` Tx-owner contract applies before re-encoding retained
backing. `pollTx()` counts each retired submission once. A retained caller
lease keeps the original bytes and address available for retransmission.

The Rx owner checks counted wakes between callback batches, each limited by
the multiplexer's Rx quantum. Native receives use a PMD-compatible burst size.
The Rx owner retains any surplus mbufs for the next batch and releases them on
stop. It spins through the configured number of empty probes, then uses a
receive interrupt fd when available and short timed eventfd waits capped by
the configured `rxInterval`.
A zero interval keeps polling. Receive callbacks own the received mbuf through
the common Rx pool. Return off the owner coalesces a wake while Rx is parked.

Stop gates new work, drains the Rx callback and services accepted Tx on the
Tx owner while the scheduler is running. A stopped or failed run retains the
opened port and native backing for restart. Return dependent application
buffers before finalization. Finalization releases backing and lets another
instance open the same port.

`allQueues()` enumerates the configured Rx and Tx queues. Consume each view
inside its callback. DPDK counters are available only as supplied by the PMD.
`status()` reports the backend, opened device, link geometry, copy mode and
the current queue setup. PCI ports and `net_ring` report `zeroCopy()`. The
ring PMD forwards the original mbuf. Pcap and `net_af_packet` report copy mode,
and other software PMDs have an unverified mode.

## AF_PACKET lifecycle

Select `libZpkt_afp.so` and configure the host interface under `interfaces`.
`rxSpin` defaults to `(Zi_DefltSpin << 2)` and zero proceeds directly to
the readiness wait. `qdiscBypass` defaults to true. Set it to false to use
the normal kernel egress scheduler. Named creation opens a dormant protocol-zero
socket and claims the configured interface with a socket-owned nftables
`netdev` ingress chain whose default policy drops every frame after the packet
tap. This prevents host protocol delivery, including ARP, IPv4 and IPv6.
The interface name must stay stable until finalization. Opening requires
`CAP_NET_RAW`, `CAP_NET_ADMIN` and kernel support for owned nftables tables.
A failed claim fails the open. The claim spans start, stop and restart.
Successful finalization closes the owner socket and releases the chain.
The kernel also releases it when the last owner socket reference closes on
process exit. AFP reports one logical Rx queue.
AF_PACKET uses the caller's Rx and Tx owners and copies packet bytes.

Set `rxBufferBytes` to the desired Linux receive socket memory budget (default
1 MiB). Every start sets and reads back the budget before activating the socket.
If Linux caps the request, AFP tries the privileged override and fails start
if it cannot obtain the budget. The budget includes kernel per-frame overhead.
The socket can queue additional valid frames while the caller holds all pool
slots. Socket overflow and software discards are counted separately.

Allocation retains one Rx pool and the distinct Tx and reserve pools as one
transaction. Receive vectors use the entire logical extent from the canonical
base. Rx pools must hold the interface MTU plus the Ethernet header. Receive
and transmit lengths exclude the FCS and include any complete VLAN headers.
Returned pointers may name any accessible byte in a slot.

Start configures the nonblocking service socket and eventfd before enabling
ingress. Requested bypass is applied before the active bind on every run.
An unsupported bypass option falls back to the default qdisc path.
Other setup errors roll back activation and leave pools available for retry.

Rx uses `recvmmsg()` in bursts bounded by the receive quantum and available
pool slots. It suppresses outgoing frames and restores VLAN tags
reported in packet auxdata. A public wake during delivery lets the active
burst finish, then returns before the next dequeue. Stop releases the
undelivered suffix. When slots run out, the next off-owner return wakes the
receiver to replenish capacity. Public wake pulses are counted separately.

Tx provisional leases keep duplicate slots out of the prepared prefix.
`sendmmsg()` accepts the leading entries counted by the syscall and releases
the remaining provisional leases. Temporary socket pressure reports
`Zi::NotReady` in scalar sends. An oversize frame reports `Zi::IOError`
and leaves the service running. Accepted frames hold a logical submission
lease until `pollTx()` even though the kernel has already copied their bytes.
Each poll retires at most `txQuantum` submissions. Stop continues on the Tx
owner until all submissions retire. Retirement permits rewriting and
retransmission of caller-held backing.

Stop and fatal error teardown close admission, interrupt and quiesce Rx,
retire Tx on its owner and invoke `txStopped` there. Stop completes after the
callback and any admitted wake writers finish and the run descriptors close.
Use asynchronous stop from a receive callback. A restart opens a fresh
service socket and eventfd and reuses the allocated pools. Return every
caller-held slot before finalization.

Active callback-scoped views are named `afp.<ifindex>.rx` and
`afp.<ifindex>.tx`. Rx counts callback deliveries and exposes the kernel
drop total in its `full` field, saturated to that field's width. Tx counts
accepted and retired frames and bytes and samples pending occupancy.
`PACKET_STATISTICS` resets on read, so status and queue views sample through
one serialized per-run accumulator. Status reports software discards,
requested and effective bypass, and any unsupported-option fallback.

## Mellanox

Select `libZpkt_mlx.so` from an mlx enabled Linux build. Configure
`interfaces { enp1s0 { rxDepth 512 txDepth 512 } }` with the Linux interface
name as the key. Both depths default to 512 and must be positive. The backend
resolves the name's ifindex to an Ethernet port on a supported mlx5 device at
open. The plugin owns shared verbs contexts and opens them on demand. Each
physical Nif owns its protection domain and claims ingress until finalization.
Keep the application Env alive until the Nif is finalized and all external
references have been released. Shared contexts close after the last child retires.

Start creates one raw packet Rx queue and one Tx queue. It posts the Rx ring and
installs catch-all Ethernet steering before reporting ready. The selected port
and provider must support that steering. Physical packet buffers are registered
and remain valid across runs. A scalar send or the last frame in a vector
signals completion. The completion retires the accepted prefix in order.
All frames retain their submission leases through completion or safe queue
teardown.
`tcpChksumOffload()` reports false. Supply a completed TCP checksum.

The Tx owner publishes each scalar send immediately. A vector builds its
eligible prefix and commits it in one verbs operation. A failed commit
returns every staged submission lease. Rx replenishment posts a linked
batch, and both owners poll completions in bounded groups by request ID.

Set `spin` to tune idle polls and `rxInterval` to cap idle waits in
microseconds. The default cap is 50 and zero selects busy polling. A callback
wake preserves the pulled Rx suffix for the next turn. A failed device stop
retains native resources and defers the Tx stopped callback until a successful
retry. Keep the multiplexer running through the retry.

Configure `interfaces { _loop { rxDepth 64 txDepth 64 } }` to enable the
reserved test interface. Opening `_loop` skips host lookup. The software queue
copies each accepted frame into the same Nif's Rx pool and retires the Tx
lease through `pollTx()`. It reports ifindex 0, MTU 1500, one Rx queue, and
copy mode. The loop can run on a machine with no Mellanox device.

## Solarflare

Build and install the Linux `libZpkt_sf.so` plugin with `z.config -s`. The
application selects the module and supplies typed interface entries to Env.

```text
module libZpkt_sf.so
interfaces {
  enp65s0f0 { rxDepth 512 txDepth 512 datapath native }
  _loop { rxDepth 64 txDepth 64 }
}
```

Both depths default to 512. A physical entry selects the native datapath
unless it requests `express`. The provider must advertise Express when
requested. Use the entry's datapath setting and clear `EF_VI_PD_FLAGS`.
The physical port must be dedicated to this interface's wire. The ingress
guard suppresses Linux protocol delivery from named open through finalization.
Activation requires promiscuous port sniff and one independent event queue per
VI. An unsupported capture configuration fails activation.

Physical receive uses posted DMA, SDK compatibility copies, or copies from
provider references into writable Zpkt buffers. The provider reference is
released before delivery. Physical transmit selects DMA or CTPIO and preserves
caller checksum bytes. `status()` reports the requested and effective
datapath, receive and transmit mode, steering and queue depths. An idle owner
primes the VI and waits on the driver and Z event descriptors when hardware
wake is available. Other physical paths repoll after a bounded eventfd wait.

A scalar DMA send publishes immediately. The DMA vector overload stages the
accepted prefix and publishes it with one ef_vi push. The Tx owner retires
completions by request ID in bounded batches. The request table is sized by
usable Tx credits and available backing. An empty completion poll does no
slot lookup. During multiplexer shutdown a stalled completion queue can reach
the VI flush while retaining its outstanding submission leases.

Set the interface's `spin` to tune idle polling and `rxInterval` to cap idle
parks in microseconds. The default cap is 50 and zero selects busy polling.
Receive progress or publication of replenished descriptors restarts the
spin budget. A park rechecks returned backing after arming, and a low
posted supply arms one return wake. A callback wake ends the current
delivery turn and the next turn resumes the retained suffix.

A CTPIO frame is accepted when the provider write begins. A subsequent
fallback error closes admission, records the native error and preserves the
accepted prefix. The outstanding submission remains leased until correlated
completion or a successful flush. Stop errors retain resources required for
retry. Keep the multiplexer running until stop and any retry complete, then
return all caller-held buffers before Env finalization.

The reserved `_loop` entry opens without a driver or an ingress claim. It
reports ifindex 0, MTU 1500, a local MAC and one Rx queue. The software queues
copy bytes directly into reserved Rx backing, and `pollTx()` retires each
accepted send including the last frame before idle. Both directions report
copy mode and TCP checksum offload is disabled.
