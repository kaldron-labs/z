# Implementation readiness review of `libZpkt_afp`

**Verdict: changes required before implementation.** An ordinary scheduler wake can lose valid frames after a batch receive, and the proposed TCP acceptance test relies on a fixture rule absent from the current checkout. Both can produce misleading packet-loss or transport results even if the plugin builds.

Three independent reviewers completed one Stage 9 round on [the plan, lines 1–56](../zpkt_afp.md). Each read the plan, the eight linked repository files and the three approved Linux manual pages. The implementation-readiness and codebase reviewers used the EGM implementation-readiness standard. The style reviewer checked clarity and claims against the checkout. Every assigned source was accessible. This is a document and source review. The backend has not been implemented or measured as part of it.

## Blockers

**B1. Preserve received frames across an ordinary wake** · Plan lines 29–31, 52

`recvmmsg()` dequeues all messages it returns. Zutcp can call `wake()` inside a receive callback when it reaches its Rx scheduling quantum. If AFP frees the undelivered suffix at that point, normal scheduler activity drops good packets. Specify one policy. For example, finish the current bounded dequeue before honoring a public wake, with a stated upper bound on wake latency. If the callback requests stop, gate further delivery and release the remaining slots. Exercise a known sequence of frames in one dequeue, wake from the first callback, and verify that all frames arrive once and in order across receive turns. Test callback-initiated stop separately. [Zutcp scheduler wake](../zutcp/src/Zutcp.cc) · [Linux batch receive semantics](sources/recvmmsg_2.html)

**B2. Supply the host TCP suppression required by the integration test** · Plan line 53

The cited veth fixture configures addresses, routes and offloads. It has no endpoint rule that suppresses kernel TCP input. Some existing recovery cases deliberately observe kernel-generated resets. The AFP test therefore depends on setup that must be added. Specify which private endpoint namespaces, interfaces, test flows and IP families the fixture covers. Install suppression before the native exchange, scope it to that test, and verify both successful data transfer and the absence of unexpected resets on the peer. Keep the existing recovery cases usable. [Current fixture](../zutcp/bench/private-veth.sh) · [Recovery analyzer](../zutcp/bench/bench-recovery.py) · [Linux packet delivery](sources/packet_7.html)

## Major findings

| ID | Plan lines | Decision needed and acceptance evidence |
| --- | --- | --- |
| M1 | 22–24, 29, 35, 51–52 | **Define raw slot geometry.** Zutcp requests an Rx pool of total size `mtu + 14` with nonzero headroom. Its control Tx pool has `size == headRoom`. Subtracting headroom again would truncate full-MTU Rx or reject valid control frames. Specify the Rx iovec origin and extent, the callback/return pointer, the legal Tx offset and length, frame limits, and how reserves overlapping the caller list are handled. Test an exact-fit control send and a full-MTU receive. [Zutcp pool requests](../zutcp/src/Zutcp.cc) · [Zi pool geometry](../zi/src/ZiIOBuf.hh) |
| M2 | 29, 51–52 | **Specify VLAN reconstruction and expected bytes.** TCI and TPID have separate validity flags. A valid TCI can be zero, and the existing frame can contain an inner tag. Define handling of missing TPID, short control data, byte order, insertion ahead of an inner tag, and the extra four bytes of capacity. Inject known auxdata for exact-fit and overflow cases and compare the full output bytes. A veth test alone can pass with an already-tagged frame. [Linux packet metadata](sources/packet_7.html) |
| M3 | 24, 31, 43, 52 | **Define the eventfd lifetime across off-owner pool returns.** A returning thread can claim the notification and pause before writing. Quiescing the Rx and Tx owners does not by itself drain that writer. Specify a stable notification target through final quiescence, or an explicit writer-drain protocol before descriptor close or reuse. Force that interleaving across stop/restart and verify both safe teardown and subsequent wake delivery. [Common wake implementation](../zpkt/src/Zpkt.cc) · [I/O lifetime rules](../docs/IO.md) |
| M4 | 28–31, 37, 43, 51–52 | **Define error transitions and callback ordering.** Distinguish a per-frame error such as `EMSGSIZE`, backpressure, fatal device loss, and receive/poll failures. Name the owner that records the first error, which leases it rolls back or retires, when readiness changes, and which callbacks fire. Inside an Rx callback use asynchronous `stop(completion)` and return. The zero-argument overload blocks on teardown that needs the Rx owner. Test activation failure followed by a successful retry and a fatal error with an accepted submission outstanding. [Nif stop overloads](../zpkt/src/Zpkt.cc) · [Zutcp drain](../zutcp/src/Zutcp.cc) · [Linux batch-send errors](sources/sendmmsg_2.html) |
| M5 | 5–45, 49–56 | **Identify the implementation and test files, and establish buildable checkpoints.** The first phase promises a constructible Nif before later phases supply its required virtual methods. Name the backend sources, private headers, test programs, fixture scripts, build inputs and documentation. Group each phase around a runnable check. Identify how privilege-free tests inject allocation failure and partial or failed syscalls while executing the production admission logic. The existing packet fixture selects XDP and creates XDP pools. [Required Nif methods](../zpkt/src/Zpkt.hh) · [Existing fixture](../zpkt/itest/zpktfixture.hh) · [Build guidance](../docs/BUILD.md) |
| M6 | 45 | **Map telemetry to named fields.** Specify queue keys, enumeration before start and after stop, counter lifetimes, synchronization, and which fields count deliveries, admissions, retirements and bytes. Keep overflow counts distinct from metadata or truncation discards. If using `PACKET_STATISTICS`, account for reset-on-read. Test counters before and after `pollTx()`, after a discard, and after restart. [Queue telemetry fields](../zm/src/ZtcQueue.hh) · [Existing DPDK views](../zpkt/dpdk/ZpktDpdkNif.cc) · [Linux packet statistics](sources/packet_7.html) |
| M7 | 53–56 | **Provide an executable same-veth benchmark.** The comparison runner excludes AFP, its DPDK path selects `net_ring`, and the native benchmark configuration selects XDP. Identify the runner, binary and fixture changes, or specify a separate harness. Supply configurations that prove the actual module, AF_XDP copy mode and DPDK `net_af_packet` PMD used. Record topology, offloads and CPU placement with each result. [Comparison runner](../zutcp/bench/run-compare.sh) · [Veth and ring fixture](../zutcp/bench/private-veth.sh) · [Benchmark backend selection](../zutcp/bench/zutcpbench.cc) |

## Minor findings

- **N1 · Line 51.** Use “Add privilege-free TAP cases” to distinguish planned coverage from tests already present.
- **N2 · Line 56.** Define the latency percentiles, throughput units, CPU accounting scope and source of drop counts before collecting comparison results.

## Reviewer traceability

Each ID below identifies the reviewer, round and finding in the order returned. Shared issues appear once above. B1 and B2 retain the highest severity assigned to each because they affect observable packet delivery or invalidate a required acceptance test.

| Reviewer | Round-one findings mapped to this report |
| --- | --- |
| Implementation readiness | readiness-1-1 → B1 · readiness-1-2 → B2 · readiness-1-3 → M5 · readiness-1-4 → M1, M2 · readiness-1-5 → M4, M5 · readiness-1-6 → M3 · readiness-1-7 → M7 · readiness-1-8 → M6 |
| Codebase details | codebase-1-1 → B2 · codebase-1-2 → B1 · codebase-1-3 → M1 · codebase-1-4 → M2 · codebase-1-5 → M3 · codebase-1-6 → M4 · codebase-1-7 → M5 · codebase-1-8 → M6 · codebase-1-9 → M7 |
| Style | style-1-1 → B2 · style-1-2 → M4 · style-1-3 → N1 · style-1-4 → N2 |
