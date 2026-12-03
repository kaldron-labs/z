# Implementation plan for `zpkt/mlx` and `libZpkt_mlx`

Implement the existing Zpkt Nif contract so Zutcp can use an optional Linux backend for raw Ethernet on Mellanox adapters. Applications select `libZpkt_mlx.so` through `Zpkt::Env`. The plugin uses `libibverbs` and the canonical `libmlx5` Direct Verbs API to create raw-packet resources and submit provider-managed work requests from C++. Queue creation and work-request operations use the shared mlx5 provider API and runtime capability checks; the implementation does not select NIC models or encode device-specific queue layouts. The peer receives ordinary Ethernet frames and can use a conventional NIC. Packetio provides a reference implementation of the device interface. Zpkt supplies the application interface, buffer lifetime, and scheduling model. [Packetio mlx5 backend](https://github.com/atoonk/packetio/blob/main/mlx5/README.md) · [Upstream mlx5 provider and public header](https://github.com/linux-rdma/rdma-core/tree/master/providers/mlx5) · [Zpkt contract](zpkt/INTERFACE.md)

The proposed first release uses one Rx queue, one Tx queue, the multiplexer's existing Rx and Tx owners, static hardware steering, and caller-computed TCP checksums. Use registered packet buffers and request a completion for every accepted send so it can be retired independently, including an isolated send. Consider RSS, selective signaling, multi-packet sends, and checksum offload separately once the basic path has wire and latency results.

## Dependency setup: install the mlx5 userspace provider system-wide

Before configuring Z with Mellanox support, download and install one matching upstream rdma-core stack so the `libibverbs` headers/library and `libmlx5` provider/API are installed together. Use the pinned [rdma-core v65.0 release](https://github.com/linux-rdma/rdma-core/releases/tag/v65.0); install into `/usr/local` so the libraries, provider, headers, and pkg-config files are system-wide. The rdma-core source supplies the userspace provider, not the kernel driver; use the kernel mlx5 driver supported by the host.

On Debian or Ubuntu, install the rdma-core build prerequisites, then build and install the upstream source:

```sh
sudo apt-get install git build-essential cmake libudev-dev libnl-3-dev libnl-route-3-dev \
  pkg-config valgrind python3-dev cython3
RDMA_WORK=$(mktemp -d)
git clone --depth 1 --branch v65.0 https://github.com/linux-rdma/rdma-core.git "$RDMA_WORK/rdma-core"
cmake -S "$RDMA_WORK/rdma-core" -B "$RDMA_WORK/build" \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr/local \
  -DCMAKE_INSTALL_LIBDIR=lib -DNO_MAN_PAGES=ON
cmake --build "$RDMA_WORK/build" --parallel 8
sudo cmake --install "$RDMA_WORK/build"
sudo ldconfig
export PKG_CONFIG_PATH="/usr/local/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
pkg-config --modversion libibverbs libmlx5
pkg-config --variable=prefix libibverbs
pkg-config --variable=prefix libmlx5
```

Confirm that both pkg-config modules resolve to `/usr/local` and record their reported versions along with the rdma-core tag and kernel driver version. Keep the exported path when running `./z.config -M <prefix>` in the same shell. [Upstream build prerequisites](https://github.com/linux-rdma/rdma-core/blob/v65.0/README.md#building) · [Upstream pkg-config generation](https://github.com/linux-rdma/rdma-core/blob/v65.0/buildlib/rdma_functions.cmake#L276-L290)

## 1. Build the module and resolve the named interface

Add `zpkt/mlx/Makefile.am` with a private typed configuration, plugin factory, backend `Env`, Nif, pool, and queue implementation. Follow DPDK's ownership pattern. The concrete plugin implements `Zpkt::Plugin`, owns `Mlx::Env` as a member, and passes it by reference to each Nif from `Plugin::nif()`. `Mlx::Env` owns and reuses opened verbs contexts keyed by RDMA device identity; each physical Nif owns its protection domain and its registered pool memory. The application keeps its `ZmRef<Zpkt::Env>` alive until every Nif it created has finalized and all external Nif references have been released. The outer Env holds the plugin by `ZmRef`. Nifs release their per-Nif resources but do not close shared contexts. Plugin finalization closes the contexts after all children have retired. Install `libZpkt_mlx.la` with libtool's `-module -avoid-version` flags. In `configure.ac`, add the `MLX` Automake conditional and a Linux-only `--with-mlx=yes|no` option with default `no`, and check the `libibverbs` and `libmlx5` pkg-config modules only when enabled. In `z.config`, use `-m` for MinGW and `-M` to enable Mellanox; initialize `MLX=no`, set it to `yes` only for `-M`, and always pass `--with-mlx=$MLX` to `configure`. Reject combining `-m` and `-M` because Mellanox support is Linux-only. Update the option help and the MinGW instructions in the root README and build guide. Compile/link-check the Direct Verbs facilities actually used. Register the new source-directory include alias and generated Makefile, and build `mlx` after `src` and before the tests. Keep provider headers private and link the native libraries on the plugin. Verify the disabled defaults, then configure one feature-enabled build with `-M`; do not build a second disabled configuration. Load the installed module through its C-linkage `ZpktPlugin` factory. [Build conventions](docs/BUILD.md) · [Existing plugin target](zpkt/dpdk/Makefile.am) · [Module traversal](zpkt/Makefile.am)

Use the owned, typed `interfaces` map keyed by interface name. Each entry accepts optional unsigned `rxDepth` and `txDepth` fields, both defaulting to 512. Reject zero, values above `INT_MAX`, and malformed values during plugin configuration. Validate the effective device and pool limits at start. Keep the default `hostNifInfo()` policy. For a physical interface on an Env cache miss, use the supplied ifindex to resolve the RDMA device **and port** in the current network namespace, for example through the RDMA netlink port-to-netdev mapping. Verify the mlx5 provider, Ethernet link layer, and raw-packet capability. Reject missing or ambiguous mappings with the interface and native error in the diagnostic. Dual-port cards are an explicit test case. Acquire the shared verbs context from `Mlx::Env` and create a protection domain owned by this Nif. Return an initialized, stopped, unallocated Nif reporting the host MTU and MAC and one service Rx queue. If Nif construction fails after acquiring resources, release its protection domain and any other per-Nif resources before returning the structured error; leave shared context cleanup to `Mlx::Env`. Env must not publish the failed Nif. [Plugin interface](zpkt/src/ZpktPlugin.hh) · [Env lookup](zpkt/src/ZpktEnv.cc) · [Named-interface factory pattern](zpkt/afp/ZpktAfp.cc)

### Software loopback for tests

Load the normal `libZpkt_mlx.so` plugin with this explicit configuration:

```text
module libZpkt_mlx.so
interfaces {
  _loop { rxDepth 64 txDepth 64 }
}
```

The plugin reports `loopback() == true` before opening a Nif when a valid `_loop` entry is configured. The test opens it through `env->nif(mx, "_loop")`. The existing Env sentinel bypasses host lookup and retains the usual name cache and multiplexer checks. The software Nif supplies ifindex 0, MTU 1500, MAC `02:00:00:00:00:01` and one Rx queue. It borrows the plugin's `Mlx::Env` under the normal application lifetime rule. Opening, allocation and start use ordinary memory and require no RDMA device, device node, host interface, ingress guard or network privileges. Defer RDMA enumeration and context creation until a physical interface is opened. The mlx build still requires the userspace libraries. Ordinary interface names always take the physical path.

Implement the loopback queue in `ZpktMlxLoop.hh` and `ZpktMlxLoop.cc` behind the mlx Nif. Reuse its typed pools, slot and lease bookkeeping, service owners, lifecycle and wake helpers. Use bounded, preallocated `ZmRing` queues for posted Rx slots and completed Rx frames, with the Rx owner posting slots and the Tx owner consuming them. For each accepted send, the Tx owner copies the Ethernet frame into a posted Rx slot and publishes its identity and length to the Rx owner. Queue the Tx slot identity for retirement by `pollTx()` on the Tx owner. Check Rx and Tx completion capacity before taking either slot. When capacity or a posted Rx slot is unavailable, refuse the send with `Zi::NotReady` and leave its bytes and leases intact. A vector returns the accepted prefix. Report `zeroCopy() == false` and `tcpChksumOffload() == false` in this mode.

Deliver frames through the regular Rx callback on the Rx owner. Signal the receiver through the internal Nif eventfd wake path when completions become available. Publish the wait and recheck the software completion ring before blocking. An internal signal resumes Rx service without consuming a public wake or causing `rx()` to return. Returning an Rx buffer makes it eligible for reposting. At stop, gate sends and quiesce both owners before discarding undelivered frames and reclaiming posted slots. Retire accepted Tx leases on the Tx owner before its stopped callback. Restart with empty software queues and the same pool backing. Finalize the Nif through the normal Env path.

## 2. Claim all ingress on the selected physical netdev

Opening the named interface claims its entire ingress. Acquire the shared socket-owned nftables netdev guard with `nifClaimIngress(ifindex)` before publishing the Nif. Keep the guard through allocation, activation failure, stop, restart and a refused finalization. Successful finalization closes the guard after retiring native resources. Opening requires the physical-fixture permissions listed in section 6. No IP, VLAN or transport selector is required. [Shared ingress guard](zpkt/src/ZpktIngress.cc) · [DPDK implementation](zpkt/dpdk/ZpktDpdkNif.cc)

```text
module libZpkt_mlx.so
interfaces {
  enp65s0f0 { rxDepth 512 txDepth 512 }
}
```

At activation, validate the requested descriptor depth against the device, CQ and pool limits. Post the full Rx ring, then use `ibv_create_flow()` on the selected port and raw-packet QP with an `IBV_FLOW_ATTR_NORMAL` flow at priority 0, with flags 0 and one `IBV_FLOW_SPEC_ETH` whose value and mask are zero. Set the attribute port to the resolved RDMA port and set `num_of_specs` to 1, the attribute size to the total size of the attribute and following specification, and the specification size to `sizeof(ibv_flow_spec_eth)`. Keep the returned flow handle. This is the verbs counterpart of the DPDK ingress Ethernet wildcard and terminal queue-0 action. Cover all ingress admitted to that function, including unicast, multicast, broadcast, tagged frames and non-IP EtherTypes. A representor or VF receives only traffic delivered to that function. Use the nftables guard to suppress any remaining host copies. Return a start error if hardware cannot supply the complete receive path. On stop destroy the flow before dismantling the QP. If destruction fails, retain the handle and guard for retry. [Verbs flow specification](https://man7.org/linux/man-pages/man3/ibv_create_flow.3.html)

## 3. Allocate registered backing as one transaction

Implement `bufPool()`, `reserveTxPools()` and `alloc()` for the common Rx pool, each distinct TxTCP/TxUDP pool and internal Tx reserves. Calculate cache-line-aligned packet bases and strides, honor stronger alignment, and preserve each pool's logical size and head/tail room. Small control pools keep their requested geometry. Check size arithmetic and provision an Rx extent sufficient for the configured MTU and supported on-wire headers. For physical ports, register backing with the Nif protection domain and store the local memory key. Prepare address-to-slot mapping and completion bookkeeping in both modes. [Pool API](zi/src/ZiIOBuf.hh) · [Allocation rules](zpkt/GUIDELINES.md) · [Existing pool implementation](zpkt/afp/ZpktAfpPool.hh)

Hold provisional resources until every required registration and index succeeds. On failure unwind in reverse order, then allow retry. A successful repeat with the identical pool set reuses the backing. Reject a changed or duplicate set. Retain pool references independently of the caller's intrusive list. An interior packet pointer must resolve directly to its slot and usable extent. Validate the submitted length against that extent. Pool exhaustion returns null. Final return can run on any thread, including while the device is stopped.

| Resource | Lifetime and owner |
| --- | --- |
| Shared verbs context | Owned by `Mlx::Env`, reused by Nifs for the same RDMA device, and closed by plugin finalization after every Nif has retired. |
| Physical Nif protection domain | Owned by a Nif from construction through successful finalization; released only after its memory registrations and QP resources are gone. |
| Physical netdev ingress guard | Acquire at named open and release after successful finalization, including after an open without a start. |
| Packet backing, registration and slot identities | From successful allocation through finalization. Addresses remain valid across failed starts and stop/restart. |
| Service queues and wake fd | Per run in both modes. On physical ports, the raw-packet QP, completion channels and steering rule also live per run. Establish DMA quiescence before releasing physical posted slots. |
| Rx slot | The active queue owns a posted slot. A successful receive transfers it to the callback recipient. Explicit pool return makes it eligible for reposting by the Rx owner. |
| Tx slot | Caller allocation and device submission are independent leases. The last release recycles the slot exactly once. |

## 4. Bring up and service the hardware queues

At physical `start()`, create a nonblocking Rx completion channel with `ibv_create_comp_channel()`. Create a Tx CQ with `ibv_create_cq()` at `txDepth` entries for polling on the Tx owner, and an Rx CQ at `rxDepth` entries associated with the Rx channel. Use ordinary uncompressed CQEs. Create the `IBV_QPT_RAW_PACKET` QP with `mlx5dv_create_qp()` and a zero-initialized `mlx5dv_qp_init_attr` whose `comp_mask` remains zero. Set `ibv_qp_init_attr_ex.comp_mask` to `IBV_QP_INIT_ATTR_PD | IBV_QP_INIT_ATTR_SEND_OPS_FLAGS`; set its protection domain, both CQs, `qp_type = IBV_QPT_RAW_PACKET`, `max_send_wr = txDepth`, `max_recv_wr = rxDepth`, one send and receive SGE, zero inline bytes, `sq_sig_all = 0`, and `send_ops_flags = IBV_QP_EX_WITH_SEND`. Do not set mlx5-only send operation flags or device-specific queue layout flags. Check the returned QP capacities are at least the requested depths.

Transition the QP with `ibv_modify_qp()`: RESET to INIT with `IBV_QP_STATE | IBV_QP_PORT` and the resolved port number, INIT to RTR with `IBV_QP_STATE`, and RTR to RTS with `IBV_QP_STATE`. Fail activation on any creation, capacity, or transition error. The provider owns SQ/RQ WQE encoding, queue strides, doorbells, and CQE layout. Do not read or write provider-private queue memory. Do not enable VLAN stripping or FCS scattering. Post the full Rx ring before enabling steering, and publish readiness only after both directions can be serviced. The relevant upstream interfaces are `mlx5dv_create_qp(3)` and `ibv_modify_qp(3)`.

**Queue correctness.** Give each queue and CQ a single owner. The Rx owner posts receives through `ibv_post_recv()`; put the slot identity in `wr_id` and one SGE containing the registered address, usable extent, and local key. The Tx owner builds each send with `ibv_wr_start()`, sets the slot identity in `wr_id` and `IBV_SEND_SIGNALED`, calls `ibv_wr_send()`, adds one SGE for the complete registered Ethernet frame, and commits with `ibv_wr_complete()`. Submit the entire frame as the SGE without requesting `IBV_SEND_INLINE`. The provider handles any required Ethernet header inlining and manages descriptor publication, doorbells, counters, and hardware layout on each supported Mellanox NIC. Maintain a preallocated mapping from each work-request identity to its slot. Poll each CQ only on its owner with `ibv_poll_cq()`; check completion status first. On success validate opcode and slot identity, and check byte length for receives before delivery. An unexpected or error completion enters the device error path.

**Receive.** Drain a bounded batch on the Rx owner. For each valid completion, deliver the original frame and `wc.byte_len`, which excludes FCS because FCS scattering is disabled. Check slot bounds and discard malformed or truncated frames. Preserve VLAN bytes. Use a borrowed `ZiRxBurst` for multiple deliveries and a null burst for a singleton. Refill from free slots. When the pool runs dry, an off-owner return wakes a parked receiver to repost. After the spin budget, publish the wait, arm one-shot notification with `ibv_req_notify_cq(cq, 0)`, recheck the CQ, pool returns and counted public wakes, then wait on the completion-channel fd and the Nif wake fd with `poll(2)`. Drain and acknowledge completion-channel events with `ibv_get_cq_event()` and `ibv_ack_cq_events()`, including spurious events, then rearm and recheck before sleeping again. Under sustained traffic check for wake and stop between bounded batches. [Rx and wake contract](zpkt/INTERFACE.md#packet-service) · [Common wake helpers](zpkt/src/Zpkt.cc)

**Transmit.** On the Tx owner, `txReady()` inspects the slot's submission lease before a caller rewrites retained bytes. For `send()`, validate the extent and available WR capacity, acquire that lease, and submit one signaled extended send work request referencing the complete registered frame. The mlx5 provider creates the WQE. Publish a scalar send immediately. A vector accepts the ordered leading prefix up to `MaxTxBatch`. Commit a short prefix even if the next entry fails. Refused entries acquire no new lease and retain their original bytes for retry. A duplicate of an accepted slot becomes eligible again when its earlier submission retires. Report `Zi::NotReady` for temporary pressure or an in-flight slot and `Zi::IOError` for a down device or invalid length. [Nif send and readiness API](zpkt/src/Zpkt.hh)

Request a completion for every accepted send. `pollTx()` drains the Tx CQ with `ibv_poll_cq()` and releases the identified submission leases on the Tx owner. It returns the number retired, including when the last send was followed by an idle period. Derive `zeroCopy()` from the active registered-buffer DMA path. Report `tcpChksumOffload() == false` for this release and preserve caller-provided checksum bytes. Expose actual queue depths, pending work, packet and byte counts, drops/errors, port, catch-all steering state and effective modes through `allQueues()` and `status()`. Distinguish locally observed discards from hardware counters.

## 5. Make shutdown and restart safe

Follow the Nif engine's start/stop callbacks with the multiplexer scheduler running. Gate new work, remove ingress steering, wake and quiesce Rx, and drain accepted Tx on its owner. Gate off-owner notifications and wait for admitted writers before closing their fd. Acknowledge outstanding CQ events before destroying CQs. Reclaim posted Rx and outstanding Tx slots only after completion or successful native teardown has established the end of DMA. If quiescence cannot be established, retain the affected backing and its leases, report the error and prevent unsafe reuse. Invoke `txStopped` on the Tx owner after retirement. Cover stop from a receive callback through the asynchronous stop API. [Lifecycle contract](zpkt/INTERFACE.md#stop-and-finalization) · [I/O teardown](docs/IO.md#teardown)

Roll back partial activation in dependency order and preserve the allocated pool set for retry. Restart creates fresh queues over the same backing and reinstalls steering for physical ports. If too many Rx slots are still held to fill the physical ring, return a retryable start error. Give the restart fixture spare Rx slots so it can retain a buffer across a successful restart. At Nif `final()`, require stopped service and returned caller buffers. For physical ports, deregister memory before freeing it and release the protection domain after the last dependent resource. Clear the Nif's backend state in both modes. On success clear the error and call `Nif::final_()` to retire this child from `Zpkt::Env`. On error retain the child and its `Mlx::Env` reference for retry. Repeated finalization after success is harmless. After all Nifs have retired, plugin finalization closes the shared contexts owned by `Mlx::Env`. Exercise finalization after open alone, allocation alone, failed start, and repeated runs. The application must keep `Zpkt::Env` alive until all Nifs it created have finalized and external Nif references have been released. [Zpkt Env ownership](zpkt/INTERFACE.md#construction-and-env-ownership) · [DPDK plugin ownership pattern](zpkt/dpdk/ZpktDpdkPlugin.cc)

## 6. Verify at three levels

| Checkpoint | Acceptance evidence |
| --- | --- |
| Build and hardware-independent TAP tests in `zpkt/test` | In the single current build configuration, build with mlx enabled after verifying the installed `libibverbs` and `libmlx5` pkg-config modules. In `ZpktMlxTest`, load the plugin through Env on an unprivileged Linux host with no Mellanox NIC and open `_loop` with a host lookup hook that fails the test if called. Verify byte for byte receive into a distinct Rx buffer, idle send retirement, a short accepted prefix under pressure, progress after Rx buffer return, wake from idle, restart with retained backing, and finalization followed by reopen. Use the physical fixture to verify DMA, provider queues and hardware steering. Use backend-private fault injection to cover dual-port selection, requested QP/CQ attributes, QP transition failures, failed registration and retry, Rx/Tx work-request fields and slot identity, variable-size sends, refused prefixes, duplicate slots, both lease-release orders, completion retirement and error status, off-owner returns, notification recheck/lost-wake races and shutdown. Do not inspect provider-private WQE or CQE memory. Check that common `libZpkt` has no direct verbs dependency. |
| Opt-in `zpktmlx_test` in `zpkt/itest` | Load the plugin against a provisioned port with an independent Ethernet peer. Verify exact untagged and VLAN-tagged bytes, minimum and full-MTU frames, unicast to multiple destinations, multicast, broadcast, ARP and IPv6 neighbor discovery, software TCP checksums, an isolated send retiring during idle, Rx exhaustion and wake, stop during traffic, and restart with caller-held backing at the same address. Compare sent and received frames at the peer and Z. Check that an independent Linux UDP socket receives before open and after finalization, stays silent from open through stop, and that another netdev continues to receive. Burst to the configured depth and then overflow it. Record the delivered count and the driver-reported receive-miss counters from `ethtool -S <interface>`, or mark them unavailable if the driver exposes none. Use the fixture selection rules in section 7 and record hardware results separately. |
| `zutcpmlxtest` in `zutcp/itest` | Select the module through Env, move the stopped Nif into the existing Zutcp plugin with `tcp->init(mx, env, ZuMv(nif), params)`, obtain Rx/Tx allocators from that multiplexer, and exercise TCP request/reply and UDP against an independent kernel peer on the claimed interface. Verify retransmission from retained backing, persistent pool addresses and the active checksum mode. Record NIC, firmware, driver, rdma-core version, MTU and CPU affinity. Measure single-packet latency and CPU cost before enabling batching optimizations. |

Follow [REBUILD.md](REBUILD.md) with the single current build configuration. Configure that build once with `./z.config -M <prefix>` for the feature-enabled plugin; do not build a second disabled configuration. Reuse existing outputs and avoid `make clean` unless required. Execute only REBUILD phases 1, 2, 3, 5, 6, and 7: build and test `zu`, `zm`, `zt`, `ze`, `zf`, `zi`, `zv`, `ztcp`, `zdbus`, `ztls`, `zpkt` (including `mlx`), `zutcp`, and `zfix`, in dependency order. Phases 2, 3, and 5 may run concurrently after Phase 1; run Phase 6 after those phases and Phase 7 after Phase 6. Use subagents for independent phases with one shared GNU make jobserver capped at 8 total workers. Run the specified Zpkt, Zutcp, and Zfix integration/interoperability checks, then run `make -C zfix/bench zfixbench` on Linux. Skip REBUILD phases 4 and 8–20 and every module outside this dependency set. Do not run top-level `make` or `make test`, which would traverse unrelated modules. Honor current configuration gates such as DPDK. Keep `/tmp` and the worktree free of test and crash residue after each phase. For the physical fixture, document device access, `CAP_NET_ADMIN`, `CAP_NET_RAW`, sufficient locked memory, interface and peer selection, the effective catch-all steering mode and ring depth. Update the Zpkt interface, dependency and fixture documentation with the implemented configuration and verified hardware modes. [Testing rules](docs/TESTING.md#zpkt-packet-tests) · [Unit fixtures](zpkt/test/README.md) · [Integration fixtures](zpkt/itest/README.md)

## 7. Implementation checkpoints and file scope

Complete each checkpoint in the same mlx enabled configuration.

| Checkpoint | Deliverable and exit check |
| --- | --- |
| A. Build and software loopback | Wire configure and Automake, load the module through Env, and implement the shared Nif and pools with the software queue. Until checkpoint B, physical opens return a structured unsupported error. Build the plugin and run the unprivileged `ZpktMlxTest` loopback cases. Confirm the switch defaults and that common Zpkt has no verbs dependency. |
| B. Physical packet service | Add named port discovery, context and protection domain lifetimes, registration, steering and hardware queue service. Run the full Zpkt TAP suite, including the loopback regression and physical setup fault cases. Run `zpktmlx_test` when the fixture is provisioned. |
| C. Zutcp and Zfix acceptance | After the scoped Zpkt build, use the existing Zutcp entry point in `zutcpmlxtest`. Run the scoped Zutcp and Zfix checks from section 6. Record software and hardware results separately. For a host without Mellanox hardware, the hardware-free checks and successful TAP skips satisfy this environment’s acceptance criteria. Physical wire verification applies on a host with a configured fixture. |

Build both physical fixture executables only when mlx is enabled. Add them to the respective TAP targets. Both read `ZPKT_MLX_IFACE` for the named device, `ZPKT_MLX_PEER_IFACE` for the cabled Ethernet peer, and `ZPKT_MLX_PEER_NETNS` for its preconfigured Linux network namespace. Run the peer half of each fixture in that namespace. Use the namespace to ensure TCP and UDP traverse the wire. Document link setup, address assignment and the test invocation in the fixture READMEs. Report a TAP skip and exit successfully when none of the three variables is set. The hardware-free run passes when its required tests pass and both unconfigured wire fixtures exit successfully. If any variable is set, require the complete fixture and report failures as test failures.

The implementation is limited to the following repository paths. No repository files are deleted. Generated `Makefile.in` files are updated only by the repository's configure-generation workflow.

| Area | Action | Repository-relative path |
| --- | --- | --- |
| Build | Modify | `configure.ac` |
| Build | Modify | `z.config` |
| Build | Modify | `Makefile.am` |
| Build | Modify | `zpkt/Makefile.am` |
| Build | Create | `zpkt/mlx/Makefile.am` |
| Build | Create | `zpkt/mlx/ZpktMlxPlugin.cc` |
| Build | Create | `zpkt/mlx/ZpktMLXLib.hh` |
| Build | Create | `zpkt/mlx/ZpktMLXCf.hh` |
| Build | Create | `zpkt/mlx/ZpktMlxEnv.cc` |
| Build | Create | `zpkt/mlx/ZpktMlxEnv.hh` |
| Build | Create | `zpkt/mlx/ZpktMlx.cc` |
| Build | Create | `zpkt/mlx/ZpktMlx.hh` |
| Build | Create | `zpkt/mlx/ZpktMlxNif.cc` |
| Build | Create | `zpkt/mlx/ZpktMlxNif.hh` |
| Build | Create | `zpkt/mlx/ZpktMlxPool.cc` |
| Build | Create | `zpkt/mlx/ZpktMlxPool.hh` |
| Build | Create | `zpkt/mlx/ZpktMlxQueue.cc` |
| Build | Create | `zpkt/mlx/ZpktMlxQueue.hh` |
| Build | Create | `zpkt/mlx/ZpktMlxLoop.cc` |
| Build | Create | `zpkt/mlx/ZpktMlxLoop.hh` |
| Test | Modify | `zpkt/test/Makefile.am` |
| Test | Create | `zpkt/test/ZpktMlxTest.cc` |
| Test | Modify | `zpkt/test/README.md` |
| Test | Modify | `zpkt/itest/Makefile.am` |
| Test | Create | `zpkt/itest/zpktmlx_test.cc` |
| Test | Modify | `zpkt/itest/README.md` |
| Docs | Modify | `zpkt/INTERFACE.md` |
| Docs | Modify | `docs/DEPENDENCIES.md` |
| Test | Modify | `zutcp/itest/Makefile.am` |
| Test | Create | `zutcp/itest/zutcpmlxtest.cc` |
| Test | Modify | `zutcp/itest/README.md` |
| Docs | Modify | `README.md` |
| Docs | Modify | `docs/BUILD.md` |
